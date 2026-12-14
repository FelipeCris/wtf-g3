#!/usr/bin/env python3
"""frida_trace_analog.py -- host del trazador SOLO LECTURA del analogico del framework de terceros.

Se conecta a las gafas por USB (frida-server corriendo como root), adjunta
frida_trace_analog.js a `dji_glasses` (y a los `thirdparty-analog-host` que existan), habilita
child gating para seguir hijos (fork/exec) y adjunta el mismo script a los hijos relevantes
(dji_mb_ctrl, brload, fastboot, thirdparty-analog-host). Cada hijo gateado se REANUDA SIEMPRE
(try/finally), tambien si algo falla. Duracion limitada (--seconds); al terminar o con Ctrl+C
desactiva el gating, reanuda pendientes, descarga los scripts y se desadjunta.

Salida (ignorada por git): framework/sdr/build/logs/frida-analog-<ts>.log (+ .jsonl crudo).
No escribe nada en el dispositivo. Ejecutar con `python -I`.

Bitacora y prueba en gafas: docs/temas/FRIDA_TRACE_ANALOG.md
"""
import argparse
import datetime
import json
import os
import queue
import signal
import sys
import threading
import time

import frida

HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULT_JS = os.path.join(HERE, 'frida_trace_analog.js')
DEFAULT_OUT = os.path.join(HERE, 'build', 'logs')

# Hijos a los que se adjunta el script completo.
SCRIPT_NAMES = {'dji_mb_ctrl', 'brload', 'fastboot', 'thirdparty-analog-host'}
SCRIPT_PREFIXES = ('thirdparty-analog',)
# Intermediarios a los que solo se adjunta con gating (sin script) para seguir a sus hijos.
FOLLOW_NAMES = {'sh', 'mksh', 'bash', 'toybox', 'busybox', 'env', 'nohup', 'timeout',
                'chrt', 'taskset', 'logwrapper', 'su'}
# Etiquetas para encontrar rapido las lineas clave en el log.
TAGS = (('fastboot', '[FASTBOOT]'), ('dji_mb_ctrl', '[MBCTRL]'), ('brload', '[BRLOAD]'),
        ('thirdparty-analog-host', '[HOST]'))


def is_script_name(name):
    return bool(name) and (name in SCRIPT_NAMES or name.startswith(SCRIPT_PREFIXES))


def rc_ok(rc):
    return str(rc) in ('0', 'None')


def gating_safe(name):
    # thirdparty-analog-host lanza sus hijos con posix_spawn; con child gating el hijo queda congelado.
    return not (name or '').startswith(SCRIPT_PREFIXES)


def tag_for(text):
    for needle, tag in TAGS:
        if needle in text:
            return tag + ' '
    return ''


class Tracer:
    def __init__(self, args):
        self.a = args
        self.t0 = time.time()
        self.lock = threading.RLock()
        self.sessions = {}            # pid -> dict(name, session, script, alive, interrupted)
        self.names = {}               # pid -> nombre
        self.q = queue.Queue()
        self.stopping = False
        self.device = None
        with open(args.js, 'r', encoding='utf-8') as f:
            self.js = f.read()
        os.makedirs(args.out, exist_ok=True)
        ts = datetime.datetime.now().strftime('%Y%m%d-%H%M%S')
        self.log_path = os.path.join(args.out, 'frida-analog-%s.log' % ts)
        self.jsonl_path = os.path.join(args.out, 'frida-analog-%s.jsonl' % ts)
        self.logf = open(self.log_path, 'w', encoding='utf-8', buffering=1)
        self.jsonf = open(self.jsonl_path, 'w', encoding='utf-8', buffering=1)
        # resumen
        self.execs = []               # (rel, pid, fuente, texto)
        self.av = []                  # (rel, pid, kind, sym, d)
        self.dlsyms = []
        self.mod_events = []
        self.problems = []

    # ------------------------------------------------------------------ registro
    def _line(self, pid, kind, text, console=True):
        now = datetime.datetime.now()
        rel = time.time() - self.t0
        name = self.names.get(pid, '?') if pid else 'host'
        line = '%s +%8.3f [%5s %s] %-11s %s' % (now.strftime('%H:%M:%S.%f')[:-3], rel,
                                                pid if pid else '-', name, kind, text)
        with self.lock:
            self.logf.write(line + '\n')
            if console or self.a.verbose:
                print(line, flush=True)
        return rel

    def _raw(self, pid, obj):
        with self.lock:
            self.jsonf.write(json.dumps({'host_ts': time.time(), 'pid': pid,
                                         'name': self.names.get(pid), 'ev': obj},
                                        ensure_ascii=False) + '\n')

    def host(self, kind, text, pid=None):
        self._raw(pid, {'kind': 'host-' + kind, 'text': text})
        return self._line(pid, kind, text)

    # ------------------------------------------------------------------ mensajes del agente
    def on_message(self, pid, message, data):
        try:
            if message.get('type') == 'send':
                p = message.get('payload') or {}
                if isinstance(p, dict) and p.get('t') == 'ev':
                    self._event(pid, p)
                else:
                    self.host('send', repr(p)[:500], pid)
            elif message.get('type') == 'error':
                txt = '%s | %s' % (message.get('description'), (message.get('stack') or '').replace('\n', ' / '))
                self.problems.append('js-error pid=%s: %s' % (pid, message.get('description')))
                self.host('js-error', txt[:2000], pid)
            else:
                self.host('msg', repr(message)[:500], pid)
        except Exception as e:  # nunca romper el hilo de frida
            self.host('host-error', 'on_message: %r' % (e,), pid)

    def _event(self, pid, p):
        self._raw(pid, p)
        kind = p.get('kind', '?')
        d = p.get('d') or {}
        console = kind not in ('open', 'ioctl')
        if kind in ('exec', 'spawn'):
            text = '%s %s argv=%s' % (d.get('fn'), d.get('path'), json.dumps(d.get('argv'), ensure_ascii=False))
            text = tag_for(text) + text
            rel = self._line(pid, kind, text)
            self.execs.append((rel, pid, kind, text))
        elif kind in ('system', 'popen'):
            text = 'cmd=%s' % json.dumps(d.get('cmd'), ensure_ascii=False)
            text = tag_for(text) + text
            rel = self._line(pid, kind, text)
            self.execs.append((rel, pid, kind, text))
        elif kind == 'spawn-ret':
            self._line(pid, kind, '%s %s rc=%s child=%s' % (d.get('fn'), d.get('path'), d.get('rc'), d.get('child')))
            if d.get('child'):
                base = os.path.basename(d.get('path') or '?')
                self.names.setdefault(d['child'], base)
                # Hijo de posix_spawn: el child gating de frida lo deja congelado (traza 2: getprop
                # de thirdparty-analog-host nunca se reanudo y el analogico no arranco). Para los hijos
                # thirdparty-analog* se adjunta el script SIN gating, en otro hilo. A brload/fastboot/
                # dji_mb_ctrl no se adjunta: su argv ya esta en el evento spawn y adjuntarse a mitad
                # de una carga del modem seria un riesgo innecesario.
                if self.a.attach_spawned and base.startswith(SCRIPT_PREFIXES) and rc_ok(d.get('rc')) and not self.stopping:
                    threading.Thread(target=self.attach, daemon=True,
                                     args=(int(d['child']), base, True, False, 'spawn-ret')).start()
        elif kind == 'open':
            self._line(pid, kind, '%s %s flags=%s -> fd=%s' % (d.get('fn'), d.get('path'), d.get('flags'), d.get('fd')),
                       console=('modem_firmware' in (d.get('path') or '') or 'sparrow' in (d.get('path') or '')))
        elif kind == 'ioctl':
            self._line(pid, kind, json.dumps(d, ensure_ascii=False), console=False)
        elif kind in ('av-call', 'av-ret'):
            sym = d.get('sym', '')
            tag = '[UPLOAD] ' if 'upload' in sym else '[SESSION] '
            rel = self._line(pid, kind, tag + json.dumps(d, ensure_ascii=False))
            self.av.append((rel, pid, kind, sym, d))
        elif kind == 'dlsym':
            name = d.get('name', '')
            tag = '[UPLOAD] ' if 'upload' in name else ''
            rel = self._line(pid, kind, tag + json.dumps(d, ensure_ascii=False))
            self.dlsyms.append((rel, pid, d))
        elif kind in ('module-added', 'module-removed', 'dlopen', 'dlclose', 'av-hooks'):
            rel = self._line(pid, kind, json.dumps(d, ensure_ascii=False))
            self.mod_events.append((rel, pid, kind, d))
        elif kind == 'hello':
            self._line(pid, kind, json.dumps(d, ensure_ascii=False))
        elif kind == 'error':
            self.problems.append('agente pid=%s: %s' % (pid, d.get('msg')))
            self._line(pid, kind, d.get('msg', ''))
        else:
            self._line(pid, kind, json.dumps(d, ensure_ascii=False), console=(kind != 'info' or self.a.verbose))

    # ------------------------------------------------------------------ adjuntar
    def _source_for(self, name):
        ioctl = self.a.ioctl == 'all' or (self.a.ioctl == 'children' and is_script_name(name))
        cfg = {'ioctl': ioctl, 'ioctlSetup': self.a.ioctl_setup, 'ioctlMax': self.a.ioctl_max,
               'openMax': self.a.open_max, 'hashBytes': self.a.hash_bytes,
               'hookLoader': self.a.hook_loader}
        return 'globalThis.TRACE_CFG = %s;\n' % json.dumps(cfg) + self.js

    def _device_attach(self, pid):
        if self.a.persist_timeout > 0:
            try:
                return self.device.attach(pid, persist_timeout=self.a.persist_timeout)
            except (frida.NotSupportedError, frida.InvalidArgumentError) as e:
                self.host('info', 'persist_timeout no soportado (%s); adjunto sin persistencia' % e, pid)
        return self.device.attach(pid)

    def attach(self, pid, name, load_script, gating, why, force=False):
        with self.lock:
            cur = self.sessions.get(pid)
            if cur and cur['alive'] and not force:
                return False
            self.names[pid] = name
        try:
            sess = self._device_attach(pid)
        except Exception as e:
            self.problems.append('attach %s pid=%s: %s' % (name, pid, e))
            self.host('attach-fail', '%s (%s): %s' % (name, why, e), pid)
            return False
        info = {'name': name, 'session': sess, 'script': None, 'alive': True, 'interrupted': False}
        with self.lock:
            self.sessions[pid] = info
        # frida 17 entrega (session, reason, crash); versiones previas (reason, crash): tomar los 2 ultimos
        sess.on('detached', lambda *ev, pid=pid: self.on_detached(pid, *ev[-2:]))
        if load_script:
            try:
                script = sess.create_script(self._source_for(name), name='frida_trace_analog', runtime='qjs')
                script.on('message', lambda m, data, pid=pid: self.on_message(pid, m, data))
                script.load()
                info['script'] = script
            except Exception as e:
                self.problems.append('script %s pid=%s: %s' % (name, pid, e))
                self.host('script-fail', '%s: %s' % (name, e), pid)
        if gating and not self.a.no_child_gating:
            try:
                sess.enable_child_gating()
            except Exception as e:
                self.host('gating-fail', '%s: %s' % (name, e), pid)
        self.host('attached', '%s (%s) script=%s gating=%s' % (
            name, why, info['script'] is not None, gating and not self.a.no_child_gating), pid)
        return True

    def on_detached(self, pid, reason, crash):
        with self.lock:
            info = self.sessions.get(pid)
            if info:
                info['alive'] = False
                if reason == 'connection-terminated' and self.a.persist_timeout > 0 and not self.stopping:
                    info['interrupted'] = True
        text = 'reason=%s' % reason
        if crash is not None:
            text += ' CRASH summary=%s' % getattr(crash, 'summary', crash)
            self.problems.append('crash pid=%s (%s): %s' % (pid, self.names.get(pid), getattr(crash, 'summary', crash)))
            rep = getattr(crash, 'report', None)
            if rep:
                with self.lock:
                    self.logf.write('---- crash report pid=%s ----\n%s\n----\n' % (pid, rep))
        if reason not in ('application-requested', 'process-replaced', 'process-terminated') or crash is not None:
            if not self.stopping:
                self.problems.append('detached pid=%s (%s): %s' % (pid, self.names.get(pid), reason))
        self.host('detached', text, pid)

    # ------------------------------------------------------------------ hijos (child gating)
    def on_child_added(self, *ev):
        self.q.put(ev[-1])

    def on_child_removed(self, *ev):
        self.host('child-gone', 'pid=%s' % getattr(ev[-1], 'pid', ev[-1]))

    def _handle_child(self, child):
        pid = child.pid
        path = child.path or ''
        base = os.path.basename(path)
        argv = list(child.argv) if child.argv else []
        parent = self.names.get(child.parent_pid, '?')
        text = 'origin=%s parent=%s(%s) path=%s argv=%s' % (
            child.origin, child.parent_pid, parent, path or '-', json.dumps(argv, ensure_ascii=False))
        text = tag_for(text) + text
        self.names[pid] = base or ('%s(fork)' % parent)
        rel = self.host('child', text, pid)
        if child.origin != 'fork':
            self.execs.append((rel, pid, 'child-' + str(child.origin), text))
        if self.stopping:
            return
        if child.origin == 'fork':
            # copia de un proceso ya instrumentado: solo gating para ver su exec
            self.attach(pid, '%s(fork)' % parent, load_script=False, gating=True, why='fork')
        elif is_script_name(base):
            # force: la sesion del fork de este pid queda reemplazada por el exec
            self.attach(pid, base, load_script=True, gating=gating_safe(base), why=str(child.origin), force=True)
        elif base in FOLLOW_NAMES:
            self.attach(pid, base, load_script=False, gating=True, why=str(child.origin) + '/seguir', force=True)

    def worker(self):
        while True:
            try:
                child = self.q.get(timeout=0.2)
            except queue.Empty:
                if self.stopping:
                    return
                continue
            if child is None:
                return
            try:
                self._handle_child(child)
            except Exception as e:
                self.host('host-error', 'hijo pid=%s: %r' % (child.pid, e))
            finally:
                # SIEMPRE reanudar el hijo gateado, pase lo que pase.
                try:
                    self.device.resume(child.pid)
                    self._line(child.pid, 'resumed', '', console=self.a.verbose)
                except Exception as e:
                    self.host('resume-fail', '%r' % (e,), child.pid)

    # ------------------------------------------------------------------ ciclo principal
    def poll_watch(self):
        try:
            procs = self.device.enumerate_processes()
        except Exception as e:
            self.host('poll-fail', '%r' % (e,))
            return
        for p in procs:
            if is_script_name(p.name) and p.pid not in self.sessions:
                self.attach(p.pid, p.name, load_script=True, gating=gating_safe(p.name), why='existente')

    def try_resume_interrupted(self):
        for pid, info in list(self.sessions.items()):
            if info.get('interrupted'):
                try:
                    info['session'].resume()
                    info['interrupted'] = False
                    info['alive'] = True
                    self.host('reconnected', 'sesion reanudada (%s)' % info['name'], pid)
                except Exception as e:
                    self._line(pid, 'resume-wait', '%r' % (e,), console=self.a.verbose)

    def run(self):
        a = self.a
        if a.device == 'usb':
            self.device = frida.get_usb_device(timeout=a.timeout)
        elif a.device == 'local':
            self.device = frida.get_local_device()
        else:
            self.device = frida.get_device(a.device, timeout=a.timeout)
        self.host('start', 'device=%s (%s) seconds=%s gating=%s ioctl=%s ioctl_setup=%s hook_loader=%s log=%s' % (
            self.device.name, self.device.id if a.device != 'usb' else 'usb', a.seconds,
            not a.no_child_gating, a.ioctl, a.ioctl_setup, a.hook_loader, self.log_path))
        for sig, cb in (('child-added', self.on_child_added), ('child-removed', self.on_child_removed),
                        ('lost', lambda *ev: self.host('device-lost', 'se perdio el dispositivo'))):
            try:
                self.device.on(sig, cb)
            except Exception as e:
                self.host('info', 'sin senal %s: %s' % (sig, e))
        try:
            self.device.on('process-crashed', lambda *ev: self.host(
                'proc-crash', '%s' % getattr(ev[-1], 'summary', ev[-1])))
        except Exception:
            pass

        wt = threading.Thread(target=self.worker, name='child-worker', daemon=True)
        wt.start()

        # --target admite una lista separada por comas; cada item es 'nombre', 'pid' o 'pid=nombre'.
        # La G3 no tiene ART: frida no puede enumerar procesos, asi que el lanzador pasa PIDs
        # (dji_glasses y el thirdparty-analog-host --serve preexistente, que es quien lanza los hijos).
        targets = []
        for item in [t.strip() for t in a.target.split(',') if t.strip()]:
            pid_s, _, nm = item.partition('=')
            if pid_s.isdigit():
                targets.append((int(pid_s), nm or pid_s))
            else:
                try:
                    targets += [(p.pid, p.name) for p in self.device.enumerate_processes() if p.name == item]
                except Exception as e:
                    self.host('error', 'no puedo enumerar procesos para %r: %r (usa pid)' % (item, e))
        if not targets:
            self.host('error', 'no encuentro el proceso %r (frida-ps -U lo deberia listar)' % a.target)
            self.problems.append('objetivo %s no encontrado' % a.target)
            self.shutdown(wt)
            return 2
        deadline = time.time() + a.seconds
        try:
            ok = [self.attach(pid, name, load_script=True, gating=gating_safe(name), why='objetivo')
                  for pid, name in targets]
            if not any(ok):
                self.host('error', 'no se pudo adjuntar al objetivo; ver plan B en docs/temas/FRIDA_TRACE_ANALOG.md')
                return 3
            if a.poll > 0:
                self.poll_watch()
            self.host('tracing', 'trazando %d s. Entra al analogico, deja video unos segundos y sal.' % a.seconds)
            next_poll = time.time() + a.poll if a.poll > 0 else None
            while time.time() < deadline:
                time.sleep(0.2)
                if next_poll and time.time() >= next_poll:
                    self.poll_watch()
                    self.try_resume_interrupted()
                    next_poll = time.time() + a.poll
            self.host('timeout', 'ventana de %d s cumplida' % a.seconds)
        except KeyboardInterrupt:
            self.host('interrupt', 'Ctrl+C: cerrando limpio')
        finally:
            self.shutdown(wt)
        return 0

    def shutdown(self, wt):
        try:
            signal.signal(signal.SIGINT, signal.SIG_IGN)   # que un 2.o Ctrl+C no corte la limpieza
        except Exception:
            pass
        self.stopping = True
        sessions = list(self.sessions.items())
        # 1) sin gating nuevo
        for pid, info in sessions:
            if info['alive']:
                try:
                    info['session'].disable_child_gating()
                except Exception:
                    pass
        # 2) vaciar la cola reanudando (el worker reanuda en su finally)
        wt.join(timeout=10)
        while True:
            try:
                child = self.q.get_nowait()
            except queue.Empty:
                break
            if child is not None:
                try:
                    self.device.resume(child.pid)
                    self.host('resumed', 'pendiente en cola reanudado', child.pid)
                except Exception as e:
                    self.host('resume-fail', '%r' % (e,), child.pid)
        # 3) cualquier hijo aun pendiente en el servidor
        try:
            for c in self.device.enumerate_pending_children():
                try:
                    self.device.resume(c.pid)
                    self.host('resumed', 'pendiente del servidor reanudado', c.pid)
                except Exception as e:
                    self.host('resume-fail', '%r' % (e,), c.pid)
        except Exception as e:
            self.host('info', 'enumerate_pending_children: %r' % (e,))
        # 4) estadisticas, descarga de scripts y desadjunte
        for pid, info in sessions:
            if not info['alive']:
                continue
            sc = info.get('script')
            if sc is not None:
                try:
                    self.host('stats', json.dumps(sc.exports_sync.stats()), pid)
                except Exception:
                    pass
                try:
                    sc.unload()
                except Exception:
                    pass
            try:
                info['session'].detach()
            except Exception:
                pass
        self.summary()
        self.logf.close()
        self.jsonf.close()

    # ------------------------------------------------------------------ resumen
    def summary(self):
        out = ['', '=' * 78, 'RESUMEN (lineas clave; detalle completo arriba y en el .jsonl)', '=' * 78]
        fb = [e for e in self.execs if '[FASTBOOT]' in e[3]]
        mb = [e for e in self.execs if '[MBCTRL]' in e[3]]
        bl = [e for e in self.execs if '[BRLOAD]' in e[3]]
        out.append('fastboot (%d):' % len(fb))
        out += ['  +%8.3f pid=%s %s' % (r, p, t) for r, p, _, t in fb]
        out.append('brload (%d):' % len(bl))
        out += ['  +%8.3f pid=%s %s' % (r, p, t) for r, p, _, t in bl]
        out.append('dji_mb_ctrl en orden (%d):' % len(mb))
        out += ['  +%8.3f pid=%s %s' % (r, p, t) for r, p, _, t in mb]
        up_calls = [x for x in self.av if x[2] == 'av-call' and 'upload' in x[3]]
        ses_calls = [x for x in self.av if x[2] == 'av-call' and 'session' in x[3]]
        up_dlsym = [x for x in self.dlsyms if 'upload' in (x[2].get('name') or '')]
        out.append('av_*session* llamadas: %d   av_*upload* llamadas: %d   dlsym(*upload*): %d' % (
            len(ses_calls), len(up_calls), len(up_dlsym)))
        for r, p, _, sym, d in up_calls:
            out.append('  +%8.3f pid=%s %s bufs=%s' % (r, p, sym, json.dumps(d.get('bufs'))))
        rem = [m for m in self.mod_events if m[2] == 'module-removed']
        if rem:
            out.append('modulos analog descargados durante la traza: %d (dlclose real del loader/plugin)' % len(rem))
        if self.problems:
            out.append('incidencias (%d):' % len(self.problems))
            out += ['  - ' + s for s in self.problems[:50]]
        if up_calls or up_dlsym:
            out.append('INDICIO B: se llamo/resolvio *upload* (objeto sellado al modem). Revisa len/sha256 de bufs.')
        elif mb:
            out.append('INDICIO A: sin *upload*; hay %d comandos dji_mb_ctrl (config pura). Revisa la secuencia.' % len(mb))
        else:
            out.append('SIN DATOS SUFICIENTES: ni upload ni dji_mb_ctrl. Comprueba que el analogico se activo '
                       'durante la ventana y que los adjuntes no fallaron (incidencias).')
        out.append('log: %s' % self.log_path)
        out.append('jsonl: %s' % self.jsonl_path)
        with self.lock:
            for line in out:
                self.logf.write(line + '\n')
                print(line, flush=True)


def parse_args(argv):
    ap = argparse.ArgumentParser(description='Trazador frida SOLO LECTURA del analogico del framework de terceros.')
    ap.add_argument('--seconds', type=int, default=180, help='duracion de la traza (10..1800), def 180')
    ap.add_argument('--target', default='dji_glasses',
                    help="objetivos separados por comas: nombre, pid o pid=nombre (def dji_glasses)")
    ap.add_argument('--device', default='usb', help="'usb' (def), 'local' (pruebas en el PC) o id de frida")
    ap.add_argument('--timeout', type=int, default=10, help='espera del dispositivo USB (s)')
    ap.add_argument('--poll', type=float, default=2.0, help='cada cuantos s buscar thirdparty-analog-host nuevos (0=off)')
    ap.add_argument('--no-child-gating', action='store_true', help='no seguir hijos (solo ganchos en los adjuntados)')
    ap.add_argument('--ioctl', choices=('off', 'children', 'all'), default='children',
                    help="ioctl usbfs: 'children' (def, no en dji_glasses), 'all' u 'off'")
    ap.add_argument('--ioctl-setup', action='store_true', help='decodificar cabecera de ioctl usbfs (control/bulk/urb)')
    ap.add_argument('--ioctl-max', type=int, default=2000)
    ap.add_argument('--open-max', type=int, default=3000)
    ap.add_argument('--hash-bytes', type=int, default=64)
    ap.add_argument('--attach-spawned', action='store_true',
                    help='adjuntar (sin gating) a los hijos thirdparty-analog* vistos en spawn-ret; OFF por defecto: '
                         'en gafas rompio el arranque del lector FM (traza 3)')
    ap.add_argument('--hook-loader', action='store_true',
                    help='enganchar av_protected_* dentro de libanalog_loader.so (riesgo si se descarga)')
    ap.add_argument('--persist-timeout', type=int, default=120,
                    help='segundos que una sesion sobrevive a un corte de ADB (0=off)')
    ap.add_argument('--js', default=DEFAULT_JS)
    ap.add_argument('--out', default=DEFAULT_OUT)
    ap.add_argument('-v', '--verbose', action='store_true')
    a = ap.parse_args(argv)
    if not 10 <= a.seconds <= 1800:
        ap.error('--seconds fuera de rango (10..1800)')
    a.hash_bytes = max(0, min(a.hash_bytes, 4096))
    return a


def main(argv=None):
    try:
        sys.stdout.reconfigure(encoding='utf-8', errors='replace')
    except Exception:
        pass
    a = parse_args(sys.argv[1:] if argv is None else argv)
    t = Tracer(a)
    return t.run()


if __name__ == '__main__':
    sys.exit(main())

// frida_trace_analog.js -- trazador SOLO LECTURA del analogico del framework de terceros (G3).
//
// Objetivo: ver QUE hace el framework de terceros al activar el analogico, para decidir si
// la salida CVBS del modem stock se activa por configuracion pura (A: dji_mb_ctrl / control
// USB) o por su objeto sellado subido al modem (B: av_protected_upload_v1 via el thunk
// av_runtime_upload_v1). Bitacora: docs/temas/FRIDA_TRACE_ANALOG.md.
//
// GARANTIA DE SOLO LECTURA (revisar antes de tocar este archivo):
//   - Solo Interceptor.attach con onEnter/onLeave que LEEN y llaman a send().
//   - Nada de Memory.write*, Memory.alloc*, Memory.patchCode, Interceptor.replace,
//     retval.replace, asignar args[i], NativeFunction/NativeCallback ni llamadas a funciones
//     del proceso objetivo. No se escriben archivos desde el objetivo (todo va por send()).
//   - Las unicas lecturas de memoria son: cadenas (rutas/argv), *pid de posix_spawn al
//     retorno, los 6 qwords de salida de av_*_session, y como mucho HASH_BYTES bytes de un
//     buffer (solo para su sha256; el contenido no se envia). Opcional (ioctlSetup): los
//     pocos bytes de la cabecera del argumento de un ioctl usbfs.
//   - listener.detach() solo retira NUESTROS ganchos (al llegar a un tope de conteo).
//
// Configuracion: globalThis.TRACE_CFG (el host antepone "globalThis.TRACE_CFG = {...};").
//   pathFilters : subcadenas de ruta a registrar en open/openat
//   hashBytes   : bytes iniciales de un buffer a hashear (sha256), def 64
//   openMax     : tope de eventos open por proceso (luego se retiran esos ganchos), def 3000
//   ioctl       : true = registrar ioctl de usbfs (fd de /dev/bus/usb o tipo 'U'), def false
//   ioctlSetup  : true = decodificar campos de cabecera de ioctl usbfs conocidos, def false
//   ioctlMax    : tope de eventos ioctl por proceso (luego se retira el gancho), def 2000
//   hookLoader  : true = enganchar tambien av_protected_* DENTRO de libanalog_loader.so.
//                 Def false: el thunk de libanalog_video.so hace dlopen/dlclose del loader en
//                 cada llamada; si el loader se descarga con ganchos puestos, revertirlos al
//                 salir podria tocar memoria ya desmapeada. Por defecto se observa la llamada
//                 en el thunk (mismos argumentos, f(in, out) directo) y la resolucion por dlsym.

'use strict';

var CFG = (typeof globalThis !== 'undefined' && globalThis.TRACE_CFG) || {};
function cfg(k, d) { return (CFG[k] === undefined || CFG[k] === null) ? d : CFG[k]; }

var PATH_FILTERS = cfg('pathFilters', ['modem_firmware', '/blackbox/system/thirdparty', '/tmp',
                                       '/data/local/tmp', '/dev/bus/usb', 'sparrow']);
var HASH_BYTES  = cfg('hashBytes', 64);
var OPEN_MAX    = cfg('openMax', 3000);
var IOCTL_ON    = !!cfg('ioctl', false);
var IOCTL_SETUP = !!cfg('ioctlSetup', false);
var IOCTL_MAX   = cfg('ioctlMax', 2000);
var HOOK_LOADER = !!cfg('hookLoader', false);
var ARGV_MAX    = 128;
var MAX_BUF_LEN = 64 * 1024 * 1024;

var LIBC = ['libc.so'];
var LIBDL = ['libdl.so', 'libc.so'];
var VIDEO_SO = 'libanalog_video.so';
var LOADER_SO = 'libanalog_loader.so';
var AV_VIDEO = ['av_runtime_session_v1', 'av_runtime_session_v2', 'av_runtime_upload_v1'];
var AV_LOADER = ['av_protected_session_v1', 'av_protected_session_v2', 'av_protected_upload_v1'];

var counts = { exec: 0, spawn: 0, open: 0, ioctl: 0, av: 0, dl: 0 };
var hookedAddr = {};          // direccion -> simbolo (evita alias open/open64)
var hookedMods = {};          // nombre@base -> true
var openListeners = [];
var ioctlListeners = [];
var usbFds = {};              // fd -> ruta /dev/bus/usb/... abierta en este proceso
var dlHandles = {};           // handle -> ruta (dlopen de rutas "analog")
var openCapped = false;
var ioctlCapped = false;

function emit(kind, d) {
    var tid = 0;
    try { tid = Process.getCurrentThreadId(); } catch (e) { /* sin tid */ }
    send({ t: 'ev', kind: kind, ts: Date.now(), pid: Process.id, tid: tid, d: d || {} });
}

function hex(n) { return '0x' + (n >>> 0).toString(16); }

function safeStr(p) {
    try { return p.isNull() ? null : p.readCString(); }
    catch (e) { return '<ilegible ' + p + '>'; }
}

function readStrArray(pp) {
    var out = [];
    try {
        if (pp.isNull()) return out;
        for (var i = 0; i < ARGV_MAX; i++) {
            var p = pp.add(i * Process.pointerSize).readPointer();
            if (p.isNull()) break;
            out.push(safeStr(p));
        }
    } catch (e) { out.push('<argv ilegible: ' + e.message + '>'); }
    return out;
}

function pathMatches(path) {
    if (!path) return false;
    for (var i = 0; i < PATH_FILTERS.length; i++) {
        if (path.indexOf(PATH_FILTERS[i]) !== -1) return true;
    }
    return false;
}

function findExport(mods, sym) {
    for (var i = 0; i < mods.length; i++) {
        var m = Process.findModuleByName(mods[i]);
        if (m) {
            var p = m.findExportByName(sym);
            if (p) return p;
        }
    }
    try { return Module.findGlobalExportByName(sym); } catch (e) { return null; }
}

function hookAt(p, sym, callbacks) {
    var key = p.toString();
    if (hookedAddr[key]) {
        emit('info', { msg: sym + ' es alias de ' + hookedAddr[key] + ' (ya enganchado)' });
        return null;
    }
    hookedAddr[key] = sym;
    try {
        return Interceptor.attach(p, callbacks);
    } catch (e) {
        emit('error', { msg: 'attach ' + sym + ': ' + e.message });
        return null;
    }
}

function hook(mods, sym, callbacks) {
    var p = findExport(mods, sym);
    if (!p) { emit('info', { msg: 'sin simbolo ' + sym }); return null; }
    return hookAt(p, sym, callbacks);
}

// Retira nuestros propios ganchos fuera del callback (setTimeout) para no tocar el
// Interceptor desde dentro de un onEnter/onLeave.
function retire(listeners, why) {
    setTimeout(function () {
        for (var i = 0; i < listeners.length; i++) {
            try { if (listeners[i]) listeners[i].detach(); } catch (e) { /* ya retirado */ }
        }
        emit('info', { msg: why });
    }, 0);
}

// ---------------------------------------------------------------------------------------
// Memoria: solo lectura acotada y con comprobacion de rango legible.
function readableRange(p, n) {
    try {
        if (p.isNull()) return null;
        var r = Process.findRangeByAddress(p);
        if (!r || r.protection.indexOf('r') === -1) return null;
        if (n !== undefined && p.add(n).compare(r.base.add(r.size)) > 0) return null;
        return r;
    } catch (e) { return null; }
}

function sha256Prefix(p, n) {
    if (n <= 0) return null;
    if (!readableRange(p, n)) return 'no-legible';
    try {
        var bytes = p.readByteArray(n);
        return Checksum.compute('sha256', bytes);
    } catch (e) { return 'err:' + e.message; }
}

function describeArg(p) {
    var r = readableRange(p);
    if (!r) return { v: p.toString() };
    var o = { v: p.toString(), prot: r.protection };
    if (r.file && r.file.path) o.map = r.file.path + '+' + hex(r.file.offset + p.sub(r.base).toInt32());
    return o;
}

// Pares (puntero legible, longitud plausible) en argumentos consecutivos.
function probeBuffers(a) {
    var out = [];
    for (var i = 0; i + 1 < a.length; i++) {
        var len = a[i + 1].toUInt32();
        var hi = a[i + 1].shr(32).toUInt32();
        if (hi !== 0 || len === 0 || len > MAX_BUF_LEN) continue;
        if (!readableRange(a[i])) continue;
        var n = Math.min(len, HASH_BYTES);
        out.push({ ptrArg: i, lenArg: i + 1, len: len, hashed: n, sha256: sha256Prefix(a[i], n) });
    }
    return out;
}

// ---------------------------------------------------------------------------------------
// 1) exec / spawn / system / popen
function hookExec() {
    [['execve', 0, 1], ['execv', 0, 1], ['execvp', 0, 1], ['execvpe', 0, 1]].forEach(function (s) {
        hook(LIBC, s[0], {
            onEnter: function (args) {
                counts.exec++;
                emit('exec', { fn: s[0], path: safeStr(args[s[1]]), argv: readStrArray(args[s[2]]) });
            },
            onLeave: function (retval) {
                // solo se llega aqui si exec fallo
                emit('exec-fail', { fn: s[0], ret: retval.toInt32() });
            }
        });
    });
    ['posix_spawn', 'posix_spawnp'].forEach(function (fn) {
        hook(LIBC, fn, {
            onEnter: function (args) {
                counts.spawn++;
                this.pidp = args[0];
                this.path = safeStr(args[1]);
                emit('spawn', { fn: fn, path: this.path, argv: readStrArray(args[4]) });
            },
            onLeave: function (retval) {
                var rc = retval.toInt32();
                var child = null;
                try { if (rc === 0 && !this.pidp.isNull()) child = this.pidp.readS32(); } catch (e) { /* */ }
                emit('spawn-ret', { fn: fn, path: this.path, rc: rc, child: child });
            }
        });
    });
    hook(LIBC, 'system', {
        onEnter: function (args) { counts.exec++; emit('system', { cmd: safeStr(args[0]) }); },
        onLeave: function (retval) { emit('system-ret', { rc: retval.toInt32() }); }
    });
    hook(LIBC, 'popen', {
        onEnter: function (args) { counts.exec++; emit('popen', { cmd: safeStr(args[0]), mode: safeStr(args[1]) }); }
    });
}

// ---------------------------------------------------------------------------------------
// 2) open / openat filtrados por ruta
function openHook(fn, pathIdx, flagsIdx) {
    var l = hook(LIBC, fn, {
        onEnter: function (args) {
            if (openCapped) return;
            var path = safeStr(args[pathIdx]);
            if (!pathMatches(path)) return;
            this.path = path;
            this.flags = args[flagsIdx].toInt32();
        },
        onLeave: function (retval) {
            if (this.path === undefined || openCapped) return;
            var fd = retval.toInt32();
            if (fd >= 0 && this.path.indexOf('/dev/bus/usb') === 0) usbFds[fd] = this.path;
            counts.open++;
            emit('open', { fn: fn, path: this.path, flags: hex(this.flags), fd: fd });
            if (counts.open >= OPEN_MAX) {
                openCapped = true;
                retire(openListeners, 'tope openMax=' + OPEN_MAX + ' alcanzado; ganchos open retirados');
            }
        }
    });
    if (l) openListeners.push(l);
}

function hookOpen() {
    openHook('open', 0, 1);
    openHook('open64', 0, 1);
    openHook('__open_2', 0, 1);
    openHook('openat', 1, 2);
    openHook('openat64', 1, 2);
    openHook('__openat_2', 1, 2);
}

// ---------------------------------------------------------------------------------------
// 3) ioctl de usbfs (opcional, con tope)
function usbfsDetail(nr, argp) {
    // Solo lectura de la cabecera del argumento (pocos bytes), layout aarch64 de linux/usbdevice_fs.h
    try {
        if (!readableRange(argp, 8)) return null;
        switch (nr) {
            case 0:  // USBDEVFS_CONTROL: u8 bRequestType, u8 bRequest, u16 wValue, u16 wIndex, u16 wLength
                return { ctrl: { bmRT: hex(argp.readU8()), bReq: hex(argp.add(1).readU8()),
                                 wValue: hex(argp.add(2).readU16()), wIndex: hex(argp.add(4).readU16()),
                                 wLength: argp.add(6).readU16() } };
            case 2:  // USBDEVFS_BULK: u32 ep, u32 len
                return { bulk: { ep: hex(argp.readU32()), len: argp.add(4).readU32() } };
            case 4:  // USBDEVFS_SETINTERFACE: u32 interface, u32 altsetting
                return { setif: { iface: argp.readU32(), alt: argp.add(4).readU32() } };
            case 5:  // USBDEVFS_SETCONFIGURATION: u32
            case 15: // USBDEVFS_CLAIMINTERFACE: u32
            case 16: // USBDEVFS_RELEASEINTERFACE: u32
                return { u32: argp.readU32() };
            case 10: // USBDEVFS_SUBMITURB: u8 type, u8 endpoint, ... i32 buffer_length @24
                if (!readableRange(argp, 28)) return null;
                return { urb: { type: argp.readU8(), ep: hex(argp.add(1).readU8()), len: argp.add(24).readS32() } };
            default:
                return null;
        }
    } catch (e) { return null; }
}

function hookIoctl() {
    if (!IOCTL_ON) return;
    var l = hook(LIBC, 'ioctl', {
        onEnter: function (args) {
            if (ioctlCapped) return;
            var fd = args[0].toInt32();
            var req = args[1].toUInt32();
            var type = (req >>> 8) & 0xff;
            var known = Object.prototype.hasOwnProperty.call(usbFds, fd);
            if (!known && type !== 0x55) return;           // 0x55 = 'U' (usbfs)
            var nr = req & 0xff;
            var d = { fd: fd, req: hex(req), type: hex(type), nr: nr,
                      size: (req >>> 16) & 0x3fff, dir: (req >>> 30) & 3, usbfd: known };
            if (IOCTL_SETUP && type === 0x55) {
                var det = usbfsDetail(nr, args[2]);
                if (det) d.arg = det;
            }
            this.d = d;
        },
        onLeave: function (retval) {
            if (!this.d || ioctlCapped) return;
            this.d.rc = retval.toInt32();
            counts.ioctl++;
            emit('ioctl', this.d);
            if (counts.ioctl >= IOCTL_MAX) {
                ioctlCapped = true;
                retire(ioctlListeners, 'tope ioctlMax=' + IOCTL_MAX + ' alcanzado; ganchos ioctl/close retirados');
            }
        }
    });
    if (l) ioctlListeners.push(l);
    var c = hook(LIBC, 'close', {
        onEnter: function (args) {
            var fd = args[0].toInt32();
            if (Object.prototype.hasOwnProperty.call(usbFds, fd)) delete usbFds[fd];
        }
    });
    if (c) ioctlListeners.push(c);
}

// ---------------------------------------------------------------------------------------
// 4) exports del plugin analog-video (thunks) y, opcionalmente, del loader
function avCallbacks(modName, sym) {
    var isSession = sym.indexOf('session') !== -1;
    return {
        onEnter: function (args) {
            counts.av++;
            var a = [];
            for (var i = 0; i < 6; i++) a.push(args[i]);
            this.a = a;
            this.t0 = Date.now();
            emit('av-call', { mod: modName, sym: sym, args: a.map(describeArg), bufs: probeBuffers(a) });
        },
        onLeave: function (retval) {
            var d = { mod: modName, sym: sym, ret: retval.toInt32(), ms: Date.now() - this.t0 };
            if (isSession && readableRange(this.a[1], 48)) {
                var q = [];
                try {
                    for (var i = 0; i < 6; i++) q.push(this.a[1].add(i * 8).readU64().toString());
                } catch (e) { /* */ }
                d.out6 = q;
            }
            emit('av-ret', d);
        }
    };
}

function hookAvModule(m) {
    var isLoader = (m.name === LOADER_SO);
    if (isLoader && !HOOK_LOADER) {
        emit('info', { msg: LOADER_SO + ' presente en ' + m.base + ' (no se engancha dentro: hookLoader=false)' });
        return;
    }
    var key = m.name + '@' + m.base;
    if (hookedMods[key]) return;
    hookedMods[key] = true;
    var syms = isLoader ? AV_LOADER : AV_VIDEO;
    var got = [];
    syms.forEach(function (s) {
        var p = m.findExportByName(s);
        if (!p) return;
        if (hookAt(p, m.name + '!' + s, avCallbacks(m.name, s))) got.push(s);
    });
    emit('av-hooks', { mod: m.name, base: m.base.toString(), path: m.path, hooked: got });
}

function scanAvModules() {
    [VIDEO_SO, LOADER_SO].forEach(function (n) {
        var m = Process.findModuleByName(n);
        if (m) hookAvModule(m);
    });
}

function hookDl() {
    // dlsym de nombres av_* (asi se ve si alguien resuelve av_protected_upload_v1)
    hook(LIBDL, 'dlsym', {
        onEnter: function (args) {
            var n = safeStr(args[1]);
            if (n && n.indexOf('av_') === 0) { this.n = n; this.h = args[0]; }
        },
        onLeave: function (retval) {
            if (!this.n) return;
            counts.dl++;
            emit('dlsym', { name: this.n, handle: this.h.toString(),
                            lib: dlHandles[this.h.toString()] || null, ret: retval.toString() });
        }
    });
    ['dlopen', 'android_dlopen_ext'].forEach(function (fn) {
        hook(LIBDL, fn, {
            onEnter: function (args) {
                var p = safeStr(args[0]);
                if (p && (p.indexOf('analog') !== -1 || p.indexOf('/blackbox/system/thirdparty') !== -1)) this.p = p;
            },
            onLeave: function (retval) {
                if (!this.p) return;
                counts.dl++;
                if (!retval.isNull()) dlHandles[retval.toString()] = this.p;
                emit('dlopen', { fn: fn, path: this.p, handle: retval.toString() });
                scanAvModules();   // respaldo si no hay observador de modulos
            }
        });
    });
    hook(LIBDL, 'dlclose', {
        onEnter: function (args) {
            var h = args[0].toString();
            if (dlHandles[h]) { counts.dl++; emit('dlclose', { path: dlHandles[h], handle: h }); }
        }
    });
}

function watchModules() {
    if (typeof Process.attachModuleObserver !== 'function') {
        emit('info', { msg: 'sin Process.attachModuleObserver; se usa el respaldo por dlopen' });
        return;
    }
    try {
        Process.attachModuleObserver({
            onAdded: function (m) {
                if (m.name === VIDEO_SO || m.name === LOADER_SO) {
                    emit('module-added', { name: m.name, base: m.base.toString(), path: m.path });
                    hookAvModule(m);
                }
            },
            onRemoved: function (m) {
                if (m.name === VIDEO_SO || m.name === LOADER_SO) {
                    emit('module-removed', { name: m.name, base: m.base.toString() });
                }
            }
        });
    } catch (e) {
        emit('error', { msg: 'attachModuleObserver: ' + e.message });
    }
}

// ---------------------------------------------------------------------------------------
function main() {
    var mm = null;
    try { mm = Process.mainModule; } catch (e) { /* */ }
    emit('hello', {
        main: mm ? mm.path : null, arch: Process.arch, platform: Process.platform,
        cfg: { ioctl: IOCTL_ON, ioctlSetup: IOCTL_SETUP, hookLoader: HOOK_LOADER,
               openMax: OPEN_MAX, ioctlMax: IOCTL_MAX, hashBytes: HASH_BYTES, pathFilters: PATH_FILTERS },
        video: !!Process.findModuleByName(VIDEO_SO), loader: !!Process.findModuleByName(LOADER_SO)
    });
    hookExec();
    hookOpen();
    hookIoctl();
    hookDl();
    scanAvModules();
    watchModules();
    emit('ready', { hooks: Object.keys(hookedAddr).length });
}

rpc.exports = {
    stats: function () {
        return { counts: counts, usbFds: Object.keys(usbFds).length,
                 openCapped: openCapped, ioctlCapped: ioctlCapped };
    }
};

main();

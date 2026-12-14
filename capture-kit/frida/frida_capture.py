#!/usr/bin/env python3
r"""
frida_capture.py — Driver Frida para thirdparty-companion.exe (Fase C / D3)

Uso:
  python frida_capture.py spawn --exe "D:\\Descargas\\thirdparty-companion.exe" --args "connect --server https://thirdparty.technology" --session session-20261124
  python frida_capture.py attach --pid 1234 --session session-20261124
  python frida_capture.py selftest --exe "C:\\Windows\\System32\\notepad.exe"  (prueba del kit sin USB/gafas)

Salida (dentro de --outdir, por defecto captures\<session>\frida\):
  logs\master.jsonl, logs\usb_libusb.jsonl, logs\kernel32_usb.jsonl, logs\net.jsonl,
  logs\files.jsonl, logs\process.jsonl, logs\module.jsonl, logs\hook_err.jsonl
  dumps\dump_XXXXX_<tag>.bin
"""
import argparse
import base64
import json
import os
import shlex
import sys
import threading
import time
from pathlib import Path

try:
    import frida
except ImportError:
    print("FALTA: pip install frida frida-tools", file=sys.stderr)
    sys.exit(2)

SCRIPT_PATH = Path(__file__).parent / "master.js"
CATS = ["master", "usb_libusb", "kernel32_usb", "net", "files", "process", "module", "logh_key", "dump_skip", "dump_err", "hook_err", "selftest"]


class Writer:
    def __init__(self, outdir: Path):
        self.outdir = outdir
        self.logs = outdir / "logs"
        self.dumps = outdir / "dumps"
        self.logs.mkdir(parents=True, exist_ok=True)
        self.dumps.mkdir(parents=True, exist_ok=True)
        self._lock = threading.Lock()
        self._files = {}
        self.dump_count = 0
        for c in CATS:
            self._files[c] = open(self.logs / f"{c}.jsonl", "a", encoding="utf-8")

    def write_log(self, cat, obj):
        line = json.dumps({"cat": cat, **obj}, ensure_ascii=False, default=str)
        with self._lock:
            f = self._files.get(cat)
            if f is None:
                f = open(self.logs / f"{cat}.jsonl", "a", encoding="utf-8")
                self._files[cat] = f
            f.write(line + "\n")
            f.flush()

    def write_dump(self, msg):
        seq = msg.get("seq", self.dump_count)
        self.dump_count += 1
        try:
            b64s = msg["b64"]
            if len(b64s) % 4:
                b64s += "=" * (4 - len(b64s) % 4)
            raw = base64.b64decode(b64s)
        except Exception as e:
            with self._lock:
                f = self._files.setdefault("dump_err", open(self.logs / "dump_err.jsonl", "a", encoding="utf-8"))
                f.write(json.dumps({"tag": msg.get("tag"), "err": str(e)}) + "\n")
                f.flush()
            print(f"[dump_err] {msg.get('tag')}: {e}")
            return
        tag = str(msg.get("tag", "x")).replace("\\", "_").replace("/", "_")[:80]
        path = self.dumps / f"dump_{seq:05d}_{msg.get('ts',0)}_{tag}.bin"
        path.write_bytes(raw)
        meta = {
            "file": str(path),
            "tag": msg.get("tag"),
            "seq": seq,
            "ts": msg.get("ts"),
            "size": len(raw),
            "sha256": _sha256(raw),
        }
        with self._lock:
            f = self._files.setdefault("dumps", open(self.logs / "dumps.jsonl", "a", encoding="utf-8"))
            f.write(json.dumps(meta, ensure_ascii=False) + "\n")
            f.flush()

    def close(self):
        for f in self._files.values():
            try:
                f.close()
            except Exception:
                pass


def _sha256(b: bytes) -> str:
    import hashlib
    return hashlib.sha256(b).hexdigest()


def run(target: frida.core.Device, exe: str | None, args: list[str], outdir: Path, selftest: bool, spawn: bool, script_path: Path = SCRIPT_PATH):
    script_src = script_path.read_text(encoding="utf-8")
    writer = Writer(outdir)
    print("[stage] writer inicializado", flush=True)
    sessions = []
    sessions_lock = threading.Lock()
    cfg = {'dumpDir': str(outdir), 'sessionName': outdir.parent.name, 'selfTest': selftest, 'maxDumpKB': 512}
    injected_src = "globalThis.__THIRDPARTY_CFG = " + json.dumps(cfg) + ";\n" + script_src

    def make_on_message(proc_pid):
        def on_message(message, data):
            t = message.get("type")
            if t == "send":
                payload = message.get("payload")
                if isinstance(payload, dict):
                    ptype = payload.get("type")
                    if ptype == "log":
                        writer.write_log(payload.get("cat", "?"), {"pid": proc_pid, **{k: v for k, v in payload.items() if k != "type"}})
                        print(f"[LOG pid={proc_pid}] {payload.get('cat')}: {json.dumps(payload.get('data', {}), ensure_ascii=False)[:200]}")
                    elif ptype == "dump":
                        writer.write_dump(payload)
                        print(f"[DUMP pid={proc_pid}] {payload.get('tag')} ({payload.get('size')} bytes)")
                    else:
                        writer.write_log("master", {"pid": proc_pid, **payload})
                else:
                    writer.write_log("master", {"pid": proc_pid, "raw": str(payload)})
            elif t == "error":
                writer.write_log("hook_err", {"pid": proc_pid, "frida_error": message.get("description")})
                print(f"[FRIDA-ERR pid={proc_pid}] {message.get('description')}", file=sys.stderr)
        return on_message

    def attach_and_load(proc_pid: int, label: str):
        s = target.attach(proc_pid)
        try:
            s.enable_child_gating()
        except Exception as e:
            writer.write_log("hook_err", {"pid": proc_pid, "err": f"enable_child_gating: {e}"})
        sc = s.create_script(injected_src)
        sc.on("message", make_on_message(proc_pid))
        sc.load()
        with sessions_lock:
            sessions.append((proc_pid, s, sc))
        writer.write_log("process", {"event": "frida_attached", "pid": proc_pid, "label": label})
        print(f"[ok] hooks + child-gating activos en pid={proc_pid} ({label})", flush=True)
        return s

    def handle_child(child):
        writer.write_log("process", {
            "event": "child_added",
            "pid": child.pid,
            "parent_pid": child.parent_pid,
            "origin": str(child.origin),
            "path": child.path,
            "argv": child.argv,
        })
        print(f"[child] detectado pid={child.pid} (padre={child.parent_pid}) path={child.path}", flush=True)
        try:
            attach_and_load(child.pid, f"child:{child.path or child.identifier}")
        except Exception as e:
            writer.write_log("hook_err", {"pid": child.pid, "err": f"child_attach: {e}"})
            print(f"[child-err] no se pudo hookear pid={child.pid}: {e}", file=sys.stderr)
        finally:
            try:
                target.resume(child.pid)
            except Exception as e:
                print(f"[child-resume-err] pid={child.pid}: {e}", file=sys.stderr)

    def on_child_added(child):
        threading.Thread(target=handle_child, args=(child,), daemon=True).start()

    target.on("child-added", on_child_added)

    try:
        if spawn and exe:
            print(f"[spawn] {exe} {' '.join(args)}", flush=True)
            print("[stage] target.spawn()...", flush=True)
            pid = target.spawn([exe] + args)
            print(f"[stage] spawn pid={pid}", flush=True)
            attach_and_load(pid, f"root:{exe}")
            target.resume(pid)
        else:
            pid = int(args[0]) if args else None
            attach_and_load(pid, "attach")
        print(f"[ok] monitoreo recursivo activo (pid={pid}). Ctrl+C para detener.", flush=True)

        if selftest:
            time.sleep(3.0)
            dumps = list(writer.dumps.glob("*.bin"))
            ok = len(dumps) >= 1
            print(f"[selftest] dumps escritos: {len(dumps)} -> {'PASS' if ok else 'FAIL'}", flush=True)
            writer.close()
            return 0 if ok else 1

        try:
            while True:
                time.sleep(1)
        except KeyboardInterrupt:
            print("\n[stop] desprendiendo todas las sesiones...")
    except KeyboardInterrupt:
        pass
    except Exception as e:
        print(f"[error] {e}", file=sys.stderr)
    finally:
        with sessions_lock:
            for _, s, _ in sessions:
                try:
                    s.detach()
                except Exception:
                    pass
        writer.close()
    return 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("mode", choices=["spawn", "attach", "selftest"])
    ap.add_argument("--exe", default=None)
    ap.add_argument("--args", nargs="*", default=[])
    ap.add_argument("--pid", type=int, default=None)
    ap.add_argument("--session", default=None)
    ap.add_argument("--outdir", default=None)
    ap.add_argument("--script", default=None)
    args = ap.parse_args()

    sp = Path(args.script) if args.script else SCRIPT_PATH
    if args.outdir:
        outdir = Path(args.outdir)
    else:
        ts = time.strftime("%Y%m%d-%H%M%S")
        base = Path(r"<REPO_ROOT>\captures")
        name = args.session or f"session-{ts}"
        outdir = base / name / "frida"

    if args.mode == "spawn":
        if not args.exe:
            print("spawn requiere --exe", file=sys.stderr)
            return 2
        spawn_args = shlex.split(args.args[0]) if len(args.args) == 1 and " " in args.args[0] else args.args
        return run(frida.get_local_device(), args.exe, spawn_args, outdir, selftest=False, spawn=True, script_path=sp)
    elif args.mode == "attach":
        if not args.pid:
            print("attach requiere --pid", file=sys.stderr)
            return 2
        return run(frida.get_local_device(), None, [str(args.pid)], outdir, selftest=False, spawn=False, script_path=sp)
    else:  # selftest
        exe = args.exe or r"C:\Windows\System32\notepad.exe"
        return run(frida.get_local_device(), exe, [], outdir, selftest=True, spawn=True, script_path=sp)


if __name__ == "__main__":
    sys.exit(main() or 0)

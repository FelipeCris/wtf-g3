#!/usr/bin/env python3
"""
usbpacp.py — Wrapper de USBPcapCMD (captura de bus USB) + listado de dispositivos.

Uso:
  python usbpacp.py list
  python usbpacp.py start --out captures\\session-x\\usb-bus.pcap --duration 0   (0 = infinito)
  python usbpacp.py check --pcap captures\\session-x\\usb-bus.pcap   (verifica frames con tshark)
"""
import argparse
import json
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

USBPACP_CMD = r"C:\Program Files\USBPcap\USBPcapCMD.exe"
TSHARK = r"C:\Program Files\Wireshark\tshark.exe"


def run_cmd(cmd, **kw):
    return subprocess.run(cmd, capture_output=True, text=True, **kw)


def list_usbpcap_interfaces():
    if not Path(USBPACP_CMD).exists():
        return []
    r = run_cmd([USBPACP_CMD, "--extcap-interfaces"], timeout=15)
    return re.findall(r"\{value=([^}]+)\}", r.stdout or "")


def do_list():
    # Listamos interfaces activas de USBPcap y dispositivos PnP de Windows
    ifaces = list_usbpcap_interfaces()
    print("Interfaces USBPcap:", ", ".join(ifaces) if ifaces else "(ninguna)")
    r = run_cmd([
        "powershell", "-NoProfile", "-Command",
        "Get-PnpDevice -Class USB -PresentOnly -ErrorAction SilentlyContinue | "
        "Format-Table -AutoSize Status, Class, FriendlyName, InstanceId | Out-String -Width 200"
    ], timeout=30)
    print("Dispositivos USB (PnP):")
    print(r.stdout)
    if r.stderr:
        print("STDERR:", r.stderr)
    # Verificar que el driver USBPcap está cargado
    r2 = run_cmd(["powershell", "-NoProfile", "-Command",
                 "Get-Service -Name USBPcap -ErrorAction SilentlyContinue | Format-Table Status, Name | Out-String"])
    print("Driver USBPcap:")
    print(r2.stdout)
    return 0


def do_start(out: str, duration: int, device: str | None = None):
    if not Path(USBPACP_CMD).exists():
        print("FALTA USBPcapCMD en", USBPACP_CMD, file=sys.stderr)
        return 2
    if not device:
        ifaces = list_usbpcap_interfaces()
        device = ifaces[0] if ifaces else r"\\.\USBPcap1"
    outp = Path(out)
    outp.parent.mkdir(parents=True, exist_ok=True)
    cmd = [USBPACP_CMD, "-d", device, "-A", "--inject-descriptors", "-o", str(outp)]
    print("[start]", " ".join(cmd))
    p = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    if duration > 0:
        time.sleep(duration)
        p.terminate()
    else:
        try:
            p.wait()
        except KeyboardInterrupt:
            p.terminate()
    try:
        out_s, err_s = p.communicate(timeout=10)
    except subprocess.TimeoutExpired:
        p.kill()
        out_s, err_s = p.communicate()
    print("USBPcapCMD stdout:", out_s[:2000])
    print("USBPcapCMD stderr:", err_s[:2000])
    size = outp.stat().st_size if outp.exists() else 0
    print(f"[result] pcap={outp} size={size} rc={p.returncode}")
    return 0 if size > 0 else 1


def do_check(pcap: str):
    p = Path(pcap)
    if not p.exists():
        print("pcap no existe:", pcap, file=sys.stderr)
        return 2
    print(f"archivo: {p} ({p.stat().st_size} bytes)")
    if not Path(TSHARK).exists():
        print("tshark no encontrado — usar Wireshark GUI", file=sys.stderr)
        return 0
    r = run_cmd([TSHARK, "-r", str(p), "-c", "30", "-V"], timeout=60)
    lines = [l for l in r.stdout.splitlines() if l.strip()]
    print(f"frames capturados (primeros 30): {len(lines)} líneas de detalle")
    print("\n".join(lines[:60]))
    # conteo total rápido
    r2 = run_cmd([TSHARK, "-r", str(p), "-q", "-z", "io,stat,0"], timeout=60)
    print("resumen tshark -q -z io,stat,0:")
    print(r2.stdout[:3000])
    return 0


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("list")
    st = sub.add_parser("start")
    st.add_argument("--out", required=True)
    st.add_argument("--duration", type=int, default=0)
    st.add_argument("--device", default=None, help=r"Ej: \\.\USBPcap1 (auto-detectado si se omite)")
    ck = sub.add_parser("check")
    ck.add_argument("--pcap", required=True)
    a = ap.parse_args()
    if a.cmd == "list":
        return do_list()
    if a.cmd == "start":
        return do_start(a.out, a.duration, a.device)
    if a.cmd == "check":
        return do_check(a.pcap)


if __name__ == "__main__":
    sys.exit(main() or 0)

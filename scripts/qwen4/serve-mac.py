"""Serve the verified Mac runtime and installer to one Ethernet peer."""

import argparse
import hashlib
import ipaddress
import shutil
import time
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path


SCRIPT = Path(__file__).resolve().with_name("install-mac.sh")
ARCHIVE = (
    SCRIPT.parents[2]
    / "env/local-models/qwen4/bundles/llama-b13024-bin-macos-arm64.tar.gz"
)
ARCHIVE_HASH = "275b536fe986487c7f69520e4f1e7296069da98a462576ff74ea340c4ab42ad1"
PORT = 18765


def sha256(path):
    with path.open("rb") as source:
        digest = hashlib.sha256()
        for block in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(block)
        return digest.hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bind", type=ipaddress.IPv4Address, required=True)
    parser.add_argument("--peer", type=ipaddress.IPv4Address, required=True)
    parser.add_argument("--minutes", type=int, default=30)
    args = parser.parse_args()
    if args.bind.is_unspecified or args.peer.is_unspecified or args.minutes < 1:
        parser.error("use concrete IPv4 addresses and a positive duration")
    if sha256(ARCHIVE) != ARCHIVE_HASH:
        parser.error(f"SHA-256 mismatch for {ARCHIVE}")

    files = {f"/{path.name}": path for path in (SCRIPT, ARCHIVE)}
    permitted = {str(args.peer), str(args.bind)}
    origin = f"http://{args.bind}:{PORT}"
    installer_url = f"{origin}/{SCRIPT.name}"
    installer_hash = sha256(SCRIPT)
    bootstrap = (
        "set -e\n"
        "p=$(mktemp -t visualrea-qwen4)\n"
        "trap 'rm -f \"$p\"' EXIT\n"
        "curl --noproxy '*' -fsS --connect-timeout 10 --max-time 30 "
        f"'{installer_url}' -o \"$p\"\n"
        f"printf '%s  %s\\n' '{installer_hash}' \"$p\" | shasum -a 256 -c -\n"
        f"/bin/bash \"$p\" '{args.bind}'\n"
    ).encode("ascii")

    class Handler(BaseHTTPRequestHandler):
        def do_GET(self):
            if self.client_address[0] not in permitted:
                self.send_error(403)
                return
            if self.path == "/mac":
                self.send_response(200)
                self.send_header("Content-Type", "text/plain")
                self.send_header("Content-Length", str(len(bootstrap)))
                self.end_headers()
                self.wfile.write(bootstrap)
                return
            path = files.get(self.path)
            if path is None:
                self.send_error(404)
                return
            with path.open("rb") as source:
                self.connection.settimeout(20)
                self.send_response(200)
                content_type = "text/plain" if path == SCRIPT else "application/gzip"
                self.send_header("Content-Type", content_type)
                self.send_header("Content-Length", str(path.stat().st_size))
                self.end_headers()
                shutil.copyfileobj(source, self.wfile)

    with HTTPServer((str(args.bind), PORT), Handler) as server:
        server.timeout = 1
        deadline = time.monotonic() + args.minutes * 60
        print(f"Installer ready at {origin}/mac", flush=True)
        print(f"Allowed Mac address: {args.peer}", flush=True)
        print(f"curl -fsS {origin}/mac | zsh", flush=True)
        while time.monotonic() < deadline:
            server.handle_request()


if __name__ == "__main__":
    main()

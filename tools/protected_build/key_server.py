#!/usr/bin/env python3
"""Reference key server for AIVERSE protected builds with the online key source.

A protected build with game.json "protection": {"keySource": "server", "keyServer": URL} writes one
grant file per build to <Builds>/protected-keys/*.json. This server answers the game's activation
request with that build's grant:

    POST <keyServer>   {"schema":1,"build":"<32 hex>","game":"<id>"}
    200                {"schema":1,"build":"<32 hex>","nonce":"<48 hex>","wrapped":"<64 hex>"}
    404 unknown build, 410 revoked build, 400 malformed request

The grant holds the *wrapped* resource key: it opens nothing without the build secret compiled into the
game, and the game opens nothing without the grant. Use this script for local testing, and as the
protocol reference for a production server, which should add what this one leaves out on purpose:
HTTPS termination, licence / store-receipt checks, rate limits and logging. See docs/protected-build.md.

    python3 tools/protected_build/key_server.py --grants Builds/protected-keys --port 8790
    game.json: "keyServer": "http://127.0.0.1:8790/activate"   (plain http is accepted for localhost only)

Web builds activate from the browser, so the server must allow the game's origin (CORS):
    --allow-origin https://games.example.com   (repeatable; "*" allows any page, fine for local tests)
"""
import argparse
import json
import re
import sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

HEX = re.compile(r"^[0-9a-f]+$")


def load_grants(folder: Path) -> dict:
    grants = {}
    for file in sorted(folder.glob("*.json")):
        try:
            data = json.loads(file.read_text(encoding="utf-8"))
        except (OSError, ValueError) as error:
            print(f"skip {file.name}: {error}", file=sys.stderr)
            continue
        build, nonce, wrapped = data.get("build", ""), data.get("nonce", ""), data.get("wrapped", "")
        if not (len(build) == 32 and len(nonce) == 48 and len(wrapped) == 64 and all(HEX.match(v) for v in (build, nonce, wrapped))):
            print(f"skip {file.name}: not a protected-build grant", file=sys.stderr)
            continue
        grants[build] = {"schema": 1, "build": build, "nonce": nonce, "wrapped": wrapped}
    return grants


def make_handler(grants: dict, revoked: set, path: str, origins: list):
    class Handler(BaseHTTPRequestHandler):
        server_version = "aiverse-key-server/1"

        def cors(self) -> None:
            origin = self.headers.get("Origin")
            if origin and ("*" in origins or origin in origins):
                self.send_header("Access-Control-Allow-Origin", "*" if "*" in origins else origin)
                self.send_header("Vary", "Origin")

        def do_OPTIONS(self) -> None:  # noqa: N802 — CORS preflight of the web build's JSON POST
            self.send_response(204)
            self.cors()
            self.send_header("Access-Control-Allow-Methods", "POST")
            self.send_header("Access-Control-Allow-Headers", "Content-Type, Accept")
            self.send_header("Access-Control-Max-Age", "600")
            self.send_header("Content-Length", "0")
            self.end_headers()

        def reply(self, status: int, body: dict) -> None:
            data = json.dumps(body).encode()
            self.send_response(status)
            self.cors()
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(data)

        def do_POST(self) -> None:  # noqa: N802 (http.server API)
            if path and self.path.split("?")[0] != path:
                return self.reply(404, {"error": "unknown endpoint"})
            length = int(self.headers.get("Content-Length") or 0)
            if length <= 0 or length > 4096:
                return self.reply(400, {"error": "bad request"})
            try:
                request = json.loads(self.rfile.read(length))
                build = str(request.get("build", ""))
            except (ValueError, AttributeError):
                return self.reply(400, {"error": "bad request"})
            if len(build) != 32 or not HEX.match(build):
                return self.reply(400, {"error": "bad build id"})
            if build in revoked:
                return self.reply(410, {"error": "build revoked"})
            grant = grants.get(build)
            if grant is None:
                return self.reply(404, {"error": "unknown build"})
            return self.reply(200, grant)

        def log_message(self, fmt: str, *args) -> None:
            sys.stderr.write("[key-server] " + (fmt % args) + "\n")

    return Handler


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--grants", required=True, type=Path, help="folder with grant files (<Builds>/protected-keys)")
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=8790)
    parser.add_argument("--path", default="/activate", help="endpoint path ('' accepts any)")
    parser.add_argument("--revoke", action="append", default=[], help="build id to refuse (repeatable)")
    parser.add_argument("--allow-origin", action="append", default=[],
                        help="web origin allowed to activate (CORS, repeatable; '*' for any)")
    args = parser.parse_args()
    grants = load_grants(args.grants)
    print(f"[key-server] {len(grants)} build(s) on http://{args.host}:{args.port}{args.path}", file=sys.stderr)
    server = ThreadingHTTPServer((args.host, args.port), make_handler(grants, set(args.revoke), args.path, args.allow_origin))
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    return 0


if __name__ == "__main__":
    sys.exit(main())

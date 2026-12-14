#!/usr/bin/env python3
"""Private loopback device API for a TLS-terminating development gateway."""
import argparse
import json
import os
from http.server import BaseHTTPRequestHandler, HTTPServer
from urllib.parse import urlsplit
from store import Store, BridgeError

MAX_BODY = 24 * 1024 * 1024
ROUTES = {
    "/v1/pair": ("redeem_pairing", ("code", "build", "project"), False),
    "/v1/feedback": ("submit_feedback", ("feedback_id", "epoch", "serial", "tick", "revision",
                                          "task", "original", "marked"), True),
    "/v1/patches": ("list_patches", (), True),
    "/v1/patch": ("get_patch", ("patch_id",), True),
    "/v1/receipt": ("report_patch", ("patch_id", "status", "receipt"), True),
    "/v1/relaunch": ("submit_relaunch", ("patch_id", "bundle"), True),
    "/v1/local-patch": ("record_local_patch", ("feedback_id", "patch_id", "kind", "target", "payload",
                                               "status", "receipt"), True),
    "/v1/patch-state": ("patch_state", ("patch_id",), True),
    "/v1/module": ("get_module", ("patch_id", "sha256"), True),
}
# Optional request fields, appended in this order when present (Stage 36: the owner's chosen option).
OPTIONAL = {"/v1/receipt": ("option",)}


def valid_web_origin(value):
    try:
        p = urlsplit(value)
        return (p.scheme == "https" and bool(p.hostname) and p.username is None and
                p.password is None and not p.path and not p.query and not p.fragment and
                not any(ord(ch) < 33 or ord(ch) > 126 for ch in value) and
                value == "https://" + p.netloc)
    except ValueError:
        return False


class DeviceHandler(BaseHTTPRequestHandler):
    def setup(self):
        super().setup()
        self.connection.settimeout(15)

    def log_message(self, *_):
        # Do not log request paths, tokens, feedback, or payloads.
        pass

    def origin_allowed(self):
        origins=self.headers.get_all("Origin", [])
        return not origins or (len(origins)==1 and
            origins[0] in getattr(self.server,"web_origins",frozenset()))

    def cors_headers(self):
        # CORS is not authentication. Device bearer checks still run.
        self.send_header("Vary","Origin")
        if self.headers.get("Origin") and self.origin_allowed():
            self.send_header("Access-Control-Allow-Origin",self.headers["Origin"])

    def do_OPTIONS(self):
        self.close_connection=True
        requested=self.headers.get("Access-Control-Request-Headers","")
        names={h.strip().lower() for h in requested.split(",") if h.strip()}
        if (self.path not in ROUTES or not self.headers.get("Origin") or
            not self.origin_allowed() or
            self.headers.get("Access-Control-Request-Method")!="POST" or
            not names.issubset({"authorization","content-type"})):
            self.send_json(403,{"error":"preflight refused"})
            return
        self.send_response(204)
        self.cors_headers()
        self.send_header("Access-Control-Allow-Methods","POST, OPTIONS")
        self.send_header("Access-Control-Allow-Headers","Authorization, Content-Type")
        self.send_header("Access-Control-Max-Age","300")
        self.send_header("Cache-Control","no-store")
        self.send_header("Content-Length","0")
        self.send_header("Connection","close")
        self.end_headers()

    def send_json(self, status, value):
        data = json.dumps(value, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
        self.send_response(status)
        self.cors_headers()
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(data)

    def do_POST(self):
        self.close_connection = True
        if not self.origin_allowed():
            self.send_json(403,{"error":"origin refused"})
            return
        if self.path not in ROUTES:
            self.send_json(404, {"error":"unknown route"})
            return
        try:
            if (self.headers.get("Transfer-Encoding") is not None or
                len(self.headers.get_all("Content-Length", [])) != 1 or
                self.headers.get("Content-Type") != "application/json"):
                raise BridgeError("invalid request")
            size = int(self.headers["Content-Length"])
            if not 0 < size <= MAX_BODY:
                self.send_json(413, {"error":"request too large"})
                return
            raw = self.rfile.read(size)
            if len(raw) != size:
                raise BridgeError("truncated request")
            data = json.loads(raw)
            method, fields, authenticated = ROUTES[self.path]
            optional = OPTIONAL.get(self.path, ())
            if not isinstance(data, dict) or not set(fields) <= set(data) or not set(data) <= set(fields) | set(optional):
                raise BridgeError("invalid request fields")
            args = [data[k] for k in fields] + [data[k] for k in optional if k in data]
            if authenticated:
                auth = self.headers.get("Authorization", "")
                try:
                    identity = self.server.store.identity(auth[7:]) if auth.startswith("Bearer ") else None
                except BridgeError:
                    identity = None
                if identity is None:
                    # Unknown, expired or replaced device token: 401 tells a device that restored a saved
                    # session to forget it and pair again (auto-pairing); nothing else is revealed.
                    self.send_json(401, {"error":"unauthorized"})
                    return
                if identity["role"] != "device":
                    raise BridgeError("unauthorized")
                args.insert(0, auth[7:])
            result = getattr(self.server.store, method)(*args)
            self.send_json(200, result)
        except (BridgeError, ValueError, TypeError, UnicodeError, KeyError):
            self.send_json(400, {"error":"request refused"})
        except (OSError, TimeoutError):
            pass
        except Exception:
            self.send_json(500, {"error":"bridge unavailable"})


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--db", required=True)
    parser.add_argument("--port", type=int, default=8766)
    parser.add_argument("--web-origin",action="append",default=[],help="Exact trusted HTTPS game origin; repeat for multiple origins")
    args = parser.parse_args()
    if not all(valid_web_origin(origin) for origin in args.web_origin):
        parser.error("web origins must be exact HTTPS origins")
    os.umask(0o077)
    # Never bind publicly or terminate TLS here. Gateway MUST enforce TLS,
    # request/rate/time limits and route only the specified endpoints.
    with HTTPServer(("127.0.0.1", args.port), DeviceHandler) as server:
        server.store = Store(args.db)
        server.web_origins=frozenset(args.web_origin)
        server.serve_forever()


if __name__ == "__main__":
    main()

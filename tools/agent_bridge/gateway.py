#!/usr/bin/env python3
"""AIVERSE Agent Bridge TLS gateway for a local network (LAN) development computer.

Serves the device API (/v1/*, the same routes and store calls as device_http.py) over HTTPS on the
computer's LAN address, with connection, rate, body and pairing-attempt limits, and optionally runs
a local "wake" command when new MARKUP feedback arrives. Standard library only.

The MCP agent side is NOT exposed here: local agents launch server.py over stdio. A remote HTTPS
host (cloud VM, tunnel) can run the same gateway behind its own certificate later; see
docs/agent-bridge.md "Run it on your computer".
"""
import json
import os
import shlex
import socket
import ssl
import subprocess
import sys
import threading
import time
from collections import defaultdict, deque
from http.server import HTTPServer
from socketserver import ThreadingMixIn

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from device_http import DeviceHandler, ROUTES  # noqa: E402
from store import Store  # noqa: E402

# Per-route request body caps (bytes). Feedback carries two PNGs (8 MiB each) as base64.
ROUTE_BODY = {
    "/v1/pair": 1024,
    "/v1/feedback": 24 * 1024 * 1024,
    "/v1/patches": 1024,
    "/v1/patch": 1024,
    "/v1/receipt": 16 * 1024,
    "/v1/relaunch": 22 * 1024 * 1024,
    "/v1/local-patch": 24 * 1024 * 1024,
    "/v1/patch-state": 1024,
    "/v1/module": 1024,
}
MAX_CONNECTIONS = 16
RATE_WINDOW = 10.0          # seconds
RATE_REQUESTS = 40          # requests per client address per window
PAIR_FAIL_WINDOW = 300.0    # seconds
PAIR_FAILS_PER_CLIENT = 5   # failed pairing attempts per client address per window
PAIR_FAILS_TOTAL = 20       # failed pairing attempts from all clients per window
HANDSHAKE_TIMEOUT = 10


class Limits:
    """In-memory sliding windows. Addresses are used only as keys and never logged."""

    def __init__(self):
        self.lock = threading.Lock()
        self.requests = defaultdict(deque)
        self.pair_fails = defaultdict(deque)
        self.pair_fails_all = deque()

    @staticmethod
    def _trim(q, now, window):
        while q and now - q[0] > window:
            q.popleft()

    def allow_request(self, client):
        now = time.monotonic()
        with self.lock:
            q = self.requests[client]
            self._trim(q, now, RATE_WINDOW)
            if len(q) >= RATE_REQUESTS:
                return False
            q.append(now)
            if len(self.requests) > 4096:   # bound memory for scanning clients
                for k in [k for k, v in self.requests.items() if not v]:
                    del self.requests[k]
            return True

    def pairing_blocked(self, client):
        now = time.monotonic()
        with self.lock:
            q = self.pair_fails[client]
            self._trim(q, now, PAIR_FAIL_WINDOW)
            self._trim(self.pair_fails_all, now, PAIR_FAIL_WINDOW)
            return len(q) >= PAIR_FAILS_PER_CLIENT or len(self.pair_fails_all) >= PAIR_FAILS_TOTAL

    def pairing_failed(self, client):
        now = time.monotonic()
        with self.lock:
            self.pair_fails[client].append(now)
            self.pair_fails_all.append(now)


class Waker:
    """Runs the configured local command once per new feedback burst (single flight, coalesced).

    The command gets AIVERSE_FEEDBACK_ID and AIVERSE_BRIDGE_HOME in its environment; no credential is
    passed (the agent's MCP server reads its own token file). Output goes to a private log file.
    """

    def __init__(self, argv, home, log_path, timeout=1800):
        self.argv, self.home, self.log_path, self.timeout = argv, home, log_path, timeout
        self.lock = threading.Lock()
        self.running = False
        self.pending = None
        self.runs = 0

    def notify(self, feedback_id):
        with self.lock:
            if self.running:
                self.pending = feedback_id
                return
            self.running = True
        threading.Thread(target=self._loop, args=(feedback_id,), daemon=True).start()

    def _loop(self, feedback_id):
        while feedback_id:
            env = dict(os.environ, AIVERSE_FEEDBACK_ID=feedback_id, AIVERSE_BRIDGE_HOME=self.home)
            env.pop("AIVERSE_BRIDGE_TOKEN", None)
            started = time.strftime("%H:%M:%S")
            rc = None
            try:
                fd = os.open(self.log_path, os.O_WRONLY | os.O_CREAT | os.O_APPEND, 0o600)
                with os.fdopen(fd, "a", encoding="utf-8") as log:
                    log.write("\n=== wake %s feedback %s\n" % (time.strftime("%F %T"), feedback_id))
                    log.flush()
                    rc = subprocess.run(self.argv, env=env, stdout=log, stderr=subprocess.STDOUT,
                                        stdin=subprocess.DEVNULL, timeout=self.timeout).returncode
            except subprocess.TimeoutExpired:
                rc = "timeout"
            except OSError as e:
                rc = "not started (%s)" % e.__class__.__name__
            self.runs += 1
            print("%s wake: agent run for new feedback finished (%s, started %s)" %
                  (time.strftime("%H:%M:%S"), rc, started), flush=True)
            with self.lock:
                feedback_id, self.pending = self.pending, None
                if not feedback_id:
                    self.running = False


class GatewayHandler(DeviceHandler):
    server_version = "AIVERSE-Bridge"
    sys_version = ""

    def client_key(self):
        return self.client_address[0] if self.client_address else "?"

    def send_json(self, status, value):
        self._status = status
        self._result = value
        super().send_json(status, value)

    def refuse(self, status, message, size, route, t0):
        # Read (and drop) a small unread body first so the client sees the status, not a reset.
        if 0 < size <= 64 * 1024:
            try:
                self.rfile.read(size)
            except OSError:
                pass
        self.send_json(status, {"error": message})
        self.log_line(route, status, size, t0)

    def log_line(self, route, status, size, t0):
        # Route, status, size and time only: no addresses, tokens, codes, task text or payloads.
        if self.server.verbose:
            print("%s POST %s %s %s %.0f ms" % (time.strftime("%H:%M:%S"), route, status,
                                                human(size), (time.monotonic() - t0) * 1000), flush=True)

    def do_GET(self):
        self.close_connection = True
        if self.path != "/v1/health":
            self.send_json(404, {"error": "unknown route"})
            return
        if not self.server.limits.allow_request(self.client_key()):
            self.send_json(429, {"error": "too many requests"})
            return
        # Reachability check for the device hint and the launcher self-test. No session data.
        self.send_json(200, {"bridge": "aiverse", "api": 1})

    def do_POST(self):
        t0 = time.monotonic()
        self.close_connection = True
        self._status, self._result = None, None
        route = self.path if self.path in ROUTES else "?"
        client = self.client_key()
        try:
            size = int(self.headers.get("Content-Length", "0"))
        except ValueError:
            size = -1
        if not self.server.limits.allow_request(client):
            return self.refuse(429, "too many requests", size, route, t0)
        if route in ROUTE_BODY and size > ROUTE_BODY[route]:
            return self.refuse(413, "request too large", size, route, t0)
        if route == "/v1/pair" and self.server.limits.pairing_blocked(client):
            return self.refuse(429, "too many pairing attempts; wait five minutes", size, route, t0)
        super().do_POST()
        status = self._status
        if route == "/v1/pair" and status != 200:
            self.server.limits.pairing_failed(client)
        if route == "/v1/pair" and status == 200:
            print("%s device paired" % time.strftime("%H:%M:%S"), flush=True)
        if (route == "/v1/feedback" and status == 200 and isinstance(self._result, dict) and
                not self._result.get("duplicate")):
            fid = self._result.get("feedback_id", "")
            print("%s new MARKUP feedback %s" % (time.strftime("%H:%M:%S"), fid), flush=True)
            if self.server.waker:
                self.server.waker.notify(fid)
        if route == "/v1/receipt" and status == 200:
            print("%s device result recorded" % time.strftime("%H:%M:%S"), flush=True)
        self.log_line(route, status, size, t0)


def human(n):
    if n is None or n < 0:
        return "-"
    return "%d B" % n if n < 1024 else "%.1f KB" % (n / 1024) if n < 1 << 20 else "%.1f MB" % (n / (1 << 20))


class TLSGateway(ThreadingMixIn, HTTPServer):
    daemon_threads = True
    allow_reuse_address = True
    request_queue_size = 32

    def __init__(self, address, cert, key, store, *, web_origins=(), waker=None, verbose=True):
        self.context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        self.context.minimum_version = ssl.TLSVersion.TLSv1_2
        self.context.load_cert_chain(cert, key)
        self.store, self.web_origins, self.waker, self.verbose = store, frozenset(web_origins), waker, verbose
        self.limits = Limits()
        self.slots = threading.BoundedSemaphore(MAX_CONNECTIONS)
        super().__init__(address, GatewayHandler)

    def process_request(self, request, client_address):
        if not self.slots.acquire(blocking=False):
            self.shutdown_request(request)   # connection limit reached
            return
        try:
            super().process_request(request, client_address)
        except Exception:
            self.slots.release()
            raise

    def process_request_thread(self, request, client_address):
        try:
            super().process_request_thread(request, client_address)
        finally:
            self.slots.release()

    def finish_request(self, request, client_address):
        # TLS handshake in the worker thread, so a slow client cannot stall accept().
        request.settimeout(HANDSHAKE_TIMEOUT)
        try:
            tls = self.context.wrap_socket(request, server_side=True)
        except (ssl.SSLError, OSError):
            return
        try:
            super().finish_request(tls, client_address)
        finally:
            try:
                tls.close()
            except OSError:
                pass

    def handle_error(self, request, client_address):
        pass   # never print tracebacks with request data


def serve(host, port, cert, key, db, *, web_origins=(), wake_argv=None, home=None, verbose=True):
    store = Store(db)
    waker = Waker(wake_argv, home, os.path.join(home, "wake.log")) if wake_argv else None
    server = TLSGateway((host, port), cert, key, store, web_origins=web_origins, waker=waker, verbose=verbose)
    return server


def main():
    import argparse
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--db", required=True)
    parser.add_argument("--host", required=True, help="Address to bind (the computer's LAN address)")
    parser.add_argument("--port", type=int, default=8443)
    parser.add_argument("--cert", required=True)
    parser.add_argument("--key", required=True)
    parser.add_argument("--on-feedback", default="", help="Command run on new feedback (no shell)")
    parser.add_argument("--home", default=".")
    args = parser.parse_args()
    os.umask(0o077)
    server = serve(args.host, args.port, args.cert, args.key, args.db,
                   wake_argv=shlex.split(args.on_feedback) if args.on_feedback else None, home=args.home)
    print(json.dumps({"listening": True, "port": args.port}), flush=True)
    server.serve_forever()


if __name__ == "__main__":
    main()

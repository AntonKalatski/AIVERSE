#!/usr/bin/env python3
"""Local web server for AIVERSE web builds: COOP/COEP headers (threads need cross-origin isolation),
no caching, wasm MIME type.

  python3 tools/web/serve.py <dir> [--port 8000] [--no-isolation]

--no-isolation leaves the headers out, like GitHub Pages, to test a staged build's service worker.
"""
import argparse
import functools
import http.server


class Handler(http.server.SimpleHTTPRequestHandler):
    isolation = True
    extensions_map = {**http.server.SimpleHTTPRequestHandler.extensions_map, ".wasm": "application/wasm"}

    def end_headers(self):
        if self.isolation:
            self.send_header("Cross-Origin-Opener-Policy", "same-origin")
            self.send_header("Cross-Origin-Embedder-Policy", "require-corp")
        self.send_header("Cache-Control", "no-store")
        super().end_headers()


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("dir")
    p.add_argument("--port", type=int, default=8000)
    p.add_argument("--bind", default="127.0.0.1")
    p.add_argument("--no-isolation", action="store_true")
    a = p.parse_args()
    Handler.isolation = not a.no_isolation
    server = http.server.ThreadingHTTPServer((a.bind, a.port), functools.partial(Handler, directory=a.dir))
    print(f"serving {a.dir} on http://{a.bind}:{a.port}/ (COOP/COEP {'on' if Handler.isolation else 'off'})")
    server.serve_forever()


if __name__ == "__main__":
    main()

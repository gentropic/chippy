# /// script
# requires-python = ">=3.10"
# ///
"""Dev server for the agentkit characters: static files from the repo root (so a page can import ../agentkit/),
plus POST /save?app=<dir>&dir=sheet|out&name=<file> that writes the body into <repo>/<app>/<sheet|out>/.

Localhost only. Pages use /save for the model sheet and the Agent export (out/<name>.bmp + .txt).
Run:  uv run serve.py [port]   (default 8767), then open http://127.0.0.1:8767/<app>/
"""
import functools
import os
import http.server
import pathlib
import re
import sys
import urllib.parse

ROOT = pathlib.Path(__file__).resolve().parent.parent   # the repo root


class Handler(http.server.SimpleHTTPRequestHandler):
    def do_POST(self):
        u = urllib.parse.urlparse(self.path)
        q = urllib.parse.parse_qs(u.query)
        app, sub, name = (q.get(k, [""])[0] for k in ("app", "dir", "name"))
        if (u.path != "/save" or not re.fullmatch(r"[a-z0-9-]+", app) or not (ROOT / app).is_dir()
                or sub not in ("sheet", "out") or not re.fullmatch(r"[a-z0-9@-]+\.(png|json|bmp|txt|pak)", name)):
            self.send_error(400, "POST /save?app=<dir>&dir=sheet|out&name=<lowercase-name>.png|json|bmp|txt|pak")
            return
        n = int(self.headers.get("Content-Length", 0))
        if not 0 < n <= 400_000_000:
            self.send_error(413)
            return
        out = ROOT / app / sub
        out.mkdir(exist_ok=True)
        tmp = out / (name + ".tmp")   # write, then swap in: a player that has the old file open keeps its copy
        tmp.write_bytes(self.rfile.read(n))
        os.replace(tmp, out / name)
        self.send_response(204)
        self.end_headers()


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8767
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", port), functools.partial(Handler, directory=str(ROOT)))
    print(f"agentkit: http://127.0.0.1:{port}/<app>/")
    srv.serve_forever()

# /// script
# requires-python = ">=3.10"
# ///
"""Dev server for Chip: static files, plus POST /save?name=<x>[&dir=sheet|out|out/glb] that writes the body into ./sheet/ or ./out/.

Localhost only. The page uses /save to store renders (the model sheet) and the Agent export (out/chip.bmp + chip.txt).
Run:  uv run serve.py [port]   (default 8766), then open http://127.0.0.1:8766/
"""
import functools
import http.server
import pathlib
import re
import sys
import urllib.parse

ROOT = pathlib.Path(__file__).parent


class Handler(http.server.SimpleHTTPRequestHandler):
    def do_POST(self):
        u = urllib.parse.urlparse(self.path)
        q = urllib.parse.parse_qs(u.query)
        name, sub = q.get("name", [""])[0], q.get("dir", ["sheet"])[0]
        if u.path != "/save" or sub not in ("sheet", "out", "out/glb") or not re.fullmatch(r"[a-z0-9-]+\.(png|json|bmp|txt|glb)", name):
            self.send_error(400, "POST /save?name=<lowercase-name>.png|json|bmp|txt|glb[&dir=sheet|out|out/glb]")
            return
        n = int(self.headers.get("Content-Length", 0))
        if not 0 < n <= 400_000_000:
            self.send_error(413)
            return
        out = ROOT / sub
        out.mkdir(parents=True, exist_ok=True)
        (out / name).write_bytes(self.rfile.read(n))
        self.send_response(204)
        self.end_headers()


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8766
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", port), functools.partial(Handler, directory=str(ROOT)))
    print(f"chip: http://127.0.0.1:{port}/")
    srv.serve_forever()

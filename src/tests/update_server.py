#!/usr/bin/env python3
# update_server.py <folder> <port> -- stands in for the builds branch of the public repo in the update tests.
# GET /<file> serves <folder>/<file>; zips are redirected to /cdn/<file> as GitHub does. Any Authorization header
# gets 400: Materia must never send credentials.
import http.server, os, sys

ROOT, PORT = sys.argv[1], int(sys.argv[2])

class H(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def send(self, code, body=b"", headers=()):
        self.send_response(code)
        for k, v in headers: self.send_header(k, v)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)
    def do_GET(self):
        path = self.path.split("?")[0].lstrip("/")
        if self.headers.get("Authorization"): return self.send(400, b"credentials sent")
        if path.startswith("cdn/"): path = path[4:]
        elif path.endswith(".zip"): return self.send(302, b"", [("Location", "/cdn/" + path)])
        f = os.path.join(ROOT, os.path.basename(path))
        if not os.path.isfile(f): return self.send(404, b"not found")
        with open(f, "rb") as fh: self.send(200, fh.read())

http.server.ThreadingHTTPServer(("127.0.0.1", PORT), H).serve_forever()

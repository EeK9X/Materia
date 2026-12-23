#!/usr/bin/env python3
# update_server.py <folder> <port> -- stands in for the builds branch of the public repo in the update tests.
# GET /<file> serves <folder>/<file>; zips are redirected as GitHub does, first to /cdn/<file> (same host), then to
# //host/raw/<file> (a link without its scheme). Any Authorization header
# gets 400: Materia must never send credentials.
# GET /plain/<file> stands in for raw.githubusercontent.com (no redirect). While <folder>/limited exists, the API side
# answers with the status written in it (403 or 429, as at GitHub's hourly limit; 0 hangs up); <folder>/limited-plain does the same
# for /plain/. Every request is a line in <folder>/requests.log.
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
        path = self.path.split("?")[0]
        with open(os.path.join(ROOT, "requests.log"), "a") as log: log.write(path + "\n")
        if self.headers.get("Authorization"): return self.send(400, b"credentials sent")
        plain = path.startswith("/plain/")
        limited = os.path.join(ROOT, "limited-plain" if plain else "limited")
        if not path.startswith(("/raw/", "/cdn/")) and os.path.isfile(limited):
            with open(limited) as fh: code = int(fh.read())
            if not code: self.close_connection = True; return            # 0: hangs up without an answer
            return self.send(code, b"{}")
        if plain: path = path[7:]
        elif path.startswith("/raw/"): path = path[5:]
        elif path.startswith("/cdn/"): return self.send(302, b"", [("Location", "//127.0.0.1:%d/raw/%s" % (PORT, path[5:]))])
        elif path.endswith(".zip"): return self.send(302, b"", [("Location", "/cdn/" + path.lstrip("/"))])
        else: path = path.lstrip("/")
        if "/" in path: return self.send(404, b"not found")
        f = os.path.join(ROOT, path)
        if not os.path.isfile(f): return self.send(404, b"not found")
        with open(f, "rb") as fh: self.send(200, fh.read())

http.server.ThreadingHTTPServer(("127.0.0.1", PORT), H).serve_forever()

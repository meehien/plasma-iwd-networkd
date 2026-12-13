#!/usr/bin/env python3
"""Connectivity-check test server: /ok answers like ping.archlinux.org/nm-check.txt,
/redirect is a captive-portal style 302, /login a portal page with status 200."""
import http.server, sys

class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path == "/ok":
            self.reply(200, b"NetworkManager is online\n")
        elif self.path == "/redirect":
            self.send_response(302); self.send_header("Location", "http://portal.example/login"); self.end_headers()
        elif self.path == "/login":
            self.reply(200, b"<html>Please log in</html>")
        else:
            self.reply(404, b"no")
    def reply(self, code, body):
        self.send_response(code); self.send_header("Content-Length", str(len(body))); self.end_headers(); self.wfile.write(body)
    def log_message(self, *a):
        pass

http.server.HTTPServer(("127.0.0.1", int(sys.argv[1])), H).serve_forever()

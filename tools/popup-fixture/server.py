import http.server, sys
class H(http.server.SimpleHTTPRequestHandler):
    def do_POST(self):
        self.send_response(200); self.send_header('Content-Type','text/html'); self.end_headers(); self.wfile.write(b'posted')
    def log_message(self, fmt, *a): sys.stderr.write('srv: ' + (fmt % a) + '\n'); sys.stderr.flush()
http.server.ThreadingHTTPServer(('127.0.0.1', int(sys.argv[1])), H).serve_forever()

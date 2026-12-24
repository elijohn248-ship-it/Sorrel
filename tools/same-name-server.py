#!/usr/bin/env python3
"""Local server for SORREL_SAMENAMETEST: /file?1 to /file?6 are answered together, all as "Report.pdf"
(even numbers as "report.pdf", the same file to a Mac disk). Usage: same-name-server.py <port>"""
import http.server
import sys
import threading

gate = threading.Barrier(6)


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        download = self.path.startswith('/file?')
        body = self.path[6:].encode() if download else b'<!doctype html><title>page</title>page'
        if download:
            try:
                gate.wait(timeout=4)
            except threading.BrokenBarrierError:
                pass
        self.send_response(200)
        self.send_header('Content-Type', 'application/octet-stream' if download else 'text/html')
        if download:
            name = 'report.pdf' if int(body) % 2 == 0 else 'Report.pdf'
            self.send_header('Content-Disposition', 'attachment; filename="%s"' % name)
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)


http.server.ThreadingHTTPServer(('127.0.0.1', int(sys.argv[1])), Handler).serve_forever()

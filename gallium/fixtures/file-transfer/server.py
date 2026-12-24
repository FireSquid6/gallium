# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Loopback-only byte fixture. Never reads a request path from disk."""

from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

PAYLOAD = bytes(range(256)) * 256
PAGE = b'''<!doctype html><title>Files ready</title>
<style>body{background:#eeffee;margin:0}input,a,p{display:block;height:60px;font:20px sans-serif}</style>
<input type=file id=pick><a href=/download download>Download 64 KiB</a>
<a href=/large download>Oversize</a><a href=/redirect download>Redirect</a>
<a href=/short download>Truncated</a><p id=result>Ready</p>
<script>
function show(text) {document.title = result.textContent = text;}
pick.oncancel = () => show('Cancelled');
pick.onchange = async () => {
  const file = pick.files[0];
  const response = await fetch('/check', {method:'POST',body:file});
  show(response.ok ? 'Exact ' + file.name : 'Mismatch');
};
</script>'''


class Handler(BaseHTTPRequestHandler):
    def do_POST(self):
        length = int(self.headers.get('Content-Length', -1))
        ok = (self.path == '/check' and length == len(PAYLOAD) and
              self.rfile.read(length) == PAYLOAD)
        self.send_response(204 if ok else 400)
        self.end_headers()

    def do_GET(self):
        if self.path == '/redirect':
            self.send_response(302)
            self.send_header('Location', '/download')
            self.end_headers()
            return
        data = {'/': PAGE, '/download': PAYLOAD, '/short': PAYLOAD,
                '/large': PAYLOAD + b'x'}.get(self.path)
        if data is None:
            self.send_error(404)
            return
        self.send_response(200)
        if self.path == '/':
            self.send_header('Content-Type', 'text/html')
        else:
            self.send_header('Content-Type', 'application/octet-stream')
            self.send_header('Content-Disposition', 'attachment; filename="../../forbidden.sh"')
        self.send_header('Content-Length', str(len(data)))
        self.end_headers()
        self.wfile.write(data[:-1] if self.path == '/short' else data)


if __name__ == '__main__':
    ThreadingHTTPServer(('127.0.0.1', 38795), Handler).serve_forever()

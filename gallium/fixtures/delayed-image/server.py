# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Open /first, /heavy or /stale once each; POST the same path to release."""

from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import struct
import threading
import zlib


def chunk(kind, data):
    return (struct.pack('>I', len(data)) + kind + data +
            struct.pack('>I', zlib.crc32(kind + data)))


def split_png(left, right):
    row = b'\0' + left * 256 + right * 256
    return (b'\x89PNG\r\n\x1a\n' +
            chunk(b'IHDR', struct.pack('>IIBBBBB', 512, 512, 8, 2, 0, 0, 0)) +
            chunk(b'IDAT', zlib.compress(row * 512)) + chunk(b'IEND', b''))


IMAGE = split_png(b'\xff\0\0', b'\0\xff\0')
SECOND = split_png(b'\xff\0\xff', b'\0\xff\xff')
GATES = {path: threading.Event() for path in ('/first', '/stale', '/heavy')}
PAGE = b'''<!doctype html><title>Delayed image</title>
<style>body{margin:0;font:24px sans-serif} button,img{display:block}
button{width:240px;height:64px;font:inherit} b{position:absolute;left:80px;
 top:144px;width:40px;height:40px;background:blue}</style>
<button onclick="this.textContent='Clicked';this.style.background='yellow'">Click me</button>
<img width=200 height=200 src="%s.png"><b></b>Reserved space'''


class Handler(BaseHTTPRequestHandler):
    def reply(self, body, mime='text/html'):
        self.send_response(200)
        self.send_header('Cache-Control', 'no-store')
        self.send_header('Content-Type', mime)
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.path in GATES:
            page = PAGE % self.path.encode()
            if self.path == '/heavy':
                page += b'<img style="position:absolute;left:220px;top:64px" width=200 height=200 src="/second.png">'
            self.reply(page)
        elif self.path == '/reset':
            self.reply(b'<!doctype html><title>Reset</title>New document')
        elif self.path == '/second.png':
            self.log_message('holding %s', self.path)
            GATES['/heavy'].wait()
            self.reply(SECOND, 'image/png')
        elif self.path.endswith('.png') and self.path[:-4] in GATES:
            self.log_message('holding %s', self.path)
            GATES[self.path[:-4]].wait()
            self.reply(IMAGE, 'image/png')
        else:
            self.send_error(404)

    def do_POST(self):
        if self.path not in GATES:
            self.send_error(404)
            return
        GATES[self.path].set()
        self.reply(b'released')


if __name__ == '__main__':
    ThreadingHTTPServer(('127.0.0.1', 38794), Handler).serve_forever()

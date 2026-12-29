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


def png(width, height, rows):
    return (b'\x89PNG\r\n\x1a\n' +
            chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0)) +
            chunk(b'IDAT', zlib.compress(rows)) + chunk(b'IEND', b''))


def split_png(left, right, marker=False):
    row = b'\0' + left * 256 + right * 256
    middle = b'\0' + left * 240 + b'\x1b\x37\x93' * 32 + right * 240
    return png(512, 512, row * 240 + (middle if marker else row) * 32 + row * 240)


IMAGE = split_png(b'\xff\0\0', b'\0\xff\0', marker=True)
SECOND = split_png(b'\xff\0\xff', b'\0\xff\xff')
GATES = {path: threading.Event() for path in ('/first', '/stale', '/heavy')}
PAGE = b'''<!doctype html><title>Delayed image</title>
<style>body{margin:0;font:24px sans-serif} button,img{display:block}
button{width:240px;height:64px;font:inherit} b{position:absolute;left:80px;
 top:144px;width:40px;height:40px;background:blue}</style>
<button onclick="this.textContent='Clicked';this.style.background=this.style.background==='yellow'?'orange':'yellow'">Click me</button>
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
        elif self.path == '/capacity':
            self.reply(PAGE % b'/heavy' + b'''<style>img{width:512px;height:512px}
            b{left:236px;top:300px}</style>
            <img style="position:absolute;left:532px;top:64px" src="/second.png">''')
        elif self.path == '/markers':
            self.reply(b'''<!doctype html><title>Markers</title><style>
            body{margin:0}div{height:32px;width:32px;background:url(/sprite.png) -8px 0 no-repeat}
            b,i{position:absolute;left:8px;top:8px;width:8px;height:8px;background:blue}
            i{left:16px;background:rgba(0,0,255,.5)}</style>
            <div></div><div style="background-position:-40px 0"></div><b></b><i></i>
            <script>onclick=()=>{let b=document.querySelector('b');
            b.hidden=!b.hidden}</script>''')
        elif self.path == '/sprite.png':
            edge = b'\x73\x13\x92' * 8
            left = b'\xff\0\0' * 32
            covered = b'\xff\0\0' * 8 + b'\x1b\x37\x93' * 8 + b'\xff\0\0' * 16
            self.reply(png(80, 32, b''.join(
                b'\0' + edge + (covered if 8 <= y < 16 else left) + b'\0\xff\0' * 32 + edge
                for y in range(32))), 'image/png')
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

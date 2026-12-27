# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Two loopback origins of generic color blocks; see README.md."""

from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import struct
import threading
import zlib

PORT = 38796
SIZE = 32
COLORS = {
    'plain': b'\x20\x90\x40', 'background': b'\xc0\x20\x20',
    'canvas': b'\x20\x20\xc0', 'denied': b'\xc0\xc0\x20',
    'masked': b'\xc0\x20\xc0', 'granted': b'\x20\xc0\xc0',
    'before': b'\x60\x30\x10', 'after': b'\x10\x30\x60',
}
GATE = threading.Event()


def png(color, truncated=False):
    def chunk(kind, data):
        return (struct.pack('>I', len(data)) + kind + data +
                struct.pack('>I', zlib.crc32(kind + data)))
    header = (b'\x89PNG\r\n\x1a\n' +
              chunk(b'IHDR', struct.pack('>IIBBBBB', SIZE, SIZE, 8, 2, 0, 0, 0)))
    if truncated:
        return header
    return (header + chunk(b'IDAT', zlib.compress((b'\0' + color * SIZE) * SIZE)) +
            chunk(b'IEND', b''))


DIRECT = f'''<!doctype html><title>Direct</title>
<style>body{{margin:0}}img{{display:block;height:64px;object-fit:cover}}</style>
<img width=64 src="http://localhost:{PORT}/plain.png">
<img width=32 src="http://localhost:{PORT}/plain.png">'''

PAGE = '''<!doctype html><title>Loading fixture</title>
<style>body{margin:0;font:16px sans-serif} img,div{display:block;width:64px;height:64px}
.crop{width:32px;object-fit:cover} .bg{background:url(OTHER/background.png) 0/cover no-repeat}
.half{opacity:.5}</style>
<img src="OTHER/plain.png"><img class="crop" src="OTHER/plain.png">
<img class="half" src="OTHER/plain.png"><div class="bg"></div>
<img crossorigin src="OTHER/granted.png"><img crossorigin src="OTHER/denied.png">
<img src="OTHER/truncated.png"><img id="swap" src="/before.png">
<script>
const source = new Image();
source.onload = () => {
  const canvas = document.createElement('canvas');
  const context = canvas.getContext('2d');
  context.drawImage(source, 0, 0);
  let result = 'READABLE';
  try { context.getImageData(0, 0, 1, 1); } catch (error) { result = error.name; }
  onload = null;
  document.title = 'canvas ' + result;
};
source.src = 'OTHER/canvas.png';
onclick = () => { swap.src = '/after.png'; };
</script>'''.replace('OTHER', f'http://localhost:{PORT}')

MASKED = f'''<!doctype html><title>Masked</title>
<style>img{{width:64px;height:64px;mask-image:linear-gradient(black,transparent)}}</style>
<img src="http://localhost:{PORT}/masked.png">'''

TAINTED = f'''<!doctype html><title>Tainted</title><body><canvas width=64 height=64></canvas>
<script>const image = new Image();
image.onload = () => {{
  document.querySelector('canvas').getContext('2d').drawImage(image, 0, 0);
  document.body.style.background = 'lime';
  document.title = 'Tainted canvas painted';
}};
image.src = 'http://localhost:{PORT}/canvas.png';</script>'''


class Handler(BaseHTTPRequestHandler):
    def reply(self, body, mime='text/html', **headers):
        self.send_response(200)
        self.send_header('Cache-Control', 'no-store')
        self.send_header('Content-Type', mime)
        self.send_header('Content-Length', str(len(body)))
        for name, value in headers.items():
            self.send_header(name.replace('_', '-'), value)
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        name = self.path[1:].removesuffix('.png')
        if self.path == '/direct':
            self.reply(DIRECT.encode())
        elif self.path == '/page':
            self.reply(PAGE.encode())
        elif self.path == '/masked':
            self.reply(MASKED.encode())
        elif self.path == '/tainted':
            self.reply(TAINTED.encode())
        elif self.path == '/old':
            self.reply(b'<!doctype html><title>Old</title><body bgcolor=red>Old page')
        elif self.path == '/new':
            GATE.clear()
            self.reply(b'<!doctype html><title>New</title>'
                       b'<link rel=stylesheet href=/gate.css>New page')
        elif self.path == '/gate.css':
            self.log_message('holding %s', self.path)
            GATE.wait()
            self.reply(b'body{background:lime}', 'text/css')
        elif self.path == '/truncated.png':
            self.reply(png(b'', truncated=True), 'image/png')
        elif name in COLORS:
            headers = {'Access_Control_Allow_Origin': '*'} if name == 'granted' else {}
            self.reply(png(COLORS[name]), 'image/png', **headers)
        else:
            self.send_error(404)

    def do_POST(self):
        GATE.set()
        self.reply(b'released')


if __name__ == '__main__':
    ThreadingHTTPServer(('127.0.0.1', PORT), Handler).serve_forever()

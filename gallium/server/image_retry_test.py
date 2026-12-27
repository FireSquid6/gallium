# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Disposable local server only: image_retry_test.py BRIDGE BUILD_ID off|on.

Use --gallium-image-retry=loopback-test only for the 'on' server. The bridge
must point to that server's isolated runtime. No changes to browser policies.
"""

import http.server
import sys
import threading
from contextlib import ExitStack

from opaque_test import Page
from server import COLORS, png


class Fixture(http.server.BaseHTTPRequestHandler):
    def reply(self, data, mime='text/html', **headers):
        self.send_response(200)
        self.send_header('Content-Type', mime)
        self.send_header('Content-Length', str(len(data)))
        for key, value in headers.items():
            self.send_header(key.replace('_', '-'), value)
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        if self.server.page:
            self.page()
            return
        if self.headers.get('Sec-Fetch-Mode') != 'cors':
            self.server.originals.append((self.path, self.headers))
            self.reply(png(COLORS['plain']), 'image/png', Cache_Control='public, max-age=600')
            return
        self.server.requests.append((self.path, self.headers))
        if self.path == '/redirect':
            self.send_response(302)
            self.send_header('Access-Control-Allow-Origin', '*')
            self.send_header('Location', '/never-follow')
            self.end_headers()
            return
        if self.path.startswith('/deny'):
            if self.path[5:].isdigit():
                with self.server.lock:
                    self.server.limited.append(self.path)
                    if len(self.server.limited) == 12:
                        self.server.at_limit.set()
            self.reply(png(COLORS['denied']), 'image/png')
            return
        if self.path == '/wrong':
            self.reply(png(COLORS['denied']), 'image/png',
                       Access_Control_Allow_Origin='https://invalid.example')
            return
        data = png(COLORS['granted'])
        self.send_response(200)
        self.send_header('Content-Type', 'image/png')
        self.send_header('Access-Control-Allow-Origin', self.server.origin)
        if self.path != '/overflow':
            self.send_header('Content-Length', str(len(data)))
        self.end_headers()
        if self.path == '/overflow':
            try:
                self.wfile.write(data + bytes(512 * 1024))
                self.connection.recv(1)
            except ConnectionError:
                pass
            self.server.overflow_cancelled.set()
            return
        self.wfile.write(data[:16])
        if self.path in ('/replace', '/navigate'):
            self.server.started[self.path].set()
            try:
                assert not self.connection.recv(1)
            except ConnectionError:
                pass
            self.server.cancelled[self.path].set()
            return
        if self.path in ('/allow', '/parallel'):
            self.server.started[self.path].set()
            self.server.release.wait()
        self.wfile.write(data[16:])

    def page(self):
        if self.path == '/done':
            self.reply(b'<!doctype html><title>Done</title>Done')
            return
        if self.path == '/main':
            names = ['allow', 'parallel', 'deny', 'wrong', 'redirect', 'overflow',
                     'allow', 'private?token=secret', 'extra?a=1&a=1', 'encoded?%61=1']
        elif self.path == '/limit':
            names = ['deny' + str(i) for i in range(18)]
        elif self.path in ('/replace', '/navigate'):
            names = [self.path[1:]]
        else:
            self.send_error(404)
            return
        images = ''.join(f'<img src="{self.server.cdn}/{name}">' for name in names)
        page = '''<!doctype html><title>Loading</title>
<style>body,p{margin:0;overflow:hidden}
img{display:block;float:left;width:32px;height:64px;object-fit:cover}
img:first-of-type{opacity:.5}body.held img:nth-of-type(n+3){visibility:hidden}</style>
<body class="MODE">
IMAGES<p>Useful text</p><script>
const img = document.images[0];
function check(stage) {
  const ctx = document.createElement('canvas').getContext('2d');
  ctx.drawImage(img, 0, 0);
  let result = 'readable';
  try { ctx.getImageData(0, 0, 1, 1); } catch(e) { result = e.name; }
  const timing = performance.getEntriesByName(img.currentSrc).length;
  document.title = `${stage} ${result} ${timing} ${img.crossOrigin}`;
}
onload = () => check('loaded');
onclick = () => {
  if (location.pathname === '/replace') {
    img.src = 'CDN/deny-replacement';
    img.onload = () => check('replaced');
  } else {
    document.querySelector('p').textContent += ' updated';
    const wasHeld = document.body.classList.contains('held');
    document.body.classList.remove('held');
    check(wasHeld ? 'clicked' : 'again');
  }
};</script>'''.replace('IMAGES', images).replace('CDN', self.server.cdn)
        page = page.replace('MODE', 'held' if self.path == '/main' else '')
        self.reply(page.encode(), Set_Cookie='proof=yes; Path=/; SameSite=Lax',
                   Content_Security_Policy="connect-src 'none'; img-src " + self.server.cdn)


def serve(stack, page):
    server = stack.enter_context(http.server.ThreadingHTTPServer(('127.0.0.1', 0), Fixture))
    server.page = page
    server.url = 'http://127.0.0.1:' + str(server.server_port)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    stack.callback(server.shutdown)
    return server


def click(page):
    for action in ('down', 'up'):
        page.peer.command('mouse', page.view, claim=page.claim, x=10, y=10,
                          type=action, button=1, clicks=1, mods=0, presented=page.commit)


def check(bridge, build, mode):
    assert mode in ('on', 'off')
    with ExitStack() as stack:
        site, cdn = serve(stack, True), serve(stack, False)
        site.cdn, cdn.origin = cdn.url, site.url
        cdn.requests, cdn.originals = [], []
        paths = ('/allow', '/parallel', '/replace', '/navigate')
        cdn.started = {path: threading.Event() for path in paths}
        cdn.cancelled = {path: threading.Event() for path in paths}
        cdn.lock = threading.Lock()
        cdn.limited = []
        cdn.at_limit = threading.Event()
        cdn.release = threading.Event()
        cdn.overflow_cancelled = threading.Event()
        stack.callback(cdn.release.set)
        page = Page(stack, [bridge], build)

        def navigate(path):
            page.peer.command('navigate', page.view, claim=page.claim, url=site.url + path)

        navigate('/main')
        page.wait(lambda: page.state['title'].startswith('loaded ') and
                  not page.state['loading'] and len(page.ops('protected-image')) == 2)
        assert page.state['title'].startswith('loaded SecurityError ') and not page.chunks
        assert page.ops('path'), 'text was not drawn'
        print('PASS useful text and load; original:', page.state['title'])
        if mode == 'on':
            for path in ('/allow', '/parallel'):
                cdn.started[path].wait()
        before = page.state['title'].split(' ', 1)[1]
        click(page)
        page.wait(lambda: page.state['title'] == 'clicked ' + before and
                  len(page.ops('protected-image')) == 10)
        assert not page.ops('image')
        if mode == 'on':
            assert len(cdn.requests) == 2, cdn.requests
            page.allowed = {'granted'}
            cdn.release.set()
            cdn.overflow_cancelled.wait()
            page.wait(lambda: page.chunks == {'granted'} and len(page.ops('image')) == 2)
            assert len(page.ops('protected-image')) == 8
            assert any(op[1] == .5 for op in page.ops('layer')), page.ops('layer')
            assert sorted(op[1:5] for op in page.ops('image')) == [[0, 0, 32, 64], [32, 0, 32, 64]]
            assert all(op[6:10] == [8, 0, 24, 32] for op in page.ops('image'))
            print('PASS released retry, distinct authorized RGBA only, crop and stream cap')
        click(page)
        page.wait(lambda: page.state['title'].startswith('again '))
        assert page.state['title'] == 'again ' + before and before.endswith(' null')
        assert not page.errors or set(page.errors) == {'waiting'}, page.errors
        assert all(headers.get('Cookie') == 'proof=yes' for _, headers in cdn.originals)
        if mode == 'off':
            assert not cdn.requests and not page.chunks
        else:
            expected = ['/allow', '/parallel', '/deny', '/wrong', '/redirect', '/overflow']
            assert sorted(path for path, _ in cdn.requests) == sorted(expected), cdn.requests
            for _, headers in cdn.requests:
                assert headers['Origin'] == site.url and headers['Sec-Fetch-Dest'] == 'image'
                assert not any(key in headers for key in ('Cookie', 'Authorization', 'Referer'))
            print('PASS omit, no referrer, deny, redirect, duplicate, query and resource timing')
            for path in ('/replace', '/navigate'):
                navigate(path)
                cdn.started[path].wait()
                page.wait(lambda: len(page.ops('protected-image')) == 1 and not page.state['loading'])
                page.allowed.clear()
                if path == '/replace':
                    click(page)
                    page.wait(lambda: page.state['title'].startswith('replaced SecurityError'))
                else:
                    navigate('/done')
                    page.wait(lambda: page.state['title'] == 'Done')
                cdn.cancelled[path].wait()
                assert not page.ops('image')
            print('PASS replacement and navigation closed held transfers')
            navigate('/limit')
            cdn.at_limit.wait()
            page.wait(lambda: len(page.ops('protected-image')) == 18)
            navigate('/done')
            page.wait(lambda: page.state['title'] == 'Done')
            assert len(set(cdn.limited)) == len(cdn.limited) == 12
            print('PASS 12 unique retries for 18 eligible URLs')
        page.peer.command('destroySession', page.view)
        page.peer.destroyed()


if __name__ == '__main__':
    check(*sys.argv[1:])

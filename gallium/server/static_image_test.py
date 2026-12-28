# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Private server probe: static_image_test.py BRIDGE BUILD_ID (requires Pillow)."""

import base64
import hashlib
import http.server
import io
import json
import sys
import threading
from contextlib import ExitStack

from PIL import Image

import opaque_test
from image_retry_test import Fixture, click


SIZE = opaque_test.SIZE
PAGE = '''<!doctype html><style>
body{margin:0}img,picture,div{display:block}
div{width:SIZEpx;height:SIZEpx;background:url(CDN/sprite.jpg) -SIZEpx 0 no-repeat}
</style><img src="CDN/direct.jpg"><img src="CDN/fallback.jpg" srcset="CDN/selected.jpg 1x">
<picture><source media="(min-width:1px)" srcset="CDN/picture.jpg 2x"><img src="CDN/fallback.jpg"></picture>
<div></div><img hidden style="display:none" src="CDN/hidden.jpg">
<script>onload=()=>{document.title=Array.from(document.images,img=>{
 const ctx=document.createElement('canvas').getContext('2d');
 ctx.drawImage(img,0,0);try{ctx.getImageData(0,0,1,1);return 'readable'}catch(e){return e.name}
}).join(',')};onclick=()=>{document.images[0].src='CDN/replace.jpg';document.title='clicked'}</script>'''


def jpeg(name, color):
    sprite = name == 'sprite'
    edge = SIZE * (2 if name == 'picture' else 1)
    image = Image.new('RGB', (edge * (2 if sprite else 1), edge), color)
    if name == 'picture':
        image.paste((0, 0, 64), (0, 0, SIZE, SIZE))
    if sprite:
        image.paste((255, 0, 255), (0, 0, SIZE, SIZE))
    output = io.BytesIO()
    image.save(output, 'JPEG', quality=100, subsampling=0)
    decoded = Image.open(io.BytesIO(output.getvalue())).convert('RGBA')
    if sprite:
        decoded = decoded.crop((SIZE, 0, 2 * SIZE, SIZE))
    if edge != SIZE:
        decoded = decoded.resize((SIZE, SIZE), Image.Resampling.BOX)
    rgba = base64.b64encode(decoded.tobytes()).decode()
    body = json.dumps(['static', SIZE, SIZE, rgba], separators=(',', ':'))
    return output.getvalue(), hashlib.sha256(body.encode()).hexdigest()


IMAGES = {name: jpeg(name, color) for name, color in [
    ('direct', 'red'), ('selected', 'green'), ('picture', 'blue'),
    ('sprite', 'yellow'), ('hidden', 'orange'), ('replace', 'cyan'), ('control', 'purple')]}


def webp(animated=False):
    edge = SIZE * 3 // 2
    image = Image.new('RGB', (edge, edge), 'lime')
    image.paste('navy', (0, 0, edge // 2, edge))
    output = io.BytesIO()
    frames = [Image.new('RGB', image.size, 'red')] if animated else []
    image.save(output, 'WEBP', lossless=True, save_all=True, append_images=frames, duration=100)
    expected = image.resize((SIZE, SIZE), Image.Resampling.NEAREST).convert('RGBA')
    rgba = base64.b64encode(expected.tobytes()).decode()
    body = json.dumps(['static', SIZE, SIZE, rgba], separators=(',', ':'))
    return output.getvalue(), hashlib.sha256(body.encode()).hexdigest()


IMAGES['thumb'] = webp()


class Handler(Fixture):
    def do_GET(self):
        if self.path == '/fixture':
            self.reply(PAGE.replace('SIZE', str(SIZE)).replace('CDN', self.server.cdn).encode())
        elif self.path == '/thumbnail':
            self.reply(b'''<!doctype html><style>body{margin:0;padding-top:0.125px}
            div{overflow:hidden;width:32px;height:34px}img{display:block;width:32px;height:32px}</style>
            <div><img src="CDN/thumb.webp"></div><div><img src="CDN/wrong.webp"></div>
            <div style="width:31px"><img src="CDN/clipped.webp"></div>
            <div><img style="width:30px" src="CDN/distorted.webp"></div>
            <script>onload=()=>{const ctx=document.createElement('canvas').getContext('2d');
            ctx.drawImage(document.images[0],0,0);try{ctx.getImageData(0,0,1,1)}
            catch(e){document.title=e.name}}</script>'''.replace(b'CDN', self.server.cdn.encode()))
        elif self.path == '/animation':
            self.reply(b'''<!doctype html><title>animated</title><div style="width:32px;overflow:hidden">
            <img width=32 height=32 src="CDN/animated.webp"></div>'''.replace(b'CDN', self.server.cdn.encode()))
        elif self.path.endswith('.webp'):
            name = self.path[1:-5]
            self.server.loads.append((name, self.headers.get('Sec-Fetch-Mode')))
            data = webp(animated=True)[0] if name == 'animated' else IMAGES['thumb'][0]
            self.reply(data, 'image/jpeg' if name == 'wrong' else 'image/webp', Cache_Control='public')
        elif self.path == '/denied':
            self.reply(b'''<!doctype html><style>body{margin:0}img{display:block}
            div{background:black;width:1px;height:1px;margin-top:-1px;position:relative}</style>
            <img src="CDN/control.jpg"><img src="CDN/direct.jpg"><img src="CDN/private.jpg">
            <img src="CDN/redirect.jpg"><img src="CDN/covered.jpg"><div></div>
            <script>onload=()=>document.title='denied'</script>'''.replace(b'CDN', self.server.cdn.encode()))
        elif self.path == '/redirect.jpg':
            self.send_response(302)
            self.send_header('Location', '/final.jpg')
            self.end_headers()
        elif self.path.endswith('.jpg'):
            name = self.path[1:-4]
            self.server.loads.append((name, self.headers.get('Sec-Fetch-Mode')))
            cache = 'no-store' if name == 'private' else 'public, max-age=600'
            data = IMAGES.get(name, IMAGES['hidden'])[0]
            self.reply(data, 'image/jpeg', Cache_Control=cache)
        else:
            self.send_error(404)


def serve(stack):
    server = stack.enter_context(http.server.ThreadingHTTPServer(('127.0.0.1', 0), Handler))
    server.origin = 'http://127.0.0.1:' + str(server.server_port)
    server.loads = []
    threading.Thread(target=server.serve_forever, daemon=True).start()
    stack.callback(server.shutdown)
    return server


class DisplayPage(opaque_test.Page):
    def __init__(self, stack, host, build):
        super().__init__(stack, host, build)
        self.offers = {}

    def step(self):
        event = super().step()
        if 'commit' not in event:
            return event
        assert not {'draws', 'stamp', 'request', 'version', 'document'} & event.keys()
        for key, asset in event.get('assets', {}).items():
            assert asset[:3] == ['pending', SIZE, SIZE] and len(asset) == 4
            self.offers.setdefault(self.generation, {})[key] = asset[3]
        for op in self.ops('image'):
            assert op[3:5] == [SIZE, SIZE] and op[6:] == [0, 0, SIZE, SIZE, 1, 0, True, False]
        return event


def check(bridge, build):
    with ExitStack() as stack:
        site, cdn = serve(stack), serve(stack)
        site.cdn = cdn.origin
        page = DisplayPage(stack, [bridge], build)
        page.allowed = {'direct', 'selected', 'picture', 'sprite'}
        for name, (_, key) in IMAGES.items():
            opaque_test.IDS[key] = name
            stack.callback(opaque_test.IDS.pop, key)
        page.peer.command('navigate', page.view, claim=page.claim, url=site.origin+'/fixture')
        page.wait(lambda: not page.state['loading'] and ',' in page.state['title'])
        print('loaded', page.state['title'], cdn.loads)
        assert page.state['title'] == ','.join(['SecurityError'] * 4)
        page.wait(lambda: page.chunks == page.allowed)
        old_tokens = set(page.offers[page.generation].values())
        assert len(old_tokens) == 4
        assert sorted(cdn.loads) == sorted((key, 'no-cors') for key in page.allowed | {'hidden'})
        assert not page.errors or set(page.errors) == {'waiting'}
        assert sorted((op[2], opaque_test.IDS[op[5]]) for op in page.ops('image')) == [
            (index * SIZE, name) for index, name in enumerate(('direct', 'selected', 'picture', 'sprite'))]
        print('PASS selected images and exact crop', page.ops('image'))
        previous = page.generation
        page.chunks.clear()
        page.peer.command('reset', page.view)
        page.wait(lambda: page.generation != previous)
        assert page.tokens and old_tokens.isdisjoint(page.tokens)
        page.peer.command('need', page.view, generation=previous, ids=list(old_tokens))
        page.wait(lambda: page.chunks == page.allowed)
        print('PASS fresh reset tokens and exact reissue')
        previous = page.generation
        retired = page.offers[previous][IMAGES['direct'][1]]
        page.allowed.add('replace')
        click(page)
        page.wait(lambda: page.state['title'] == 'clicked' and 'replace' in page.chunks)
        assert any(op[2] == 0 and opaque_test.IDS[op[5]] == 'replace' for op in page.ops('image'))
        page.peer.command('need', page.view, generation=previous, ids=[retired])
        assert cdn.loads.count(('replace', 'no-cors')) == 1
        print('PASS replacement and input')
        page.allowed = {'control'}
        page.chunks.clear()
        page.peer.command('navigate', page.view, claim=page.claim, url=site.origin+'/denied')
        page.wait(lambda: page.state['title'] == 'denied' and not page.state['loading'] and
                  len(page.ops('protected-image')) == 4 and page.chunks == {'control'})
        assert len(page.ops('image')) == 1 and page.ops('image')[0][2] == 0
        assert cdn.loads.count(('direct', 'no-cors')) == 1
        page.peer.command('need', page.view, generation=previous, ids=[retired])
        click(page)
        page.chunks.clear()
        page.peer.command('reset', page.view)
        page.wait(lambda: page.chunks == {'control'})
        print('PASS cross-document cache, no-store, redirect and one-pixel occlusion denied')
        page.allowed.add('thumb')
        page.chunks.clear()
        page.peer.command('navigate', page.view, claim=page.claim, url=site.origin+'/thumbnail')
        page.wait(lambda: page.state['title'] == 'SecurityError' and not page.state['loading'] and
                  'thumb' in page.chunks and len(page.ops('protected-image')) == 3)
        assert [op[2] for op in page.ops('image')] == [0]
        assert cdn.loads.count(('thumb', 'no-cors')) == 1
        page.errors.clear()
        page.peer.command('navigate', page.view, claim=page.claim, url=site.origin+'/animation')
        page.wait(lambda: page.state['title'] == 'animated' and not page.state['loading'] and
                  'unsupported' in page.errors)
        print('PASS WebP thumbnail, wrong MIME, fractional clip, distortion and animation denial')
        page.peer.command('destroySession', page.view)
        page.peer.destroyed()


if __name__ == '__main__':
    check(*sys.argv[1:])

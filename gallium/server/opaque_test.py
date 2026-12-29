# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Live opaque-image fixture probe: python3 opaque_test.py HOST BUILD_ID [KILL].

KILL is a local command that kills only the disposable server's page renderers.
"""

import base64
import hashlib
import json
import subprocess
import sys
import uuid
from contextlib import ExitStack
from pathlib import Path

from lifecycle_test import Peer

sys.path.insert(0, str(Path(__file__).parents[1] / 'fixtures/opaque-image'))
from server import COLORS, PORT, SIZE  # noqa: E402

ORIGIN = f'http://127.0.0.1:{PORT}/'
# Chromium's broken-image icon at the actual 16x16 destination.
IDS = {'095a5c5990601919267f570d6c86d6d9271c0b55007f646e7e0d6ba17f04a4a6': 'broken'}
for color_name, rgb in COLORS.items():
    for width in (32, 64) if color_name == 'granted' else (64,):
        pixels = base64.b64encode((rgb + b'\xff') * width * 64).decode()
        body = json.dumps(['static', width, 64, pixels], separators=(',', ':'))
        IDS[hashlib.sha256(body.encode()).hexdigest()] = color_name


class Page:
    def __init__(self, stack, host, build):
        self.peer = Peer(stack, host, build)
        name = 'opaque-' + uuid.uuid4().hex
        self.peer.exchange('create\t' + name, 'created')
        self.peer.select(name)
        state = self.peer.until(kind='state', control=True)
        self.view, self.claim = state['view'], state['claim']
        self.state = state
        self.layers = {}
        self.order = []
        self.allowed = set()
        self.chunks = set()
        self.tokens = {}
        self.dimensions = {}
        self.commit = 0
        self.errors = []

    def step(self):
        event = self.peer.until()
        if event.get('kind') == 'state':
            self.state = event
        elif event.get('kind') == 'images':
            assert event['generation'] == self.generation and event['commit'] == self.commit
            for token, chunk in event['chunks'].items():
                key = self.tokens.pop(token)
                assert IDS.get(key) in self.allowed, key
                name = IDS[key]
                width, height = self.dimensions[key]
                body = json.dumps(['static', width, height, chunk], separators=(',', ':'))
                assert hashlib.sha256(body.encode()).hexdigest() == key
                self.chunks.add(name)
            self.peer.command('imageAck', self.view, receipt=event['receipt'])
        elif 'error' in event:
            self.errors.append(event['error'])
            self.commit = 0
        elif 'commit' in event:
            if not event['base']:
                self.layers = {}
                self.tokens.clear()
                self.generation = event['commit']
            else:
                assert event['base'] == self.commit
            self.commit = event['commit']
            ids = []
            for key, asset in event['assets'].items():
                if asset[0] in ('pending', 'image', 'static', 'video-zlib'):
                    assert IDS.get(key) in self.allowed, key
                if asset[0] == 'pending':
                    assert len(asset) == 4 and asset[3] not in self.tokens
                    self.tokens[asset[3]] = key
                    self.dimensions[key] = asset[1:3]
                    ids.append(asset[3])
            self.order = event.get('order', self.order)
            for layer in event['layers']:
                if 'ops' in layer:
                    count = layer.get('suffix', 0)
                    tail = self.layers.get(layer['id'], [])[-count:] if count else []
                    self.layers[layer['id']] = layer['ops'] + tail
            if ids:
                assert {self.tokens[token] for token in ids} <= {op[5] for op in self.ops('image')}
                self.peer.command('need', self.view, generation=self.generation, ids=ids)
        return event

    def wait(self, ready):
        while not ready():
            self.step()

    def ops(self, name):
        return [op for layer in self.order for op in self.layers.get(layer, [])
                if op[0] == name]

    def shown(self):
        return sorted(IDS[op[5]] for op in self.ops('image') if IDS.get(op[5]) in COLORS)

    def navigate(self, path):
        self.errors = []
        self.peer.command('navigate', self.view, claim=self.claim, url=ORIGIN + path)


def check(host, build, kill=None):
    with ExitStack() as stack:
        page = Page(stack, host, build)
        peer = page.peer

        page.navigate('direct')
        page.wait(lambda: page.state['title'] == 'Direct' and
                  not page.state['loading'] and len(page.ops('protected-image')) == 2)
        assert page.ops('protected-image') == [
            ['protected-image', 0, 0, 64, 64], ['protected-image', 0, 64, 32, 64]]
        assert not page.ops('image') and not page.chunks
        assert 'unsupported' not in page.errors, page.errors
        print('PASS full and cropped opaque draws: placeholders, no image bytes')

        page.allowed = {'before', 'granted', 'broken'}
        page.navigate('page')
        page.wait(lambda: page.state['title'].startswith('canvas ') and
                  page.shown() == ['before', 'granted'] and
                  page.chunks >= {'before', 'granted'} and
                  sorted(op[2] for op in page.ops('protected-image')) == [0, 64, 128, 192])
        assert page.state['title'] == 'canvas SecurityError', page.state['title']
        assert 'unsupported' not in page.errors, page.errors
        print('PASS same-origin and CORS images, canvas still tainted')

        page.allowed.add('after')
        for action in ('down', 'up'):
            peer.command('mouse', page.view, claim=page.claim, x=10, y=10,
                         type=action, button=1, clicks=1, mods=0,
                         presented=page.commit)
        page.wait(lambda: page.shown() == ['after', 'granted'] and 'after' in page.chunks)
        print('PASS click replacement; background, canvas and denied withheld')

        page.allowed.clear()
        page.navigate('masked')
        page.wait(lambda: page.state['title'] == 'Masked' and
                  ('unsupported' in page.errors or
                   (not page.state['loading'] and len(page.ops('protected-image')) == 1)))
        assert not page.shown(), page.shown()
        page.navigate('tainted')
        page.wait(lambda: page.state['title'] == 'Tainted canvas painted' and
                  ('unsupported' in page.errors or
                   any(op[5] == 'FF00FF00' for op in page.ops('rect'))))
        assert not page.shown(), page.shown()
        print('PASS masked image and painted canvas pixels withheld:',
              page.errors, [op[0] for op in page.ops('protected-image')])

        page.navigate('old')
        page.wait(lambda: page.state['title'] == 'Old' and page.commit and
                  not page.state['loading'])
        page.navigate('new')
        page.wait(lambda: page.errors)
        assert page.commit == 0
        peer.command('reset', page.view)
        page.wait(lambda: len(page.errors) >= 2)
        subprocess.run([
            'ssh', '-T', '-oBatchMode=yes', '-oStrictHostKeyChecking=yes',
            '-oClearAllForwardings=yes', '-oForwardAgent=no', '-oControlPath=none',
            '--', host, f'curl -fsS -X POST {ORIGIN}new'
        ], check=True, stdout=subprocess.DEVNULL)
        while True:
            event = page.step()
            if 'base' in event:
                break
        assert event['base'] == 0
        assert set(page.errors) == {'waiting'}, page.errors
        page.wait(lambda: not page.state['loading'])
        assert set(page.errors) == {'waiting'}, page.errors
        print('PASS held navigation waits, then gives a full base')

        width = 700 if event['width'] != 700 else 720
        page.errors = []
        peer.command('resize', page.view, claim=page.claim, width=width, height=500)
        while True:
            event = page.step()
            if event.get('width') == width and 'base' in event:
                break
        assert event['base'] == 0 and 'unsupported' not in page.errors, page.errors
        print('PASS resize gap is not unsupported')

        if kill:
            page.errors = []
            subprocess.run([kill], check=True)
            page.wait(lambda: 'unsupported' in page.errors)
            page.navigate('old')
            page.wait(lambda: page.state['title'] == 'Old' and page.commit)
            print('PASS renderer loss is unsupported and recovers')

        peer.command('destroySession', page.view)
        peer.destroyed()


if __name__ == '__main__':
    check(*sys.argv[1:])

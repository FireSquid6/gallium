# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Check the four native captures and their complete protocol-15 trace."""

import base64
import hashlib
import json
from pathlib import Path
import subprocess


def reference(x, y, opaque):
    if 40 <= x < 88 and 32 <= y < 48:
        return 'ffb435' if x < 64 else '6535cc'
    if 24 <= x < 72 and 20 <= y < 60:
        if opaque:
            return 'cccccc'
        return 'e03040' if y < 40 else '16b66a'
    if 4 <= x < 92 and 4 <= y < 76:
        return '166ab6'
    return 'ffffff'


def check_pixels(name):
    actual = subprocess.check_output(['magick', name + '.png', '-crop',
                                      '96x80+56+154', '-depth', '8', 'rgb:-'])
    expected = 'fdfbff' * (96 * 80)
    if name in ('clean', 'opaque'):
        expected = ''.join(reference(x, y, name == 'opaque')
                           for y in range(80) for x in range(96))
    assert actual == bytes.fromhex(expected), name


def check_asset(events):
    [frame] = [msg for msg in events if msg.get('assets')]
    [(digest, asset)] = frame['assets'].items()
    assert asset[:3] == ['pending', 64, 64]
    token = asset[3]
    [need] = [msg for msg in events if msg.get('op') == 'need']
    [delivery] = [msg for msg in events if 'chunks' in msg]
    [ack] = [msg for msg in events if msg.get('op') == 'imageAck']
    assert need['ids'] == list(delivery['chunks']) == [token]
    assert need['generation'] == delivery['generation']
    assert delivery['commit'] == frame['commit'] and ack['receipt'] == delivery['receipt']
    data = base64.b64decode(delivery['chunks'][token], validate=True)
    assert len(data) == 16384 <= 64 * 1024
    expected = bytearray(len(data))
    for y in range(20, 60):
        for x in range(24, 72):
            if x >= 40 and 32 <= y < 48:
                continue
            offset = ((y - 8) * 64 + x - 16) * 4
            expected[offset:offset + 4] = bytes.fromhex(reference(x, y, False) + 'ff')
    assert data == expected and data[3::4].count(255) == 1408
    body = ['static', 64, 64, delivery['chunks'][token]]
    canonical = json.dumps(body, separators=(',', ':')).encode()
    assert hashlib.sha256(canonical).hexdigest() == digest
    return digest


def check_draw(events, image):
    layers = {}
    for msg in events:
        if msg.get('base') == 0:
            layers.clear()
        for layer in msg.get('layers', []):
            key = layer['id']
            suffix = layer.get('suffix', 0)
            layers[key] = layer['ops'] + (layers[key][-suffix:] if suffix else [])
    [ops] = [ops for ops in layers.values() if image in ops]
    vector = ops.index(['rect', 4, 4, 88, 72, 'FF166AB6', True])
    clip = ops.index(['clip', 24, 20, 48, 40, True])
    [gradient] = [op for op in ops if op[:5] == ['linear', 40, 32, 48, 16]]
    assert vector < clip < ops.index(image) < ops.index(gradient)
    clicks = [msg for msg in events if msg.get('button') == 1]
    assert [msg['type'] for msg in clicks] == ['down', 'up']
    commit = max(msg['commit'] for msg in events if 'layers' in msg)
    assert all(msg['presented'] == commit for msg in clicks)


def check_trace():
    [trace] = Path.cwd().glob('wire.*')
    pages = {'blank': []}
    page = 'blank'
    for line in trace.read_text().splitlines():
        _, side, body = line.split(' ', 2)
        if not body.startswith('{'):
            continue
        assert side in ('server', 'client') and len(body.encode()) <= 2097152
        msg = json.loads(body)
        if msg.get('op') == 'navigate':
            page = msg['url'].partition('?')[2] or 'clean'
            assert page not in pages
            pages[page] = []
        if page != 'clean':
            assert not msg.get('assets') and 'chunks' not in msg
            assert msg.get('op') not in ('need', 'imageAck')
            assert all(op[0] != 'image' for layer in msg.get('layers', []) for op in layer['ops'])
        pages[page].append(msg)
    assert list(pages) == ['blank', 'opaque', 'clean', 'filter', 'mask']
    for name in ('opaque', 'clean', 'filter', 'mask'):
        check_pixels(name)
        ready = [i for i, msg in enumerate(pages[name]) if msg.get('title') == 'SVG ready ' + name]
        assert ready, name
        if name in ('filter', 'mask'):
            frames = [msg for msg in pages[name][ready[0]:] if 'commit' in msg]
            assert frames[-1]['error'] == 'unsupported', name
    check_draw(pages['opaque'], ['protected-image', 16, 8, 64, 64])
    digest = check_asset(pages['clean'])
    check_draw(pages['clean'], ['image', 16, 8, 64, 64, digest, 0, 0, 64, 64, 1, 0, True, False])


if __name__ == '__main__':
    check_trace()
    print('PASS native SVG pixels, painter order, static transfer and negative cases')

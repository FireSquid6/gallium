# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Live credit probe after releasing /first: python3 image_test.py HOST BUILD_ID."""

import base64
import hashlib
import json
import sys
import uuid
from contextlib import ExitStack

from lifecycle_test import Peer


def check(host, build):
    name = 'image-' + uuid.uuid4().hex
    with ExitStack() as stack:
        peer = Peer(stack, host, build)
        peer.exchange('create\t' + name, 'created')
        peer.select(name)
        state = peer.until(kind='state', control=True)
        view = state['view']
        claim = state['claim']
        peer.command('navigate', view, claim=claim,
                     url='http://127.0.0.1:38794/first')
        while True:
            event = peer.until(view=view)
            assert event.get('kind') != 'images'
            assets = event.get('assets', {})
            pending = [key for key in assets if assets[key] == ['pending', 512, 512]]
            if pending:
                break
        image, = pending
        first = peer.until(kind='images', view=view)
        assert len(first['chunks'][image]) == 65536

        # Withhold credit. Input and its resulting paint must pass the image.
        for action in ('down', 'up'):
            peer.command('mouse', view, claim=claim, x=50, y=32, type=action,
                         button=1, clicks=1, mods=0)
        while True:
            event = peer.until(view=view)
            assert event.get('kind') != 'images' and 'error' not in event
            if any('FFFFFF00' in op for layer in event.get('layers', [])
                   for op in layer.get('ops', [])):
                break
        print('PASS click painted with image credit withheld')

        peer.command('reset', view)
        reset = peer.until(view=view, base=0)
        assert reset['commit'] > first['commit']
        assert reset['assets'][image] == ['pending', 512, 512]
        parts = []
        encoded_size = (512 * 512 * 4 + 2) // 3 * 4
        while encoded_size:
            peer.command('imageAck', view)
            packet = peer.until(kind='images', view=view)
            assert packet['commit'] == reset['commit']
            part = packet['chunks'][image]
            assert len(part) == min(65536, encoded_size)
            parts.append(part)
            encoded_size -= len(part)
        encoded = ''.join(parts)
        asset = json.dumps(['static', 512, 512, encoded], separators=(',', ':'))
        assert hashlib.sha256(asset.encode()).hexdigest() == image
        row = b'\xff\0\0\xff' * 256 + b'\0\xff\0\xff' * 256
        assert base64.b64decode(encoded, validate=True) == row * 512
        peer.command('destroySession', view)
        peer.destroyed()
        print('PASS reset restarted transfer, exact RGBA, destroy bypassed credit')


if __name__ == '__main__':
    check(*sys.argv[1:])

# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""After releasing /first or /heavy: image_test.py HOST BUILD_ID [heavy]."""

import base64
import hashlib
import json
import sys
import uuid
from contextlib import ExitStack

from lifecycle_test import Peer


def check(host, build, page='first'):
    rows = [b'\xff\0\0\xff' * 256 + b'\0\xff\0\xff' * 256]
    if page == 'heavy':
        rows.append(b'\xff\0\xff\xff' * 256 + b'\0\xff\xff\xff' * 256)
    expected = {}
    for row in rows:
        encoded = base64.b64encode(row * 512).decode()
        asset = json.dumps(['static', 512, 512, encoded], separators=(',', ':'))
        expected[hashlib.sha256(asset.encode()).hexdigest()] = encoded
    name = 'image-' + uuid.uuid4().hex
    with ExitStack() as stack:
        peer = Peer(stack, host, build)
        peer.exchange('create\t' + name, 'created')
        peer.select(name)
        state = peer.until(kind='state', control=True)
        view = state['view']
        claim = state['claim']
        peer.command('navigate', view, claim=claim,
                     url='http://127.0.0.1:38794/' + page)
        pending = {}
        while set(pending.values()) != expected.keys():
            event = peer.until(view=view)
            assert event.get('kind') != 'images'
            if event.get('base') == 0:
                generation = event['commit']
                pending.clear()
            for key, asset in event.get('assets', {}).items():
                if asset[0] == 'pending':
                    assert key in expected and asset[:3] == ['pending', 512, 512]
                    assert len(asset) == 4 and asset[3] not in pending
                    pending[asset[3]] = key
        peer.command('need', view, generation=generation, ids=list(pending))
        first = peer.until(kind='images', view=view)
        assert first['generation'] == generation and first['chunks'].keys() <= pending.keys()
        assert sum(map(len, first['chunks'].values())) == 65536

        # Withhold credit. Input and its resulting paint must pass the image.
        for action in ('down', 'up'):
            peer.command('mouse', view, claim=claim, x=50, y=32, type=action,
                         button=1, clicks=1, mods=0, presented=first['commit'])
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
        tokens = {}
        for image in expected:
            asset = reset['assets'][image]
            assert asset[:3] == ['pending', 512, 512] and asset[3] not in pending
            tokens[asset[3]] = image
        peer.command('need', view, generation=generation, ids=list(pending))
        peer.command('need', view, generation=reset['commit'], ids=list(tokens))
        packet = first
        remaining = sum(map(len, expected.values()))
        offsets = dict.fromkeys(expected, 0)
        while remaining:
            peer.command('imageAck', view, receipt=packet['receipt'])
            packet = peer.until(kind='images', view=view)
            assert packet['generation'] == packet['commit'] == reset['commit']
            count = sum(map(len, packet['chunks'].values()))
            assert count == min(65536, remaining)
            for token, part in packet['chunks'].items():
                image = tokens[token]
                start = offsets[image]
                offsets[image] += len(part)
                assert part == expected[image][start:offsets[image]]
            remaining -= count
        print('PASS exact static RGBA bytes:', len(expected) * 512 * 512 * 4)
        peer.command('destroySession', view)
        peer.destroyed()
        print('PASS reset restarted transfer, exact RGBA, destroy bypassed credit')


if __name__ == '__main__':
    check(*sys.argv[1:])

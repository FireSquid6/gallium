# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""image_test.py HOST BUILD_ID [first|heavy|capacity|markers]; see delayed-image."""

import base64
import hashlib
import json
import sys
import uuid
from contextlib import ExitStack

from lifecycle_test import Peer


def rendition(size, pixels):
    encoded = base64.b64encode(pixels).decode()
    asset = json.dumps(['static', size, size, encoded], separators=(',', ':'))
    return hashlib.sha256(asset.encode()).hexdigest(), encoded


def markers(peer, view, claim):
    red = b'\xff\0\0\xff'
    green = b'\0\xff\0\xff'
    previous = set()
    for step, middle in enumerate((bytes(4), b'\x1b\x37\x93\xff', bytes(4))):
        stripe = red * 8 + middle * 8 + red * 16
        expected = dict([rendition(32, red * 256 + stripe * 8 + red * 512)])
        if not step:
            expected.update([rendition(32, green * 1024)])
        offers = {}
        while set(offers.values()) != expected.keys():
            event = peer.until(view=view)
            assert event.get('kind') != 'images' and 'error' not in event
            if event.get('base') == 0:
                generation = event['commit']
            for key, asset in event.get('assets', {}).items():
                assert asset[0] not in ('static', 'image', 'video-zlib')
                if asset[0] == 'pending':
                    assert key in expected and asset[1:3] == [32, 32]
                    assert asset[3] not in previous
                    offers[asset[3]] = key
        peer.command('need', view, generation=generation, ids=list(previous | offers.keys()))
        packet = peer.until(kind='images', view=view)
        assert packet['chunks'] == {token: expected[key] for token, key in offers.items()}
        peer.command('imageAck', view, receipt=packet['receipt'])
        previous.update(offers)
        if step < 2:
            for action in ('down', 'up'):
                peer.command('mouse', view, claim=claim, x=10, y=10, type=action,
                             button=1, clicks=1, mods=0, presented=packet['commit'])
    print('PASS sprite crops, opaque hole, translucent neighbor, fresh re-cover token')


def check(host, build, page='first'):
    red, green = b'\xff\0\0\xff', b'\0\xff\0\xff'
    size = 512 if page == 'capacity' else 200
    half = size // 2
    margin = half - 20
    row = red * half + green * half
    masked = red * margin + bytes(40 * 4) + green * margin
    expected = dict([rendition(size, row * margin + masked * 40 + row * margin)])
    if page in ('heavy', 'capacity'):
        second = b'\xff\0\xff\xff' * half + b'\0\xff\xff\xff' * half
        expected.update([rendition(size, second * size)])
    name = 'image-' + uuid.uuid4().hex
    with ExitStack() as stack:
        peer = Peer(stack, host, build)
        peer.exchange('create\t' + name, 'created')
        peer.select(name)
        state = peer.until(kind='state', control=True)
        view = state['view']
        claim = state['claim']
        if page == 'capacity':
            peer.command('resize', view, claim=claim, width=1264, height=640)
            peer.until(view=view, width=1264, height=640)
        peer.command('navigate', view, claim=claim,
                     url='http://127.0.0.1:38794/' + page)
        if page == 'markers':
            markers(peer, view, claim)
            peer.command('destroySession', view)
            peer.destroyed()
            return
        pending = {}
        while set(pending.values()) != expected.keys():
            event = peer.until(view=view)
            assert event.get('kind') != 'images'
            if event.get('base') == 0:
                generation = event['commit']
                pending.clear()
            for key, asset in event.get('assets', {}).items():
                if asset[0] == 'pending':
                    assert key in expected and asset[:3] == ['pending', size, size]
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
            assert asset[:3] == ['pending', size, size] and asset[3] not in pending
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
        print('PASS exact static RGBA bytes:', len(expected) * size * size * 4)
        peer.command('destroySession', view)
        peer.destroyed()
        print('PASS reset restarted transfer, exact RGBA, destroy bypassed credit')


if __name__ == '__main__':
    check(*sys.argv[1:])

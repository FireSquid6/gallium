# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Live warm.html probe: python3 scroll_test.py HOST BUILD_ID."""

import sys
import uuid
from contextlib import ExitStack

from lifecycle_test import Peer


def check(host, build):
    with ExitStack() as stack:
        peer = Peer(stack, host, build)
        name = 'scroll-' + uuid.uuid4().hex
        peer.exchange('create\t' + name, 'created')
        peer.select(name)
        state = peer.until(kind='state', control=True)
        view, claim = state['view'], state['claim']
        peer.command('resize', view, claim=claim, width=1264, height=601)
        peer.until(view=view, width=1264, height=601)
        peer.command('navigate', view, claim=claim,
                     url='http://127.0.0.1:38795/warm.html')
        while True:
            frame = peer.until(view=view)
            text = [layer for layer in frame.get('layers', [])
                    if len(layer.get('ops', [])) > 1000]
            if text:
                break
        original, = text
        assets = frame['assets']
        for op in original['ops']:
            if op[0] == 'path':
                assert assets[op[4]][0] == 'path'
        previous = original
        for dy in (-120, 120):
            peer.command('wheel', view, claim=claim, presented=frame['commit'],
                         x=150, y=50, dx=0, dy=dy, mods=0)
            delta = peer.until(view=view, base=frame['commit'])
            assert not delta['assets']
            change, = [layer for layer in delta['layers'] if layer['id'] == original['id']]
            count = change['suffix']
            assert 1000 < count <= len(previous['ops'])
            assert bool(change['ops']) == (dy > 0)
            reconstructed = change['ops'] + previous['ops'][-count:]
            peer.command('reset', view)
            frame = peer.until(view=view, base=0)
            assert frame['assets'] == assets
            assert all('suffix' not in layer for layer in frame['layers'])
            previous, = [layer for layer in frame['layers'] if layer['id'] == original['id']]
            assert previous['ops'] == reconstructed
            assert previous['geometry'] == change['geometry']
        assert previous == original
        peer.command('destroySession', view)
        peer.destroyed()
        print('PASS culled and restored paint match full resets')


if __name__ == '__main__':
    check(*sys.argv[1:])

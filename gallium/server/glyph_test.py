# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Live probe: python3 glyph_test.py HOST BUILD_ID.

On the server serve gallium/fixtures/latency/glyphs.html alongside
third_party/blink/web_tests/third_party/Tinos/{tinos-bold.ttf,LICENSE.txt}
using python3 -m http.server 38795 --bind 127.0.0.1 in a private directory.
"""

import sys
import uuid
from contextlib import ExitStack

from lifecycle_test import Peer


def check(host, build):
    name = 'glyph-' + uuid.uuid4().hex
    with ExitStack() as stack:
        peer = Peer(stack, host, build)
        peer.exchange('create\t' + name, 'created')
        peer.select(name)
        state = peer.until(kind='state', control=True)
        view, claim = state['view'], state['claim']
        peer.command('navigate', view, claim=claim,
                     url='http://127.0.0.1:38795/glyphs.html')
        while True:
            frame = peer.until(view=view)
            paths = [op for layer in frame.get('layers', [])
                     for op in layer.get('ops', []) if op[0] == 'path']
            if paths:
                break

        _, positions, _, colors, assets = zip(*paths)
        small, large = assets[0], assets[3]
        assert small != large
        assert assets == (small, small, small, large, large, small)
        black, red = 'FF000000', 'FFFF0000'
        assert colors == (black, black, red, black, black, black)
        assert all(left < right for left, right in zip(positions, positions[1:]))
        print('PASS distinct sizes, colors and positions')

        # Reusing one outline must not bypass the per-draw verb limit.
        for action in ('down', 'up'):
            peer.command('mouse', view, claim=claim, presented=frame['commit'],
                         x=10, y=30, type=action,
                         button=1, clicks=1, mods=0)
        while True:
            frame = peer.until(view=view)
            if 'error' in frame or 'layers' in frame:
                break
        assert frame.get('error') == 'unsupported', frame.keys()
        peer.command('destroySession', view)
        peer.destroyed()
        print('PASS repeated outline rejected over budget')


if __name__ == '__main__':
    check(*sys.argv[1:])

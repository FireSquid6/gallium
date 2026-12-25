# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Matched isolated R5 probe: python3 prefetch_test.py HOST BUILD_ID."""

import sys
import uuid
from contextlib import ExitStack

from lifecycle_test import Peer


def render(peer, view):
    while True:
        frame = peer.until(view=view)
        assert 'error' not in frame, frame
        if 'commit' in frame and 'kind' not in frame:
            return frame


def check(host, build):
    with ExitStack() as stack:
        owner = Peer(stack, host, build)
        observer = Peer(stack, host, build)
        name = 'prefetch-' + uuid.uuid4().hex
        owner.exchange('create\t' + name, 'created')
        owner.select(name)
        state = owner.until(kind='state', control=True)
        view, claim = state['view'], state['claim']
        owner.command('resize', view, claim=claim, width=640, height=480)
        owner.until(view=view, width=640, height=480)
        owner.command('navigate', view, claim=claim,
                      url='http://127.0.0.1:38762/scroll/index.html')
        first = None
        loaded = False
        while not loaded or not first:
            event = owner.until(view=view)
            if event.get('kind') == 'state':
                loaded = event['title'] == '640x480 rows 4096' and not event['loading']
            elif 'scroll' in event:
                first = event
        owner.command('reset', view)
        while True:
            frame = owner.until(view=view, base=0)
            initial = frame.get('scroll')
            if (initial and frame['commit'] > first['commit'] and
                    initial['epoch'] > first['scroll']['epoch']):
                break
        assert initial['claim'] == claim and initial['ack'] == 0
        assert (initial['y'], initial['max'], initial['lo'], initial['hi']) == (0, 3616, 0, 960)
        observer.select(name)
        observer.until(kind='state', view=view, control=False)
        assert 'scroll' not in render(observer, view)
        steps = [(120, 0), (-120, 120), (-240, 360), (-600, 960),
                 (120, 840), (-240, 1080), (-4096, 3616), (-120, 3616)]
        for seq, (dy, expected) in enumerate(steps, 1):
            grant = frame['scroll']
            owner.command('wheel', view, claim=claim, presented=frame['commit'],
                          x=100, y=190, dx=0, dy=dy, mods=0, epoch=grant['epoch'],
                          window=grant['window'], seq=seq, ahead=1 if dy < 0 else -1)
            frame = render(owner, view)
            result = frame['scroll']
            assert result['epoch'] == initial['epoch'] and result['ack'] == seq
            assert result['y'] == expected, result
            assert result['lo'] <= expected <= result['hi'] - 480
            assert result['hi'] - result['lo'] <= 1440
            if expected == 960:
                assert (result['lo'], result['hi']) == (480, 1920)
            if expected in (360, 960, 3616) and expected != grant['y']:
                assert result['window'] > grant['window']
            else:
                assert result['window'] == grant['window']
            print('post-gesture export', frame['commit'], result, flush=True)
            assert 'scroll' not in render(observer, view)
        observer.command('takeover', view)
        state = observer.until(kind='state', control=True, view=view)
        reset = render(observer, view)
        assert reset['base'] == 0 and reset['scroll']['claim'] == state['claim']
        assert reset['scroll']['epoch'] > initial['epoch']
        # replaceState on mousedown changes URL, not pointer ownership.
        observer.command('navigate', view, claim=state['claim'],
                         url='http://127.0.0.1:38762/scroll/holds.html')
        while True:
            page = observer.until(view=view)
            if 'scroll' in page and page['scroll']['epoch'] > reset['scroll']['epoch']:
                break
        mouse = dict(claim=state['claim'], x=350, y=150, button=1, clicks=1)
        observer.command('mouse', view, **mouse, type='down', mods=64,
                         presented=page['commit'])
        pressed = observer.until(kind='state', title='mousedown Row 2 clicks 0')
        assert pressed['url'].endswith('#press1')
        observer.command('mouse', view, **mouse, type='up', mods=0,
                         presented=page['commit'])
        observer.until(kind='state', title='click Row 2 clicks 1')
        print('PASS same-document change preserves release and one click')
        observer.command('destroySession', view)
        observer.destroyed()
        owner.destroyed()
        print('PASS bounded root grants, equal-pixel ACK, observer, takeover')


if __name__ == '__main__':
    check(*sys.argv[1:])

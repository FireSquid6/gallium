# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Live embedded-frame/input.html probe: frame_input_test.py HOST BUILD_ID."""

import sys
import uuid
from contextlib import ExitStack

from lifecycle_test import Peer


def composed(peer, view):
    # The nested pink background must actually reach the wire, not just load.
    while True:
        frame = peer.until(view=view)
        if 'FFFFCCEE' in str(frame.get('layers', [])):
            return frame['commit']


def click(peer, view, claim, presented, x, y):
    for action in ('down', 'up'):
        peer.command('mouse', view, claim=claim, presented=presented,
                     type=action, x=x, y=y, button=1, clicks=1, mods=0)


def expect(peer, view, prefix):
    while True:
        title = peer.until(kind='state', view=view)['title']
        for status in title.split('|'):
            if status.startswith(prefix):
                return status


def check(host, build):
    with ExitStack() as stack:
        owner, other = Peer(stack, host, build), Peer(stack, host, build)
        name = 'frame-' + uuid.uuid4().hex
        owner.exchange('create\t' + name, 'created')
        owner.select(name)
        state = owner.until(kind='state', control=True)
        view, claim = state['view'], state['claim']
        owner.command('navigate', view, claim=claim,
                      url='http://127.0.0.1:38785/input.html')
        commit = composed(owner, view)
        for level, x, y in [('root', 40, 16), ('direct', 80, 96), ('nested', 120, 176)]:
            click(owner, view, claim, commit, x, y)
            assert expect(owner, view, level + ' click') == level + ' click 1 y=0'
            click(owner, view, claim, commit, x + 140, y)
            expect(owner, view, level + ' focus')
            for action in ('down', 'up'):
                owner.command('key', view, claim=claim, presented=commit,
                              type=action, key='x', code='KeyX', vk=88,
                              text='x' if action == 'down' else '', mods=0)
            expect(owner, view, level + ' type1')
        print('PASS root, direct and nested click, focus and typing')
        for level, x, y in [('root', 470, 96), ('direct', 510, 176)]:
            click(owner, view, claim, commit, x, y)
            expect(owner, view, level + ' cover')
        for level, y in [('nested', 205), ('direct', 125)]:
            owner.command('wheel', view, claim=claim, presented=commit,
                          x=200, y=y, dx=0, dy=-120, mods=0)
            expect(owner, view, level + ' scroll 1 y=120')
        print('PASS parent overlays and independent wheel targets')

        owner.command('reset', view)
        old = owner.until(view=view, base=0)['commit']
        click(owner, view, claim, old, 430, 16)
        expect(owner, view, 'root replace')
        new = composed(owner, view)
        assert new > old
        other.select(name)
        other.until(kind='state', view=view, control=False)
        click(other, view, claim, new, 120, 176)  # observer
        owner.command('mouse', view, claim=claim, presented=new,
                      type='down', x=120, y=176, button=1, clicks=1, mods=0)
        assert expect(owner, view, 'nested down') == 'nested down 0 y=0'
        other.command('takeover', view)
        current = other.until(kind='state', view=view, control=True)['claim']
        assert current > claim
        other.command('mouse', view, claim=current, presented=new,
                      type='up', x=120, y=176, button=1, clicks=1, mods=0)
        click(other, view, claim, new, 120, 176)  # stale claim
        click(other, view, current, old, 120, 176)  # old document
        click(other, view, current, new, -1, 176)
        # A focus report from the same widget is a barrier for prior clicks.
        click(other, view, current, new, 260, 176)
        assert expect(other, view, 'nested focus') == 'nested focus 0 y=0'
        click(other, view, current, new, 120, 176)
        assert expect(other, view, 'nested click') == 'nested click 1 y=0'
        other.command('destroySession', view)
        other.destroyed()
        owner.destroyed()
        print('PASS replacement, observer, takeover and stale input')


if __name__ == '__main__':
    check(*sys.argv[1:])

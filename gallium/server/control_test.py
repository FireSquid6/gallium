# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Live disposable server probe: python3 control_test.py HOST BUILD_ID."""

import json
import sys
import uuid
from contextlib import ExitStack

from lifecycle_test import Peer


def check(host, build):
    name = 'control-' + uuid.uuid4().hex
    with ExitStack() as stack:
        owner, other = [Peer(stack, host, build) for _ in range(2)]
        owner.exchange('create\t' + name, 'created')
        owner.select(name)
        first = owner.until(kind='state', control=True)
        view = first['view']
        claim = first['claim']
        assert claim > 0
        for width in (1000, 1100, 1200):
            owner.command('resize', view, claim=claim, width=width, height=555)
            owner.until(view=view, width=width, height=555, base=0)
        print('PASS consecutive controller resizes with fresh baselines')
        other.select(name)
        other.until(kind='state', view=view, control=False, claim=0)

        # Hold serialized old input until a takeover round trip. Queue it
        # behind reacquisition without waiting for the new state. closeTab
        # makes a missed generation check observable without renderer timing.
        stale = [dict(op='key', type='down', key='x', code='KeyX', vk=88,
                      text='x', mods=0), dict(op='resize', width=700, height=500),
                 dict(op='closeTab')]
        queued = [json.dumps(dict(cmd, view=view, claim=claim)) for cmd in stale]
        other.command('takeover', view)
        other.until(kind='state', view=view, control=True)
        owner.until(kind='state', view=view, control=False, claim=0)
        owner.command('takeover', view)
        for command in queued:
            owner.send(command, 4)
        owner.command('newTab', view)
        other.until(kind='state', view=view, control=False, claim=0)
        while True:
            state = owner.until(kind='state')
            assert state['control'] and state['tabs'][0]['view'] == view
            if state['view'] != view:
                break
            assert state['claim'] > claim
        second = state['view']
        assert [tab['view'] for tab in state['tabs']] == [view, second]
        assert all(tab['claimed'] for tab in state['tabs'])
        print('PASS queued stale generation, two claims', view, second)

        # A single state emitted after Detach is the disconnect barrier.
        other.until(kind='state', view=view, views=[view, second], control=False)
        owner.writer.close()
        while True:
            state = other.until(kind='state', views=[view, second])
            assert state['view'] == view and not state['control'] and not state['claim']
            if not any(tab['claimed'] for tab in state['tabs']):
                break
        other.command('takeover', view)
        other.until(kind='state', view=view, control=True)
        other.command('destroySession', view)
        other.destroyed()
        print('PASS disconnect released both claims, no promotion, explicit takeover')


if __name__ == '__main__':
    check(*sys.argv[1:])

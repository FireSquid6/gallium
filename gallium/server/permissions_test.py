# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Serve fixtures/permissions at 127.0.0.1:38805; permissions_test.py HOST BUILD_ID."""

import json
import re
import sys
import uuid
from contextlib import ExitStack

from frame_input_test import click
from lifecycle_test import Peer

ORIGIN = 'http://127.0.0.1:38805'
READY = 'No activation: NotAllowedError / prompt'


class Observer(Peer):
    def read(self, width):
        data = super().read(width)
        if width == 4:
            assert 'windowManagement' not in json.loads(data)
        return data


def check(host, build):
    with ExitStack() as stack:
        owner = Peer(stack, host, build)
        other = Observer(stack, host, build)
        name = 'permissions-' + uuid.uuid4().hex
        owner.exchange('create\t' + name, 'created')
        owner.select(name)
        state = owner.until(kind='state', control=True)
        view, claim = state['view'], state['claim']

        def navigate(path):
            url = ORIGIN + '/' + path
            owner.command('navigate', view, claim=claim, url=url)
            owner.until(kind='state', url=url, title=READY, loading=False)

        def request():
            owner.command('reset', view)
            commit = owner.until(view=view, base=0)['commit']
            click(owner, view, claim, commit, 40, 30)
            while True:
                state = owner.until(kind='state', view=view)
                if 'windowManagement' in state:
                    prompt = state['windowManagement']
                    assert prompt['origin'] == ORIGIN
                    assert re.fullmatch('[0-9A-F]{32}', prompt['token'])
                    return prompt['token']

        def answer(peer, token, action='allow'):
            peer.command('permission', view, claim=claim, token=token, action=action)

        def outcome(title):
            while True:
                state = owner.until(kind='state', view=view)
                assert 'windowManagement' not in state
                if state['title'] == title:
                    return

        navigate('')
        other.select(name)
        other.until(kind='state', view=view, control=False)
        first = request()
        answer(other, first)
        other.command('reset', view)
        other.until(view=view, base=0)
        answer(owner, first, 'dismiss')
        outcome('NotAllowedError / prompt')
        other.until(kind='state', title='NotAllowedError / prompt')
        print('PASS observer cannot see or answer, dismissal leaves prompt')
        second = request()
        assert second != first
        answer(owner, first)
        answer(owner, second, 'deny')
        outcome('NotAllowedError / denied')
        print('PASS stale token ignored, explicit denial')
        navigate('?allow')
        answer(owner, request())
        outcome('Screens: 1 / granted')
        navigate('?fresh')
        print('PASS getScreenDetails granted, same-origin new document ungranted')
        stale = request()
        navigate('?replaced')
        current = request()
        answer(owner, stale)
        answer(owner, current, 'deny')
        outcome('NotAllowedError / denied')
        navigate('?reset')
        stale = request()
        owner.command('reset', view)
        answer(owner, stale)
        outcome('NotAllowedError / prompt')
        print('PASS controller reset invalidates pending intent')
        navigate('?takeover')
        stale = request()
        other.command('takeover', view)
        other.until(kind='state', control=True)
        owner.until(kind='state', control=False, title='NotAllowedError / prompt')
        answer(owner, stale)
        print('PASS navigation and takeover cancel pending decisions')
        owner.command('takeover', view)
        claim = owner.until(kind='state', control=True)['claim']
        other.until(kind='state', control=False)
        navigate('?disconnect')
        request()
        owner.writer.close()
        while True:
            state = other.until(kind='state', view=view, control=False)
            if not state['tabs'][0]['claimed'] and state['title'] == 'NotAllowedError / denied':
                break
        other.command('destroySession', view)
        other.destroyed()
        print('PASS disconnect resolves pending promise without granting to observer')


if __name__ == '__main__':
    check(*sys.argv[1:])

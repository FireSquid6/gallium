# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Exercise the live test server: python3 lifecycle_test.py HOST BUILD_ID."""

import json
import re
import subprocess
import sys
import uuid
from contextlib import ExitStack


class Peer:
    def __init__(self, stack, host, build):
        command = host if isinstance(host, list) else [
            'ssh', '-T', '-oBatchMode=yes', '-oStrictHostKeyChecking=yes',
            '-oClearAllForwardings=yes', '-oForwardAgent=no', '-oControlPath=none',
            '--', host, '~/gallium/gallium_bridge'
        ]
        bridge = stack.enter_context(subprocess.Popen(
            command, stdin=subprocess.PIPE, stdout=subprocess.PIPE))
        self.reader = bridge.stdout
        self.writer = bridge.stdin
        identity = 'gallium/15\t' + build
        self.exchange('hello\t' + identity, 'ready\t' + identity)

    def send(self, text, width):
        data = text.encode()
        self.writer.write(len(data).to_bytes(width, 'big') + data)
        self.writer.flush()

    def read(self, width):
        header = self.reader.read(width)
        assert len(header) == width, 'unexpected EOF'
        size = int.from_bytes(header, 'big')
        assert 0 < size <= 2 * 1024 * 1024
        data = self.reader.read(size)
        assert len(data) == size
        return data.decode()

    def exchange(self, command, expected):
        self.send(command, 2)
        response = self.read(2)
        assert response == expected, response

    def select(self, name):
        self.send('select\t' + name, 2)
        reply = self.read(2)
        assert re.fullmatch(r'selected\t[0-9a-f]{32}', reply)
        return reply.split('\t')[1]

    def command(self, op, view, **fields):
        self.send(json.dumps(dict(op=op, view=view, **fields)), 4)

    def until(self, views=None, **fields):
        while True:
            assert self.read(2) == 'snapshot'
            event = json.loads(self.read(4))
            if event.get('kind') == 'state' and views is not None:
                if [tab['view'] for tab in event['tabs']] != views:
                    continue
            if all(event.get(key) == value for key, value in fields.items()):
                return event
            assert event.get('kind') != 'sessionDestroyed'

    def destroyed(self):
        self.until(kind='sessionDestroyed')
        assert self.reader.read(1) == b''


def check(host, build):
    name = 'check-' + uuid.uuid4().hex
    with ExitStack() as stack:
        owner, observer, fresh = [Peer(stack, host, build) for _ in range(3)]
        owner.exchange('create\t' + name, 'created')
        owner.select(name)
        initial = owner.until(kind='state', control=True)
        first = initial['view']
        observer.select(name)
        observer.until(kind='state', view=first, control=False)

        observer.command('closeTab', first, claim=initial['claim'])
        observer.command('newTab', first)
        state = observer.until(kind='state', control=True)
        second = state['view']
        assert [tab['view'] for tab in state['tabs']] == [first, second]
        owner.until(kind='state', view=first, views=[first, second], control=True)

        observer.command('closeTab', first, claim=state['claim'])  # stale view
        observer.command('selectTab', second, target=first)
        observer.until(kind='state', view=first, views=[first, second], control=False)
        observer.command('selectTab', first, target=second)
        current = observer.until(kind='state', view=second, control=True)
        observer.command('closeTab', second, claim=current['claim'])
        observer.until(kind='state', view=first, control=False)

        owner.command('closeTab', first, claim=initial['claim'])
        for peer in (owner, observer):
            peer.until(kind='state', view=0, control=False, tabs=[])
        fresh.select(name)
        assert fresh.until(kind='state')['tabs'] == []
        fresh.command('newTab', 0)
        third = fresh.until(kind='state', control=True)['view']
        assert third not in (0, first, second)
        for peer in (owner, observer):
            peer.until(kind='state', view=third, control=False)

        observer.command('destroySession', third)
        for peer in (owner, observer, fresh):
            peer.destroyed()

        replacement = Peer(stack, host, build)
        replacement.exchange('create\t' + name, 'created')
        replacement.select(name)
        current = replacement.until(kind='state', control=True)
        view = current['view']
        assert view not in (0, first, second, third)
        replacement.command('closeTab', view, claim=current['claim'])
        replacement.until(kind='state', view=0, tabs=[])
        replacement.command('destroySession', 0)
        replacement.destroyed()
        print('PASS observer/stale close, independent views, empty reattach,',
              'broadcast destroy, name reuse and empty destroy')


if __name__ == '__main__':
    check(*sys.argv[1:])

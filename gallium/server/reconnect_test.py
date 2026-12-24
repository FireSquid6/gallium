# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Exercise overlapping SSH attachments: python3 reconnect_test.py HOST BUILD_ID."""

import sys
import uuid
from contextlib import ExitStack

from lifecycle_test import Peer


def check(host, build):
    name = 'check-' + uuid.uuid4().hex
    with ExitStack() as stack:
        owner, resumed, replacement = [Peer(stack, host, build) for _ in range(3)]
        owner.exchange('create\t' + name, 'created')
        token = owner.select(name)
        first = owner.until(kind='state', control=True)['view']
        owner.command('newTab', first)
        state = owner.until(kind='state', control=True)
        while state['view'] == first:
            state = owner.until(kind='state', control=True)
        assert all(tab['claimed'] for tab in state['tabs'])
        second = state['view']
        resumed.exchange('resume\t' + token, 'selected\t' + token)
        observed = resumed.until(kind='state')
        assert observed['view'] == second and not observed['control']
        assert [tab['claimed'] for tab in observed['tabs']] == [False, False]
        owner.reader.read()  # Drain pending snapshots through EOF.
        resumed.command('destroySession', second)
        resumed.destroyed()
        replacement.exchange('create\t' + name, 'created')
        replacement.exchange('resume\t' + token, 'missing')
        replacement.select(name)
        replacement.command('destroySession', replacement.until(kind='state')['view'])
        replacement.destroyed()
        print('PASS overlapping resume releases both claims, fences old stream,',
              'and never restores into a reused session name')


if __name__ == '__main__':
    check(*sys.argv[1:])

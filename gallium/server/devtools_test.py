# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Serve fixtures at 127.0.0.1:38762; devtools_test.py HOST BUILD_ID."""

import json
import sys
import uuid
from contextlib import ExitStack

from frame_input_test import click
from lifecycle_test import Peer

URL = 'http://127.0.0.1:38762/devtools/'


class InspectorPeer(Peer):
    expected = None
    ticket = None

    def read(self, width):
        data = super().read(width)
        if width == 4:
            event = json.loads(data)
            if event.get('kind') == 'state':
                self.ticket = event.get('ticket')
                assert not self.ticket or event['control'] and event['claim'] > 0
            if event.get('kind') == 'inspection':
                assert self.expected == event['ticket'] == self.ticket
                self.expected = None
                assert set(event) == {'kind', 'view', 'claim', 'ticket', 'dom', 'console'}
                assert len(event['dom']) <= 128 and len(event['console']) <= 64
                assert 'SECRET' not in data and 'objectId' not in data
        return data

    def snapshot(self, action, view, claim):
        assert self.ticket
        self.expected = self.ticket
        self.command('inspect', view, claim=claim, action=action, ticket=self.ticket)
        return self.until(kind='inspection', view=view, claim=claim)

    def loaded(self):
        painted = ready = False
        while not (painted and ready and self.ticket):
            event = self.until()
            painted |= 'FFFFCCEE' in str(event.get('layers', []))
            ready |= event.get('title') == 'Inspect ready' and not event['loading']

    def rotated(self, old):
        while not self.ticket or self.ticket == old:
            self.until(kind='state')


def check(host, build):
    with ExitStack() as stack:
        owner, other = [InspectorPeer(stack, host, build) for _ in range(2)]
        name = 'inspect-' + uuid.uuid4().hex
        owner.exchange('create\t' + name, 'created')
        owner.select(name)
        initial = owner.until(kind='state', control=True)
        view, claim = initial['view'], initial['claim']
        owner.command('navigate', view, claim=claim, url=URL)
        owner.loaded()
        old = owner.ticket
        owner.command('reset', view)
        owner.rotated(old)
        commit = owner.until(view=view, base=0)['commit']
        reconnect = other.select(name)
        other.until(kind='state', view=view, control=False)
        assert other.ticket is None
        other.command('inspect', view, claim=claim, ticket=owner.ticket, action='open')
        owner.command('inspect', view, claim=claim, ticket=old, action='open')
        owner.command('inspect', view, claim=claim, ticket=owner.ticket,
                      action='open', method='Runtime.enable')

        first = owner.snapshot('open', view, claim)
        assert first['console'] == [] and 'section#initial.sample' in str(first['dom'])
        print('PASS main DOM without replay, form values or child content')

        click(owner, view, claim, commit, 40, 30)
        owner.until(kind='state', title='Mutation complete')
        second = owner.snapshot('refresh', view, claim)
        assert 'section#changed.sample' in str(second['dom'])
        assert second['console'] == [
            'log: main message', 'warning: yellow warning', 'error: red error'
        ], second
        print('PASS refresh, main-only console, no same/cross-site child or object data')

        old = owner.ticket
        owner.command('inspect', view, claim=claim, action='close', ticket=old)
        owner.rotated(old)
        owner.command('inspect', view, claim=claim, action='refresh', ticket=old)
        owner.snapshot('open', view, claim)
        old = owner.ticket
        click(owner, view, claim, commit, 330, 30)
        owner.rotated(old)

        old = owner.ticket
        owner.command('reload', view, claim=claim)
        owner.loaded()
        assert owner.ticket != old
        owner.command('inspect', view, claim=claim, action='refresh', ticket=old)
        assert owner.snapshot('open', view, claim)['console'] == []
        print('PASS oversized event, explicit close, reset and navigation rotate authority')

        old = owner.ticket
        other.command('takeover', view)
        owner.until(kind='state', control=False)
        assert not owner.ticket
        owner.command('inspect', view, claim=claim, action='refresh', ticket=old)
        current = other.until(kind='state', control=True)
        other.until(view=view, base=0)
        other.rotated(old)
        other.command('inspect', view, claim=current['claim'], action='open', ticket=old)
        assert other.snapshot('open', view, current['claim'])['console'] == []

        resumed = InspectorPeer(stack, host, build)
        resumed.exchange('resume\t' + reconnect, 'selected\t' + reconnect)
        resumed.until(kind='state', view=view, control=False)
        assert not resumed.ticket
        other.reader.read()  # Old generation reaches EOF.
        resumed.command('takeover', view)
        current = resumed.until(kind='state', control=True)
        resumed.rotated(other.ticket)
        assert not resumed.snapshot('open', view, current['claim'])['console']
        resumed.command('closeTab', view, claim=current['claim'])
        for peer in (owner, resumed):
            peer.until(kind='state', view=0, tabs=[])
            assert not peer.ticket
        resumed.command('destroySession', 0)
        owner.destroyed()
        resumed.destroyed()
        print('PASS observer, stale ticket, takeover, overlapping resume and tab close')


if __name__ == '__main__':
    check(*sys.argv[1:])

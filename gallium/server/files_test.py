# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Live loopback file-transfer fixture: files_test.py HOST BUILD_ID."""

import base64
import sys
import uuid
from contextlib import ExitStack

from frame_input_test import click
from lifecycle_test import Peer

ORIGIN = 'http://127.0.0.1:38795'
PAYLOAD = bytes(range(256)) * 256


def check(host, build):
    with ExitStack() as stack:
        owner, observer = (Peer(stack, host, build) for _ in range(2))
        name = 'files-' + uuid.uuid4().hex
        owner.exchange('create\t' + name, 'created')
        owner.select(name)
        state = owner.until(kind='state', control=True)
        view, claim = state['view'], state['claim']
        owner.command('navigate', view, claim=claim, url=ORIGIN + '/')
        while True:
            event = owner.until(view=view)
            if 'FFEEFFEE' in str(event.get('layers', [])):
                break
        observer.select(name)
        observer.until(kind='state', view=view, control=False)

        def prompt(action, y=72):
            owner.command('reset', view)
            commit = owner.until(view=view, base=0)['commit']
            click(owner, view, claim, commit, 40, 15 if action == 'open' else y)
            message = owner.until(kind='file', action=action, claim=claim)
            assert message['origin'] == ORIGIN
            assert message['size'] == (0 if action == 'open' else len(PAYLOAD))
            return message['id']

        def upload(peer, request, size, filename='fixture.bin'):
            peer.command('file', view, claim=claim, id=request, action='upload',
                         size=size, name=filename, data=base64.b64encode(PAYLOAD).decode())

        for size, filename in [(65537, 'big'), (65535, 'short'), (65536, '/tmp/path')]:
            request = prompt('open')
            upload(owner, request, size, filename)
            owner.until(kind='file', action='cancel', id=request)
        print('PASS oversize, short and absolute name rejected')
        request = prompt('open')
        observer.command('takeover', view)
        observer.until(kind='state', view=view, control=True)
        owner.until(kind='state', view=view, control=False)
        owner.command('takeover', view)
        claim = owner.until(kind='state', view=view, control=True)['claim']
        upload(owner, request, 65536)
        next_request = prompt('open')
        assert next_request > request
        upload(observer, next_request, 65536, '/tmp/forbidden')
        observer.command('reset', view)
        observer.until(view=view, base=0)
        upload(owner, next_request, 65536)
        owner.until(kind='state', title='Exact fixture.bin')
        print('PASS takeover fenced pending chooser, exact 65536-byte upload')
        request = prompt('save')
        owner.command('file', view, claim=claim, id=request, action='save')
        data = owner.until(kind='file', id=request)
        assert data['action'] == 'data' and data['size'] == len(PAYLOAD), data['action']
        assert base64.b64decode(data['data'], validate=True) == PAYLOAD
        print('PASS exact 65536-byte authorized download')
        request = prompt('save', y=252)
        owner.command('file', view, claim=claim, id=request, action='save')
        assert owner.until(kind='file', id=request)['action'] == 'cancel'
        print('PASS truncated download produced no data')
        request = prompt('save')
        owner.command('navigate', view, claim=claim, url=ORIGIN + '/?left')
        owner.until(kind='file', action='cancel', id=request)
        owner.command('file', view, claim=claim, id=request, action='save')
        owner.command('destroySession', view)
        owner.destroyed()
        observer.destroyed()
        print('PASS navigation cancelled pending save; session destroyed')


if __name__ == '__main__':
    check(*sys.argv[1:])

#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Live clear.html probe: media_test.py HOST BUILD_ID CLEAR_URL."""

import base64
import sys
import uuid
from contextlib import ExitStack

from frame_input_test import click
from lifecycle_test import Peer


def check(host, build, url):
    with ExitStack() as stack:
        owner, other = (Peer(stack, host, build) for _ in range(2))
        name = 'media-' + uuid.uuid4().hex
        owner.exchange('create\t' + name, 'created')
        owner.select(name)
        state = owner.until(kind='state', control=True)
        view, claim = state['view'], state['claim']
        owner.command('navigate', view, claim=claim, url=url)
        while True:
            frame = owner.until(view=view)
            if frame.get('video'):
                break
        layer = frame['video']
        other.select(name)
        other.until(kind='state', view=view, control=False)
        click(owner, view, claim, frame['commit'], 80, 253)
        ticks = 0
        # Withhold all PCM credits. Subsequent paint and takeover must pass.
        for _ in range(4):
            packet = owner.until(kind='audio', view=view)
            assert packet['claim'] == claim and packet['layer'] == layer
            assert packet['ticks'] > ticks
            ticks = packet['ticks']
            pcm = base64.b64decode(packet['pcm'], validate=True)
            assert 0 < len(pcm) <= 19200 and len(pcm) % 4 == 0 and any(pcm)
        owner.command('reset', view)
        while True:
            event = owner.until(view=view)
            assert event.get('kind') != 'audio' or not event['pcm']
            if event.get('base') == 0:
                assert event.get('video') == layer
                break
        print('PASS bounded PCM, increasing ticks and reset under withheld credit')
        other.command('takeover', view)
        while True:
            event = other.until(view=view)
            assert event.get('kind') != 'audio'
            if event.get('control'):
                current = event['claim']
                assert current > claim
                break
        owner.until(kind='state', view=view, control=False)
        for _ in range(4):
            owner.command('audioAck', view)
        packet = other.until(kind='audio', view=view)
        assert packet['claim'] == current and packet['layer'] == layer
        assert packet['ticks'] > ticks and packet['pcm']
        owner.command('reset', view)
        while True:
            event = owner.until(view=view)
            assert event.get('kind') != 'audio' and 'video' not in event
            if event.get('base') == 0:
                break
        print('PASS observer silent, takeover reauthorized, old owner silent')
        other.command('destroySession', view)
        owner.destroyed()
        other.destroyed()
        print('PASS destroy bypassed withheld credit')


if __name__ == '__main__':
    check(*sys.argv[1:])

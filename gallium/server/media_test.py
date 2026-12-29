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


def denied(event):
    assert event.get('kind') != 'audio' and 'video' not in event
    # clear.html contains no other images. Check bodies, not just the marker.
    for asset in event.get('assets', {}).values():
        assert asset[0] not in ('image', 'video-zlib')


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
            assert frame.get('kind') != 'audio'
            if frame.get('video'):
                break
        layer = frame['video']
        assert any(asset[0] in ('image', 'video-zlib')
                   for asset in frame['assets'].values())
        other.select(name)
        other.until(kind='state', view=view, control=False)
        denied(other.until(view=view, base=0))
        print('PASS paused controller frame, observer baseline redacted')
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
            denied(event)
            if event.get('control'):
                current = event['claim']
                assert current > claim
                break
        owner.until(kind='state', view=view, control=False)
        for _ in range(4):
            owner.command('audioAck', view)
        for _ in range(4):
            packet = other.until(kind='audio', view=view)
            assert packet['claim'] == current and packet['layer'] == layer
            assert packet['ticks'] > ticks and packet['pcm']
            ticks = packet['ticks']
        # Observe continued motion with the new owner's PCM window full.
        for _ in range(2):
            while True:
                event = other.until(view=view)
                assert event.get('kind') != 'audio'
                if event.get('video') == layer and event.get('assets'):
                    break
        owner.command('reset', view)
        while True:
            event = owner.until(view=view)
            denied(event)
            if event.get('base') == 0:
                break
        print('PASS observer deltas redacted, takeover reauthorized, old owner redacted')
        other.command('reset', view)
        frame = other.until(view=view, base=0)
        assert frame['video'] == layer
        click(other, view, current, frame['commit'], 384, 253)
        while True:
            event = other.until(view=view)
            if event.get('base') == 0 and 'video' not in event:
                denied(event)
                break
        # A late credit must not revive PCM. Keep the other three withheld.
        other.command('audioAck', view)
        other.command('reset', view)
        while True:
            event = other.until(view=view)
            denied(event)
            if event.get('base') == 0:
                break
        print('PASS source removal cleared scene and PCM across reset')
        other.command('destroySession', view)
        owner.destroyed()
        other.destroyed()
        print('PASS destroy after late credit with three still withheld')


if __name__ == '__main__':
    check(*sys.argv[1:])

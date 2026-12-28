#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Live segments.html probe: segments_test.py HOST BUILD_ID URL."""

import base64
from contextlib import ExitStack
import sys
import uuid

from frame_input_test import click
from lifecycle_test import Peer
from media_test import denied


def retired(peer, view, old):
    while True:
        event = peer.until(view=view)
        assert event.get('video', old) == old
        if event.get('base') == 0 and 'video' not in event:
            denied(event)
            return


def video(peer, view, old=None):
    while True:
        event = peer.until(view=view)
        if not event.get('video'):
            denied(event)
            continue
        assert event['video'] != old and event['base'] == 0
        assert any(asset[0] in ('image', 'video-zlib')
                   for asset in event['assets'].values())
        return event


def check(host, build, url):
    with ExitStack() as stack:
        owner, other = (Peer(stack, host, build) for _ in range(2))
        name = 'segments-' + uuid.uuid4().hex
        owner.exchange('create\t' + name, 'created')
        owner.select(name)
        state = owner.until(kind='state', control=True)
        view, claim = state['view'], state['claim']
        owner.command('navigate', view, claim=claim, url=url)

        frame = video(owner, view)
        first = frame['video']
        other.select(name)
        other.until(kind='state', view=view, control=False)
        denied(other.until(view=view, base=0))
        click(owner, view, claim, frame['commit'], 80, 254)
        print('PASS paused batch, observer redaction', first)
        ticks = 0
        crossed = False
        packets = 0
        while not crossed or packets < 4:
            event = owner.until(view=view)
            crossed |= event.get('title', '').startswith('init+0+1 at 0 s frame 1.')
            if event.get('kind') == 'audio':
                assert event['claim'] == claim and event['layer'] == first
                assert event['ticks'] > ticks
                ticks = event['ticks']
                assert any(base64.b64decode(event['pcm'], validate=True))
                packets += 1
                assert packets <= 4
            assert event.get('video', first) == first
        owner.command('reset', view)
        frame = owner.until(view=view, base=0)
        assert frame['video'] == first
        click(owner, view, claim, frame['commit'], 190, 254)
        retired(owner, view, first)
        replacement = video(owner, view, first)
        layer = replacement['video']
        print('PASS unit crossing, withheld PCM credit, reset and replacement', layer)
        for _ in range(packets):
            owner.command('audioAck', view)
        other.command('takeover', view)
        while True:
            event = other.until(view=view)
            denied(event)
            if event.get('control'):
                current = event['claim']
                assert current > claim
                break
        owner.until(kind='state', view=view, control=False)
        owner.command('reset', view)
        while True:
            event = owner.until(view=view)
            denied(event)
            if event.get('base') == 0:
                break
        other.command('reset', view)
        frame = other.until(view=view, base=0)
        assert frame['video'] == layer
        click(other, view, current, frame['commit'], 80, 254)
        packet = other.until(kind='audio', view=view)
        assert packet['claim'] == current and packet['layer'] == layer
        assert packet['ticks'] > ticks and any(base64.b64decode(packet['pcm'], validate=True))
        print('PASS new claim, layer and PCM after replacement')
        other.command('reset', view)
        frame = other.until(view=view, base=0)
        click(other, view, current, frame['commit'], 300, 254)
        retired(other, view, layer)
        other.command('reset', view)
        while True:
            event = other.until(view=view)
            denied(event)
            if event.get('base') == 0:
                break
        other.command('destroySession', view)
        owner.destroyed()
        other.destroyed()
        print('PASS Stop, reset and destroy under pressure')


if __name__ == '__main__':
    check(*sys.argv[1:])

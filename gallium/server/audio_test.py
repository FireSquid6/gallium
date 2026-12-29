#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Live audio.html probe: audio_test.py HOST BUILD_ID HTTPS_AUDIO_URL."""

import base64
import sys
import uuid
from contextlib import ExitStack

from frame_input_test import click, expect
from lifecycle_test import Peer


def denied(event):
    assert 'audioPlayer' not in event and event.get('kind') != 'audio'
    assert 'video' not in event and 'layer' not in event


def baseline(peer, view):
    peer.command('reset', view)
    return peer.until(view=view, base=0)


def start(owner, url):
    name = 'audio-' + uuid.uuid4().hex
    owner.exchange('create\t' + name, 'created')
    owner.select(name)
    state = owner.until(kind='state', control=True)
    view, claim = state['view'], state['claim']
    owner.command('navigate', view, claim=claim, url=url)
    return name, view, claim


def check(host, build, url):
    with ExitStack() as stack:
        owner, other = (Peer(stack, host, build) for _ in range(2))
        name, view, claim = start(owner, url)
        expect(owner, view, 'loadeddata')
        frame = baseline(owner, view)
        denied(frame)
        click(owner, view, claim, frame['commit'], 80, 50)
        while True:
            frame = owner.until(view=view)
            assert 'video' not in frame and frame.get('kind') != 'audio'
            if 'audioPlayer' in frame:
                break
        player = frame['audioPlayer']
        assert player >= 0
        assert all(asset[0] not in ('image', 'video-zlib', 'pending', 'static')
                   for asset in frame['assets'].values())
        ticks = 0
        for _ in range(4):
            packet = owner.until(kind='audio', view=view)
            assert packet['player'] == player and 'layer' not in packet
            assert packet['claim'] == claim and packet['ticks'] > ticks
            ticks = packet['ticks']
            data = base64.b64decode(packet['pcm'], validate=True)
            assert 0 < len(data) <= 19200 and len(data) % 4 == 0 and any(data)
        other.select(name)
        other.until(kind='state', view=view, control=False)
        denied(other.until(view=view, base=0))
        click(owner, view, claim, frame['commit'], 480, 50)
        credits = 4
        while True:
            event = owner.until(view=view)
            if event.get('kind') == 'audio':
                assert not event['pcm'] and event['player'] == player
                credits += 1
                break
            if event.get('base') == 0 and 'audioPlayer' not in event:
                break
        for _ in range(credits):
            owner.command('audioAck', view)
        frame = baseline(owner, view)
        click(owner, view, claim, frame['commit'], 480, 50)
        for _ in range(4):
            packet = owner.until(kind='audio', view=view)
            assert packet['player'] == player and packet['pcm']
            ticks = packet['ticks']
        print('PASS sole audio player, 4 bounded packets, mute stop/reset under withheld credit', credits)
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
        click(owner, view, claim, frame['commit'], 380, 50)  # stale Stop
        owner.command('reset', view)
        while True:
            event = owner.until(view=view)
            denied(event)
            if event.get('base') == 0:
                break
        packet = other.until(kind='audio', view=view)
        assert packet['player'] == player and packet['claim'] == current
        assert packet['ticks'] > ticks and packet['pcm']
        print('PASS observer/former owner redacted, takeover, stale Stop rejected')
        frame = baseline(other, view)
        click(other, view, current, frame['commit'], 580, 50)
        expect(other, view, 'second playing')
        denied(baseline(other, view))
        while True:
            event = other.until(view=view)
            denied(event)
            if event.get('title') == 'second ended':
                break
        print('PASS two real audio candidates deny both')
        other.command('destroySession', view)
        owner.destroyed()
        other.destroyed()

    for case in ('absent', 'missing', 'wrong', 'credentials', 'redirect', 'split', 'mime'):
        with ExitStack() as stack:
            owner = Peer(stack, host, build)
            _, view, claim = start(owner, f'{url}?direct={case}&once')
            started = False
            while True:
                event = owner.until(view=view)
                denied(event)
                title = event.get('title', '')
                if not started and title.startswith('loadeddata'):
                    started = True
                    frame = baseline(owner, view)
                    denied(frame)
                    click(owner, view, claim, frame['commit'], 80, 50)
                if title == 'ended' or title.startswith('error'):
                    break
            denied(baseline(owner, view))
            owner.command('destroySession', view)
            owner.destroyed()
            print('PASS denied', case, title)


if __name__ == '__main__':
    check(*sys.argv[1:])

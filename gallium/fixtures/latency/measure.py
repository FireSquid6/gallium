"""Measure displayed responses in an existing, dedicated adm workspace."""

import argparse
import json
import math
from pathlib import Path
import socket
import subprocess
from time import monotonic_ns

from PIL import Image


TIMEOUT = 30
TEAL = (22, 182, 172)
AMBER = (255, 180, 53)
BACKGROUND = (16, 34, 56)
# Page-relative CSS pixels at scale 1; scroll edges avoid text and pointer.
PROBES = {'top': (48, 32), 'bottom': (48, 95), 'step': (416, 144),
          'field': (336, 196), 'grid': (488, 40)}


def percentiles(values):
    ordered = sorted(values)
    return {f'p{p}': round(ordered[math.ceil(len(values) * p / 100) - 1], 3)
            for p in (50, 95)}


def run(args, connection):
    replies = connection.makefile('rb')
    screenshot = args.directory.resolve() / 'last.png'
    samples = []
    captures = []

    def rpc(method, **params):
        request = dict(jsonrpc='2.0', id=1, method=method, params=params)
        connection.sendall(json.dumps(request).encode() + b'\n')
        reply = json.loads(replies.readline())
        if 'error' in reply:
            raise RuntimeError(reply['error'])

    def wait(description, matches):
        deadline = monotonic_ns() + TIMEOUT * 10**9
        while monotonic_ns() < deadline:
            start = monotonic_ns()
            rpc('session.screenshot', path=str(screenshot))
            with Image.open(screenshot) as image:
                state = {name: image.getpixel((args.x + x, args.y + y))[:3]
                         for name, (x, y) in PROBES.items()}
            end = monotonic_ns()
            captures.append((end - start) / 1e6)
            if matches(state):
                return end, state
        raise TimeoutError(f'Waiting for {description}; last {state}; inspect {screenshot}')

    def click(y):
        rpc('input.click', x=args.x + 160, y=args.y + y, button='left')

    def measure(kind, number, inject, matches, grid_before=None):
        before = len(captures)
        start = monotonic_ns()
        inject()
        injected = monotonic_ns()
        end, state = wait(f'{kind} {number}', matches)
        sample = dict(kind=kind, number=number, start_ns=start, visible_by_ns=end,
                      upper_ms=(end - start) / 1e6, injection_ms=(injected - start) / 1e6,
                      polls=len(captures) - before, final_capture_ms=captures[-1],
                      grid_before=grid_before, **state)
        samples.append(sample)
        print(json.dumps(sample), flush=True)
        return state

    def save(name):
        screenshot.with_name(name + '.png').write_bytes(screenshot.read_bytes())

    wait('fresh fixture', lambda state: state['top'] == state['bottom'] == TEAL and
         (args.warm or (state['step'] == (0, 96, 224) and state['grid'] == BACKGROUND)))
    save('ready')
    rpc('input.move', x=args.x + 160, y=args.y + 64)
    for number in range(1, args.count + 1):
        down = number % 2
        edge, color = ('bottom', AMBER) if down else ('top', TEAL)
        measure('scroll', number, lambda: rpc('input.scroll', dx=0, dy=120 if down else -120),
                lambda state: state[edge] == color)
        wait('scroll endpoint', lambda state: state['top'] == state['bottom'] == color)
        if args.warm and number == 1:
            save('down')
    save('scroll')
    if args.warm:
        return summarize(args.count, samples, captures, ('scroll',))

    def change():
        click(144)

    def type_letter():
        rpc('input.key', chord='a')

    step = 0
    for kind in ('click', 'typing', 'burst'):
        inject = change if kind == 'click' else type_letter
        if kind != 'click':
            click(224 if kind == 'typing' else 304)
            wait('field focus', lambda state: state['field'] == AMBER)
        if kind == 'burst':
            _, frame = wait('grid', lambda state: state['grid'] != BACKGROUND)
            grid = frame['grid']
        for number in range(1, args.count + 1):
            if kind == 'burst':
                _, frame = wait('independent repaint', lambda state: state['grid'] != grid
                                and state['grid'] != BACKGROUND and state['field'] == AMBER)
            step += 1
            expected = (step * 97 % 256, 96, 224)
            state = measure(kind, number, inject, lambda state: state['step'] == expected,
                            frame['grid'] if kind == 'burst' else None)
            grid = state['grid']
        save(kind)
    click(304)
    wait('updates stopped', lambda state: state['grid'] == BACKGROUND)

    summarize(args.count, samples, captures, ('scroll', 'click', 'typing', 'burst'))


def summarize(count, samples, captures, kinds):
    summary = {'capture_ms': percentiles(captures)}
    for kind in kinds:
        group = [sample for sample in samples if sample['kind'] == kind]
        summary[kind] = {key: percentiles([sample[key] for sample in group])
                         for key in ('upper_ms', 'injection_ms', 'final_capture_ms', 'polls')}
    print(json.dumps(dict(count_each=count, summary=summary)))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('session')
    parser.add_argument('directory', type=Path, help='new evidence directory')
    parser.add_argument('x', type=int, help='page origin X')
    parser.add_argument('y', type=int, help='page origin Y')
    parser.add_argument('--count', type=int, default=40)
    parser.add_argument('--warm', action='store_true', help='warm.html root wheel only')
    args = parser.parse_args()
    if args.count < 1:
        parser.error('count must be positive')
    args.directory.mkdir(mode=0o700)
    endpoint = json.loads(subprocess.check_output(['adm', 'control', args.session], timeout=TIMEOUT))
    with socket.socket(socket.AF_UNIX) as connection:
        connection.settimeout(TIMEOUT)
        connection.connect(endpoint['socket'])
        run(args, connection)

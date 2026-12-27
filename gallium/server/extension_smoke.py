#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Linux-only local native extension smoke. No live socket, SSH or desktop."""

import argparse
import contextlib
import hashlib
import http.server
import itertools
import json
import os
from pathlib import Path
import shutil
import signal
import socket
import subprocess
import tempfile
import threading


MATCH = 'gallium-extension.localhost'
OTHER = '127.0.0.1'
FIXTURE = Path(__file__).resolve().parents[1] / 'fixtures/extension'


class Page(http.server.BaseHTTPRequestHandler):
    documents = itertools.count(1)

    def do_GET(self):
        # Observe the DOM, not extension bindings. A new serial distinguishes a
        # real reload from queued state and previously presented documents.
        child = f'http://{MATCH}:{self.server.server_port}'
        serial = next(self.documents)
        if self.path == '/parent':
            body = f'''<script>
              onmessage = event => {{
                if (event.origin === '{child}' && event.source === frames[0])
                  document.title = '{serial}:' + event.data;
              }};
            </script><iframe src="{child}/frame"></iframe>'''
        else:
            body = f'''<h1>Document {serial}</h1><script>
              onload = () => {{
                const value = document.querySelector('p')?.textContent || 'absent';
                const leaked = typeof marker !== 'undefined' || window.chrome?.runtime?.id;
                const result = leaked ? 'world leak' : value;
                if (parent === window) document.title = '{serial}:' + result;
                else parent.postMessage(result, 'http://{OTHER}:{self.server.server_port}');
              }};
            </script>'''
        data = ('<!doctype html><title>Loading</title>' + body).encode()
        self.send_response(200)
        self.send_header('Content-Type', 'text/html')
        self.send_header('Cache-Control', 'no-store')
        self.send_header('Content-Length', str(len(data)))
        self.end_headers()
        self.wfile.write(data)


def send(peer, data, width=2):
    body = data.encode()
    peer.sendall(len(body).to_bytes(width, 'big') + body)


def receive(stream, width=2):
    size = int.from_bytes(stream.read(width), 'big')
    assert 0 < size <= 2097152, 'invalid packet or disconnected server'
    data = stream.read(size)
    assert len(data) == size
    return data.decode()


def read_until(stream, accept):
    while True:
        assert receive(stream) == 'snapshot'
        message = json.loads(receive(stream, 4))
        if accept(message):
            return message


def navigate(peer, build, port, visits):
    with peer.makefile('rb') as stream:
        hello = f'gallium/12\t{build}'
        send(peer, 'hello\t' + hello)
        assert receive(stream) == 'ready\t' + hello
        send(peer, 'create\tNative')
        assert receive(stream) == 'created'
        send(peer, 'select\tNative')
        assert receive(stream).startswith('selected\t')
        state = read_until(stream, lambda item: item.get('kind') == 'state' and item['control'])
        send(peer, json.dumps(dict(op='resize', width=900, height=500,
                                   view=state['view'], claim=state['claim'])), 4)
        for host, path, expected in visits:
            url = f'http://{host}:{port}/{path}'
            command = {'view': state['view'], 'claim': state['claim']}
            if state['url'] == url:
                command['op'] = 'reload'
            else:
                command.update(op='navigate', url=url)
            send(peer, json.dumps(command), 4)
            previous = state['title']
            state = read_until(stream, lambda item: item.get('kind') == 'state' and
                               item['url'] == url and
                               item['title'] != previous and
                               item['title'].partition(':')[0].isdigit())
            print(command['op'], url, state['title'], flush=True)
            assert state['title'].partition(':')[2] == expected
            if command['op'] == 'reload':
                send(peer, json.dumps(dict(op='reset', view=state['view'])), 4)
                frame = read_until(stream, lambda item: item.get('base') == 0 and
                                   item.get('layers') and item.get('assets'))
                assert frame['view'] == state['view']
                print('warm baseline', frame['commit'], flush=True)


@contextlib.contextmanager
def server(binary, root, enabled, reject=False):
    runtime = root / 'runtime'
    sandbox_runtime = f'/run/user/{os.getuid()}'
    endpoint = runtime / 'gallium/server.sock'
    notify = runtime / 'ready'
    # Mask the live runtime directory; never remove a desktop socket.
    command = ['bwrap', '--die-with-parent', '--unshare-pid', '--ro-bind', '/', '/',
               '--proc', '/proc', '--dev', '/dev', '--tmpfs', '/tmp',
               '--bind', root, root, '--bind', runtime, sandbox_runtime,
               '--chdir', root, '--clearenv', '--setenv', 'HOME', root,
               '--setenv', 'PATH', '/usr/bin:/bin', '--setenv', 'NOTIFY_SOCKET',
               sandbox_runtime + '/ready', binary, f'--user-data-dir={root}/profile',
               '--enable-logging=stderr', '--log-level=0']
    if enabled:
        command.append('--gallium-development-extension')
    with socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as ready:
        ready.bind(str(notify))
        unloaded = threading.Event()
        disabled = threading.Event()
        process = subprocess.Popen(command, stderr=subprocess.PIPE, text=True,
                                   start_new_session=True, umask=0o077)

        def monitor():
            for line in process.stderr:
                print(line, end='')
                if 'Gallium extension unloaded; disable write completed:' in line:
                    disabled.set()
                    unloaded.set()
            with contextlib.suppress(OSError):
                ready.sendto(b'exit', str(notify))
            unloaded.set()

        logs = threading.Thread(target=monitor)
        logs.start()
        try:
            message = ready.recv(32)
            if reject:
                assert message == b'exit' and process.wait() == 1 and not endpoint.exists()
                yield None
                return
            assert message == b'READY=1', 'server exited before readiness'
            with socket.socket(socket.AF_UNIX) as peer:
                peer.connect(str(endpoint))
                yield peer, unloaded
                if unloaded.is_set():
                    assert disabled.is_set(), 'server exited without committing disable'
        finally:
            if process.poll() is None:
                with contextlib.suppress(ProcessLookupError):
                    os.killpg(process.pid, signal.SIGTERM)
            process.wait()
            logs.join()
            process.stderr.close()
            notify.unlink()
            endpoint.unlink(missing_ok=True)


def smoke(binary, build, root, port):
    (root / 'runtime').mkdir(mode=0o700)
    (root / 'runtime/gallium').mkdir(mode=0o700)
    profile = root / 'profile/Default'
    profile.mkdir(mode=0o700, parents=True)
    snapshot = profile / 'GalliumDevelopmentExtension'
    snapshot.mkdir()
    for name in ['manifest.json', 'marker.js']:
        shutil.copyfile(FIXTURE / name, snapshot / name)
        (snapshot / name).chmod(0o400)
    snapshot.chmod(0o500)
    digest = hashlib.sha256(os.fsencode(snapshot)).hexdigest()[:32]
    marker = 'Gallium extension: ' + ''.join(chr(97 + int(c, 16)) for c in digest)
    disable = profile / 'DisableGalliumExtension'

    def visits(unloaded):
        yield MATCH, '', marker
        yield MATCH, '', marker
        yield OTHER, '', 'absent'
        yield OTHER, 'parent', 'absent'
        yield MATCH, '', marker
        disable.touch()
        unloaded.wait()
        yield MATCH, '', 'absent'
        yield OTHER, '', 'absent'
        yield MATCH, '', 'absent'

    try:
        with server(binary, root, False) as (peer, _):
            navigate(peer, build, port, [(MATCH, '', 'absent')])
        with server(binary, root, True) as (peer, unloaded):
            navigate(peer, build, port, visits(unloaded))
        disable.unlink()
        prefs = profile / 'GalliumExtensionPreferences'
        saved = prefs.read_bytes()
        prefs.write_bytes(b'{')
        with server(binary, root, True, reject=True):
            assert prefs.read_bytes() == b'{'
        prefs.write_bytes(saved)
        with server(binary, root, True) as (peer, _):
            navigate(peer, build, port, [(MATCH, '', 'absent')])
    finally:
        snapshot.chmod(0o700)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('binary', type=Path)
    parser.add_argument('build_id')
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as temp, http.server.ThreadingHTTPServer(
            (OTHER, 0), Page) as httpd:
        threading.Thread(target=httpd.serve_forever, daemon=True).start()
        try:
            smoke(args.binary.resolve(), args.build_id, Path(temp).resolve(), httpd.server_port)
        finally:
            httpd.shutdown()
    print('PASS: native development extension (local wire only)')

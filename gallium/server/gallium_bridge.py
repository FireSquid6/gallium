#!/usr/bin/python3 -I
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Fixed SSH command: connect to an existing per-user Gallium socket."""

import contextlib
import os
import socket
import stat
import sys
import threading
from pathlib import Path

MISSING = 42


def check_private(path, kind):
    info = path.lstat()
    if (not kind(info.st_mode) or info.st_uid != os.getuid()
            or info.st_mode & 0o077):
        raise PermissionError(f'unsafe Gallium endpoint: {path}')


def relay(peer):
    # A blocked stdin must not keep SSH alive after the server disconnects.
    errors = []

    def upload():
        try:
            while chunk := os.read(0, 65536):
                peer.sendall(chunk)
            peer.shutdown(socket.SHUT_WR)
        except OSError as error:
            errors.append(error)
            with contextlib.suppress(OSError):  # Peer may already have closed.
                peer.shutdown(socket.SHUT_RDWR)

    threading.Thread(target=upload, daemon=True).start()
    while chunk := peer.recv(65536):
        remaining = memoryview(chunk)
        while remaining:
            remaining = remaining[os.write(1, remaining):]
    if errors:
        raise errors[0]


def main(runtime):
    if len(sys.argv) != 1 or os.isatty(0) or os.isatty(1):
        print('Run gallium_bridge via ssh -T without arguments', file=sys.stderr)
        return 1

    directory = runtime / 'gallium'
    endpoint = directory / 'server.sock'
    try:
        with socket.socket(socket.AF_UNIX) as peer:
            try:
                check_private(runtime, stat.S_ISDIR)
                check_private(directory, stat.S_ISDIR)
                check_private(endpoint, stat.S_ISSOCK)
                peer.connect(str(endpoint))
            except (FileNotFoundError, ConnectionRefusedError):
                print('Gallium is not running: systemctl --user start gallium.service',
                      file=sys.stderr)
                return MISSING
            relay(peer)
    except OSError as error:
        print(f'gallium_bridge: {error}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main(Path('/run/user') / str(os.getuid())))

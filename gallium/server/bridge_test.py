# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import os
import select
import socket
import subprocess
import sys
import tempfile
import unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

BRIDGE = Path(__file__).with_name('gallium_bridge.py')
# Inject a disposable runtime only in the test interpreter, not via SSH.
RUN = '''
import runpy, sys
from pathlib import Path
main = runpy.run_path(sys.argv.pop(1))['main']
sys.exit(main(Path(sys.argv.pop(1))))
'''


class BridgeTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.runtime = Path(temp.name)
        self.directory = self.runtime / 'gallium'
        self.endpoint = self.directory / 'server.sock'
        self.command = [sys.executable, '-I', '-c', RUN, BRIDGE, self.runtime]

    def check_failure(self, status, *args, stdin=subprocess.DEVNULL):
        result = subprocess.run(self.command + list(args), stdin=stdin,
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self.assertEqual(status, result.returncode, result.stderr)
        self.assertEqual(b'', result.stdout)
        self.assertEqual(status == 42, b'systemctl --user start' in result.stderr)

    def test_missing_and_stale(self):
        self.check_failure(42)
        self.assertFalse(self.directory.exists())
        self.directory.mkdir(0o700)
        with socket.socket(socket.AF_UNIX) as listener:
            listener.bind(str(self.endpoint))
            self.endpoint.chmod(0o600)
        self.check_failure(42)
        self.assertTrue(self.endpoint.is_socket())

    def test_unsafe_endpoints_are_not_missing(self):
        self.directory.symlink_to(self.runtime)
        self.check_failure(1)
        self.directory.unlink()
        self.directory.mkdir()
        self.directory.chmod(0o755)
        self.check_failure(1)
        self.directory.chmod(0o700)
        self.endpoint.touch(0o600)
        self.check_failure(1)
        self.endpoint.unlink()
        with socket.socket(socket.AF_UNIX) as listener:
            listener.bind(str(self.endpoint))
            self.endpoint.chmod(0o666)
            self.check_failure(1)

    def test_reject_arguments_and_pty(self):
        self.check_failure(1, 'start')
        master, slave = os.openpty()
        self.addCleanup(os.close, master)
        self.addCleanup(os.close, slave)
        self.check_failure(1, stdin=slave)

    def connect(self):
        self.directory.mkdir(0o700)
        with socket.socket(socket.AF_UNIX) as listener:
            listener.bind(str(self.endpoint))
            self.endpoint.chmod(0o600)
            listener.listen()
            process = subprocess.Popen(self.command, stdin=subprocess.PIPE,
                                       stdout=subprocess.PIPE, stderr=subprocess.PIPE)
            self.addCleanup(process.__exit__, None, None, None)
            self.addCleanup(process.kill)
            readable, _, _ = select.select([listener, process.stdout], [], [])
            if listener not in readable:
                self.fail(process.communicate())
            peer, _ = listener.accept()
            return process, peer

    def test_binary_and_half_close(self):
        process, peer = self.connect()
        payload = bytes(range(256)) * 513
        with ThreadPoolExecutor(1) as executor, peer:
            result = executor.submit(process.communicate, payload)
            with peer.makefile('rb') as incoming:
                self.assertEqual(payload, incoming.read())
            peer.sendall(payload[::-1])
        output, errors = result.result()
        self.assertEqual(payload[::-1], output)
        self.assertEqual(0, process.returncode, errors)

    def test_server_eof(self):
        process, peer = self.connect()
        peer.close()
        self.assertEqual(0, process.wait(), process.stderr.read())


if __name__ == '__main__':
    unittest.main()

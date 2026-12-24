"""Stage in a private directory; run once without arguments, then with a step."""

import json
import os
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import secrets
import socket
import sys
from threading import Condition, Thread

ADDRESS = ('127.0.0.1', 38762)
HOST = '127.0.0.1:38762'
SOCKET = 'control.sock'
STEPS = ('ready paint transform clip opacity scroll add reuse remove animate '
         'burst unsupported restore').split()
FILES = {'/': ('index.html', 'text/html'),
         '/signal.png': ('signal.png', 'image/png'),
         '/second.png': ('second.png', 'image/png'),
         '/tinos-bold.ttf': ('tinos-bold.ttf', 'font/ttf')}

# One command in flight. A late response must not complete a subsequent step.
changed = Condition()
pending = None
result = None


class Fixture(BaseHTTPRequestHandler):
    timeout = 10

    def reply(self, body, mime='application/json'):
        self.send_response(200)
        self.send_header('Content-Type', mime)
        self.send_header('Content-Length', str(len(body)))
        cache = 'private, max-age=3600' if mime == 'image/png' else 'no-store'
        self.send_header('Cache-Control', cache)
        self.send_header('X-Frame-Options', 'DENY')
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.headers.get('Host') != HOST or self.path not in FILES:
            return self.send_error(404)
        name, mime = FILES[self.path]
        self.reply(Path(name).read_bytes(), mime)

    def do_POST(self):
        global result
        if (self.headers.get('Host') != HOST or
                self.headers.get('Origin') != 'http://' + HOST or
                self.headers.get('X-Fixture') != 'm3'):
            return self.send_error(403)
        with changed:
            if self.path == '/next':
                changed.wait_for(lambda: pending and result is None, timeout=20)
                message = pending if result is None else None
            elif pending and result is None and self.path in (
                    '/ok/' + pending['id'], '/failed/' + pending['id']):
                result = self.path.split('/')[1]
                changed.notify_all()
                message = None
            else:
                message = False
        if message is False:
            return self.send_error(404)
        self.reply(json.dumps(message).encode())


def apply(step):
    global pending, result
    if step not in STEPS:
        return 'unknown command'
    with changed:
        pending = {'step': step, 'id': secrets.token_hex(16)}
        result = None
        changed.notify_all()
        changed.wait_for(lambda: result is not None, timeout=120)
        pending = None
        return f'{result or "timeout"} {step}'


def serve():
    if Path.cwd().stat().st_mode & 0o077:
        sys.exit('Stage in a private directory (mode 0700)')
    for name, _ in FILES.values():
        if not Path(name).is_file():
            sys.exit('Missing ' + name)
    os.umask(0o077)
    with ThreadingHTTPServer(ADDRESS, Fixture) as http, socket.socket(socket.AF_UNIX) as control:
        path = Path(SOCKET)
        if path.is_socket():
            path.unlink()  # Previous server was killed; we hold the TCP port now.
        control.bind(SOCKET)
        control.listen(1)
        Thread(target=http.serve_forever, daemon=True).start()
        print(f'listening http://{HOST}/', flush=True)
        try:
            while True:
                client, _ = control.accept()
                with client:
                    client.settimeout(5)
                    try:
                        step = client.recv(32, socket.MSG_WAITALL).decode('ascii', 'replace')
                        client.sendall(apply(step).encode())
                    except (TimeoutError, ConnectionError) as error:
                        print(error, file=sys.stderr)
        finally:
            path.unlink()


def command(step):
    if step not in STEPS:
        sys.exit('Expected one of: ' + ' '.join(STEPS))
    with socket.socket(socket.AF_UNIX) as client:
        client.settimeout(125)
        client.connect(SOCKET)
        client.sendall(step.encode())
        client.shutdown(socket.SHUT_WR)
        response = client.recv(64, socket.MSG_WAITALL).decode()
        if response != 'ok ' + step:
            sys.exit(response or 'server disconnected')
        print(response)


if __name__ == '__main__':
    os.chdir(Path(__file__).resolve().parent)
    if len(sys.argv) == 1:
        serve()
    elif len(sys.argv) == 2:
        command(sys.argv[1])
    else:
        sys.exit('usage: python3 serve.py [step]')

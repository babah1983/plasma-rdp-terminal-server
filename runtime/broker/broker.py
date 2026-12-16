#!/usr/bin/env python3
"""PAM front controller and single-use RDP router. No password storage.
Only root's auth-front can ask to start an enrolled user's session.
"""
import asyncio
from contextlib import suppress
import json
import logging
import os
from pathlib import Path
import pwd
import grp
import secrets
import socket
import struct
import time
from rdp_transport import read_request, copy_stream

CONTROL = '/run/plasma-rdp-broker/control.sock'
VERIFY = '/run/plasma-rdp-broker-verify/verify.sock'
REGISTRY = Path('/var/lib/plasma-rdp-broker/sessions.json')
PORTS = range(3391, 3411)


def enrolled(name):
    if not name or len(name) > 32 or not all(c in 'abcdefghijklmnopqrstuvwxyz0123456789_-' for c in name):
        raise ValueError('Invalid account name')
    user = pwd.getpwnam(name)
    allowed = grp.getgrnam('plasma-rdp-users').gr_gid
    render = grp.getgrnam('plasma-rdp-render').gr_gid
    groups = os.getgrouplist(name, user.pw_gid)
    if user.pw_uid < 1000 or allowed not in groups or render not in groups:
        raise ValueError('Account not enrolled')
    if user.pw_shell in ('/bin/false', '/sbin/nologin', '/usr/sbin/nologin'):
        raise ValueError('Account shell disabled')
    return user


def established_uid(port, client_port, path='/proc/net/tcp'):
    # Exact established four-tuple, not a racy check of the listening socket.
    local = f'0100007F:{port:04X}'
    remote = f'0100007F:{client_port:04X}'
    for line in Path(path).read_text().splitlines()[1:]:
        fields = line.split()
        if fields[1:4] == [local, remote, '01']:
            return int(fields[7])
    return None


async def close_writer(writer):
    with suppress(OSError):
        await writer.wait_closed()


async def command(*args):
    process = await asyncio.create_subprocess_exec(*args, stdout=asyncio.subprocess.DEVNULL,
                                                  stderr=asyncio.subprocess.PIPE)
    try:
        _, error = await asyncio.wait_for(process.communicate(), 25)
    except BaseException:
        process.kill()
        await process.wait()
        raise
    if process.returncode:
        raise RuntimeError(f'{args[0]} failed: {error.decode(errors="replace")[:200]}')


class Broker:
    def __init__(self):
        self.routes = {}
        self.credentials = {}
        self.auth_peers = 0
        self.locks = {}
        self.peers = 0
        self.sessions = json.loads(REGISTRY.read_text()) if REGISTRY.exists() else {}
        ports = [int(x['port']) for x in self.sessions.values()]
        if len(set(ports)) != len(ports) or any(p not in PORTS for p in ports):
            raise ValueError('Invalid persistent session registry')

    def allocate(self, user):
        entry = self.sessions.get(user.pw_name)
        if entry:
            if entry['uid'] != user.pw_uid:
                raise ValueError('Account UID changed; administrator must reconcile registry')
            return int(entry['port'])
        used = {x['port'] for x in self.sessions.values()}
        port = next((p for p in PORTS if p not in used), None)
        if port is None:
            raise ValueError('Session limit reached')
        self.sessions[user.pw_name] = {'uid': user.pw_uid, 'port': port}
        tmp = REGISTRY.with_suffix('.tmp')
        tmp.write_text(json.dumps(self.sessions, indent=2) + '\n')
        tmp.replace(REGISTRY)
        return port

    async def verified_connection(self, port, uid):
        reader, writer = await asyncio.open_connection('127.0.0.1', port)
        client_port = writer.get_extra_info('sockname')[1]
        actual = None
        for _ in range(10):
            actual = established_uid(port, client_port)
            if actual is not None:
                break
            await asyncio.sleep(.01)
        if actual != uid:
            writer.close()
            await close_writer(writer)
            raise ValueError('Backend socket UID mismatch')
        return reader, writer

    async def ensure_session(self, name):
        user = enrolled(name)
        lock = self.locks.setdefault(user.pw_uid, asyncio.Lock())
        async with lock:
            port = self.allocate(user)
            await command('/usr/sbin/runuser', '-u', name, '--',
                          '/usr/local/libexec/plasma-rdp-user-setup', str(port))
            await command('/usr/bin/systemctl', 'start', f'plasma-rdp-session@{name}.service')
            deadline = time.monotonic() + 30
            while True:
                try:
                    _, writer = await self.verified_connection(port, user.pw_uid)
                    writer.close()
                    await close_writer(writer)
                    break
                except (OSError, ValueError):
                    if time.monotonic() > deadline:
                        raise TimeoutError('User RDP backend not ready')
                    await asyncio.sleep(.25)
            return port, user.pw_uid

    async def issue(self, reader, writer):
        try:
            peer = writer.get_extra_info('socket')
            _, uid, _ = struct.unpack('3i', peer.getsockopt(socket.SOL_SOCKET, socket.SO_PEERCRED, 12))
            if uid != 0:
                raise ValueError('Untrusted control peer')
            data = await asyncio.wait_for(reader.readline(), 2)
            if not data.endswith(b'\n') or len(data) > 34:
                raise ValueError('Invalid control request')
            name = data[:-1].decode('ascii')
            port, uid = await asyncio.wait_for(self.ensure_session(name), 40)
            now = time.monotonic()
            self.routes = {k: v for k, v in self.routes.items() if v[2] > now}
            if len(self.routes) >= 128:
                raise ValueError('Route limit reached')
            token = secrets.token_hex(16).encode('ascii')
            self.routes[token] = (port, uid, now + 45)
            self.credentials = {k: v for k, v in self.credentials.items() if v[1] > now}
            if len(self.credentials) >= 128:
                raise ValueError('Credential limit reached')
            credential = secrets.token_hex(32).encode('ascii')
            self.credentials[credential] = (uid, now + 45)
            # Routing cookie is exposed before TLS on reconnect. It is NOT an
            # authentication credential: an independent secret travels in TLS.
            writer.write(b'Cookie: msts=' + token + b'\r\n' + credential + b'\n')
            await writer.drain()
            logging.info('Authenticated session ready uid=%d port=%d', uid, port)
        except (OSError, ValueError, KeyError, RuntimeError, TimeoutError) as error:
            logging.warning('Session request denied: %s', error)
        finally:
            writer.close()
            await close_writer(writer)

    def redeem(self, credential, uid):
        entry = self.credentials.get(credential)
        if entry is None:
            return False
        if entry[1] <= time.monotonic():
            self.credentials.pop(credential, None)
            return False
        if entry[0] != uid:
            return False
        self.credentials.pop(credential)
        return True

    async def verify(self, reader, writer):
        if self.auth_peers >= 32:
            writer.close()
            return
        self.auth_peers += 1
        try:
            peer = writer.get_extra_info('socket')
            _, uid, _ = struct.unpack('3i', peer.getsockopt(socket.SOL_SOCKET, socket.SO_PEERCRED, 12))
            enrolled(pwd.getpwuid(uid).pw_name)
            data = await asyncio.wait_for(reader.readline(), 2)
            valid = len(data) == 65 and data.endswith(b'\n') and self.redeem(data[:-1], uid)
            writer.write(b'OK\n' if valid else b'DENIED\n')
            await writer.drain()
        except (OSError, ValueError, KeyError, TimeoutError):
            pass
        finally:
            writer.close()
            await close_writer(writer)
            self.auth_peers -= 1

    async def client(self, reader, writer):
        if self.peers >= 32:
            writer.close()
            return
        self.peers += 1
        upstream_writer = None
        tasks = []
        try:
            packet, token = await asyncio.wait_for(read_request(reader), 5)
            if token is None:
                port, uid = 3390, 0
            else:
                route = self.routes.pop(token, None)
                if route is None or route[2] <= time.monotonic():
                    raise ValueError('Unknown, used or expired routing token')
                port, uid, _ = route
            upstream, upstream_writer = await self.verified_connection(port, uid)
            upstream_writer.write(packet)
            await upstream_writer.drain()
            tasks = [asyncio.create_task(copy_stream(reader, upstream_writer)),
                     asyncio.create_task(copy_stream(upstream, writer))]
            await asyncio.wait(tasks, return_when=asyncio.FIRST_COMPLETED)
        except (OSError, ValueError, TimeoutError, asyncio.IncompleteReadError) as error:
            logging.info('RDP transport ended: %s', type(error).__name__ if not isinstance(error, ValueError) else error)
        finally:
            for task in tasks:
                task.cancel()
            await asyncio.gather(*tasks, return_exceptions=True)
            if upstream_writer:
                upstream_writer.close()
                await close_writer(upstream_writer)
            writer.close()
            await close_writer(writer)
            self.peers -= 1


async def main():
    os.umask(0o077)
    broker = Broker()
    Path(CONTROL).unlink(missing_ok=True)
    control = await asyncio.start_unix_server(broker.issue, CONTROL, limit=128)
    Path(VERIFY).parent.mkdir(mode=0o755, exist_ok=True)
    os.chmod(Path(VERIFY).parent, 0o755)
    Path(VERIFY).unlink(missing_ok=True)
    verify = await asyncio.start_unix_server(broker.verify, VERIFY, limit=128)
    os.chmod(VERIFY, 0o666) # verify-only; caller identity comes from SO_PEERCRED.
    public = await asyncio.start_server(broker.client, os.environ.get('PLASMA_RDP_LISTEN_ADDRESS', '127.0.0.1'),
                                       int(os.environ.get('PLASMA_RDP_PORT', '3389')))
    async with control, verify, public:
        await public.serve_forever()


if __name__ == '__main__':
    logging.basicConfig(level=logging.INFO)
    asyncio.run(main())

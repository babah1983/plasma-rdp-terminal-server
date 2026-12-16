#!/usr/bin/env python3
"""Routing isolation checks; no PAM, service starts, or desktop mutations."""
import asyncio
import importlib.util
from pathlib import Path
import os
import sys
import tempfile
import time
import types
import unittest
from unittest.mock import patch

ROOT=Path(__file__).resolve().parents[1]
def module(name,path):
    spec=importlib.util.spec_from_file_location(name,path)
    result=importlib.util.module_from_spec(spec)
    sys.modules[name]=result
    spec.loader.exec_module(result)
    return result
transport=module('rdp_transport',ROOT/'runtime/dispatcher.py')
broker=module('broker_test',ROOT/'runtime/broker/broker.py')

def packet(token):
    cookie=b'Cookie: msts='+token+b'\r\n'
    negotiation=b'\x01\x00\x08\x00\x01\x00\x00\x00'
    length=11+len(cookie)+len(negotiation)
    return b'\x03\x00'+length.to_bytes(2,'big')+bytes([length-5])+b'\xe0\x00\x00\x00\x00\x00'+cookie+negotiation

class Registry(unittest.TestCase):
    def test_persistent_unique_ports_and_uid_reuse_rejected(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(broker,'REGISTRY',Path(tmp)/'sessions.json'):
            controller=broker.Broker()
            a=types.SimpleNamespace(pw_name='a',pw_uid=1001)
            b=types.SimpleNamespace(pw_name='b',pw_uid=1002)
            pa=controller.allocate(a); pb=controller.allocate(b)
            self.assertNotEqual(pa,pb)
            self.assertEqual(broker.Broker().allocate(a),pa)
            with self.assertRaises(ValueError):
                controller.allocate(types.SimpleNamespace(pw_name='a',pw_uid=1003))
    def test_tls_credential_uid_expiry_and_single_use(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(broker,'REGISTRY',Path(tmp)/'sessions.json'):
            controller=broker.Broker()
            credential=b'd'*64
            controller.credentials[credential]=(1001,time.monotonic()+30)
            self.assertFalse(controller.redeem(credential,1002))
            self.assertTrue(controller.redeem(credential,1001))
            self.assertFalse(controller.redeem(credential,1001))
            controller.credentials[credential]=(1001,time.monotonic()-1)
            self.assertFalse(controller.redeem(credential,1001))
            self.assertFalse(controller.redeem(b'e'*64,1001))

    def test_exact_established_socket_owner(self):
        with tempfile.NamedTemporaryFile(mode='w+') as f:
            f.write('header\n0: 0100007F:0D3F 0100007F:C350 01 0:0 0:0 0 1001 0 1\n')
            f.flush()
            self.assertEqual(broker.established_uid(3391,50000,f.name),1001)
            self.assertIsNone(broker.established_uid(3391,50001,f.name))

class Routing(unittest.IsolatedAsyncioTestCase):
    async def test_token_consumed_once_and_expiry_fails_closed(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(broker,'REGISTRY',Path(tmp)/'sessions.json'):
            controller=broker.Broker()
            called=[]
            async def backend(port,uid):
                called.append((port,uid))
                raise ConnectionRefusedError()
            controller.verified_connection=backend
            token=b'a'*32
            controller.routes[token]=(3391,1001,time.monotonic()+30)
            server=await asyncio.start_server(controller.client,'127.0.0.1',0)
            port=server.sockets[0].getsockname()[1]
            async def attempt(t):
                reader,writer=await asyncio.open_connection('127.0.0.1',port)
                writer.write(packet(t));await writer.drain()
                self.assertEqual(await asyncio.wait_for(reader.read(),2),b'')
                writer.close();await writer.wait_closed()
            async with server:
                await attempt(token);await attempt(token)
                expired=b'b'*32
                controller.routes[expired]=(3392,1002,time.monotonic()-1)
                await attempt(expired)
                await attempt(b'c'*32)
            self.assertEqual(called,[(3391,1001)])
            self.assertEqual(controller.peers,0)
    @unittest.skipUnless(Path('/proc/net/tcp').exists(),'Linux kernel socket ownership test')
    async def test_real_socket_uid_and_wrong_owner_rejected(self):
        async def accept(reader,writer):
            await reader.read();writer.close();await writer.wait_closed()
        server=await asyncio.start_server(accept,'127.0.0.1',0)
        port=server.sockets[0].getsockname()[1]
        with tempfile.TemporaryDirectory() as tmp, patch.object(broker,'REGISTRY',Path(tmp)/'sessions.json'):
            controller=broker.Broker()
            async with server:
                _,writer=await controller.verified_connection(port,os.getuid())
                writer.close();await writer.wait_closed()
                with self.assertRaises(ValueError):
                    await controller.verified_connection(port,os.getuid()+1)

if __name__=='__main__': unittest.main(verbosity=2)

#!/usr/bin/env python3
"""Self-check for port/web/ws_udp_relay.py (RFC 6455 handshake + bidirectional binary <-> UDP)."""
import asyncio
import base64
import os
import struct
import unittest

import ws_udp_relay as relay


def ws_encode_client_masked(payload: bytes, opcode: int = 0x2) -> bytes:
    mask = os.urandom(4)
    n = len(payload)
    first = 0x80 | (opcode & 0x0F)
    if n < 126:
        header = struct.pack("!BB", first, 0x80 | n)
    else:
        header = struct.pack("!BBH", first, 0x80 | 126, n)
    masked = bytes(payload[i] ^ mask[i & 3] for i in range(n))
    return header + mask + masked


class EchoUdpProtocol(asyncio.DatagramProtocol):
    def connection_made(self, transport):
        self.transport = transport

    def datagram_received(self, data, addr):
        self.transport.sendto(b"ECHO:" + data, addr)


class WsUdpRelayTests(unittest.IsolatedAsyncioTestCase):
    async def test_roundtrip(self):
        loop = asyncio.get_running_loop()
        udp_transport, _ = await loop.create_datagram_endpoint(
            EchoUdpProtocol, local_addr=("127.0.0.1", 0)
        )
        udp_port = udp_transport.get_extra_info("sockname")[1]
        ws_port = relay.pick_free_port()
        server = await asyncio.start_server(
            lambda r, w: relay.handle_ws_client(r, w, "127.0.0.1", udp_port),
            "127.0.0.1",
            ws_port,
        )
        try:
            reader, writer = await asyncio.open_connection("127.0.0.1", ws_port)
            key = base64.b64encode(os.urandom(16)).decode("ascii")
            req = (
                f"GET / HTTP/1.1\r\nHost: 127.0.0.1:{ws_port}\r\n"
                "Upgrade: websocket\r\nConnection: Upgrade\r\n"
                f"Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n\r\n"
            )
            writer.write(req.encode("ascii"))
            await writer.drain()
            resp = await reader.readuntil(b"\r\n\r\n")
            self.assertIn(b"101 Switching Protocols", resp)

            payload = b"\x18\x00\x00hello-raknet"
            writer.write(ws_encode_client_masked(payload))
            await writer.drain()
            opcode, got = await asyncio.wait_for(relay.ws_read_frame(reader), timeout=3.0)
            self.assertEqual(opcode, 0x2)
            self.assertEqual(got, b"ECHO:" + payload)

            writer.write(ws_encode_client_masked(b"", opcode=0x8))
            await writer.drain()
            writer.close()
            await writer.wait_closed()
        finally:
            server.close()
            await server.wait_closed()
            udp_transport.close()


if __name__ == "__main__":
    unittest.main()

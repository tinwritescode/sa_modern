#!/usr/bin/env python3
"""Zero-dependency asyncio WebSocket (RFC 6455) <-> UDP datagram relay for sa_modern Web MP.

Wire format matches gtavlc/web/relay/src/udp_relay.rs:
  1 binary WebSocket message == 1 raw SA-MP / open.mp UDP datagram.

Each connected WebSocket client gets its own ephemeral UDP socket to the target
open.mp / SA-MP server so multiple browser tabs appear as distinct players.
"""
import argparse
import asyncio
import base64
import hashlib
import os
import random
import socket
import struct
import sys

WS_MAGIC = b"258EAFA5-E914-47DA-95CA-C5AB0DC85B11"


def pick_free_port(start: int = 20000, end: int = 59999) -> int:
    for _ in range(50):
        port = random.randint(start, end)
        with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
            try:
                s.bind(("127.0.0.1", port))
                return port
            except OSError:
                continue
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def ws_encode_frame(payload: bytes, opcode: int = 0x2) -> bytes:
    """Encode an unmasked server->client RFC 6455 WebSocket frame."""
    n = len(payload)
    first = 0x80 | (opcode & 0x0F)
    if n < 126:
        header = struct.pack("!BB", first, n)
    elif n < 65536:
        header = struct.pack("!BBH", first, 126, n)
    else:
        header = struct.pack("!BBQ", first, 127, n)
    return header + payload


async def ws_read_frame(reader: asyncio.StreamReader):
    """Read one RFC 6455 WebSocket frame (supports fragmentation for simple control/data)."""
    head = await reader.readexactly(2)
    b0, b1 = head[0], head[1]
    opcode = b0 & 0x0F
    masked = (b1 & 0x80) != 0
    length = b1 & 0x7F
    if length == 126:
        length = struct.unpack("!H", await reader.readexactly(2))[0]
    elif length == 127:
        length = struct.unpack("!Q", await reader.readexactly(8))[0]
    if length > 65536:
        raise ValueError(f"Frame too large: {length}")
    mask = await reader.readexactly(4) if masked else b""
    data = bytearray(await reader.readexactly(length))
    if masked:
        for i in range(length):
            data[i] ^= mask[i & 3]
    return opcode, bytes(data)


class UdpBridgeProtocol(asyncio.DatagramProtocol):
    def __init__(self, writer: asyncio.StreamWriter, on_close):
        self.writer = writer
        self.on_close = on_close
        self.transport = None

    def connection_made(self, transport):
        self.transport = transport

    def datagram_received(self, data: bytes, addr):
        if self.writer.is_closing():
            return
        try:
            self.writer.write(ws_encode_frame(data, opcode=0x2))
        except Exception:
            self.on_close()

    def error_received(self, exc):
        pass


async def handle_ws_client(
    reader: asyncio.StreamReader,
    writer: asyncio.StreamWriter,
    target_host: str,
    target_port: int,
):
    udp_transport = None
    try:
        raw_req = await asyncio.wait_for(reader.readuntil(b"\r\n\r\n"), timeout=10.0)
        lines = raw_req.decode("latin-1").split("\r\n")
        headers = {}
        for line in lines[1:]:
            if ":" in line:
                k, v = line.split(":", 1)
                headers[k.strip().lower()] = v.strip()
        ws_key = headers.get("sec-websocket-key")
        if not ws_key:
            writer.write(b"HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\n\r\n")
            await writer.drain()
            return
        accept = base64.b64encode(hashlib.sha1(ws_key.encode("ascii") + WS_MAGIC).digest()).decode("ascii")
        resp = (
            "HTTP/1.1 101 Switching Protocols\r\n"
            "Upgrade: websocket\r\n"
            "Connection: Upgrade\r\n"
            f"Sec-WebSocket-Accept: {accept}\r\n"
            "\r\n"
        )
        writer.write(resp.encode("ascii"))
        await writer.drain()

        loop = asyncio.get_running_loop()
        closed = False

        def mark_closed():
            nonlocal closed
            closed = True

        udp_transport, _ = await loop.create_datagram_endpoint(
            lambda: UdpBridgeProtocol(writer, mark_closed),
            remote_addr=(target_host, target_port),
        )
        local_udp_port = udp_transport.get_extra_info("sockname")[1]
        print(f"[ws-relay] client connected -> UDP :{local_udp_port} <-> {target_host}:{target_port}", flush=True)

        while not closed:
            try:
                opcode, payload = await asyncio.wait_for(ws_read_frame(reader), timeout=60.0)
            except asyncio.TimeoutError:
                break
            except (asyncio.IncompleteReadError, ConnectionError, ValueError):
                break

            if opcode == 0x8:  # Close
                writer.write(ws_encode_frame(b"", opcode=0x8))
                await writer.drain()
                break
            elif opcode == 0x9:  # Ping -> Pong
                writer.write(ws_encode_frame(payload, opcode=0xA))
                await writer.drain()
            elif opcode in (0x1, 0x2):  # Binary (or text) datagram
                if payload:
                    udp_transport.sendto(payload)
    finally:
        if udp_transport is not None:
            udp_transport.close()
        if not writer.is_closing():
            writer.close()
            try:
                await writer.wait_closed()
            except Exception:
                pass


async def run_relay(listen_host: str, listen_port: int, target_host: str, target_port: int):
    server = await asyncio.start_server(
        lambda r, w: handle_ws_client(r, w, target_host, target_port),
        listen_host,
        listen_port,
    )
    print(f"RELAY ws://{listen_host}:{listen_port} -> udp://{target_host}:{target_port}", flush=True)
    async with server:
        await server.serve_forever()


def main():
    p = argparse.ArgumentParser(description="WebSocket <-> UDP relay for SA-MP / open.mp Web client")
    p.add_argument("--host", default="127.0.0.1")
    p.add_argument("--port", type=int, default=0, help="0 picks a random free ephemeral port")
    p.add_argument("--target-host", default="127.0.0.1")
    p.add_argument("--target-port", type=int, required=True)
    args = p.parse_args()
    port = args.port or pick_free_port()
    try:
        asyncio.run(run_relay(args.host, port, args.target_host, args.target_port))
    except KeyboardInterrupt:
        sys.exit(0)


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Ynot collaboration relay.

Lets Ynot apps in different places collaborate live without opening ports: everyone
connects here with a room code and the relay passes each message to the others in the room.
It never looks inside the messages (songs and recordings pass straight through) and keeps
nothing on disk.

    python3 ynot_relay.py [--port 47820]

Frames use JUCE's InterprocessConnection format: 4-byte magic 'YNOT' (little-endian),
4-byte length, then the message. A client's first message is 'R' + JSON
{"room": "ABC123", "create": true|false, "name": "...", "actor": "..."}.
Run it behind a TLS-terminating proxy (or on a private network) for encryption.
"""
import argparse
import asyncio
import json
import struct

MAGIC = 0x594E4F54
MAX_FRAME = 512 * 1024 * 1024
rooms = {}  # room -> {writer: actor}


def frame(payload: bytes) -> bytes:
    return struct.pack("<II", MAGIC, len(payload)) + payload


async def read_frame(reader):
    header = await reader.readexactly(8)
    magic, size = struct.unpack("<II", header)
    if magic != MAGIC or size > MAX_FRAME:
        raise ValueError("not a Ynot frame")
    return header, await reader.readexactly(size)


async def client(reader, writer):
    room = None
    actor = ""
    try:
        header, body = await read_frame(reader)
        if not body or body[:1] != b"R":
            return
        hello = json.loads(body[1:].decode("utf-8"))
        room = str(hello.get("room", "")).upper()[:32]
        actor = str(hello.get("actor", ""))[:64]
        if not room or (not hello.get("create") and room not in rooms):
            writer.write(frame(b"E" + json.dumps({"error": "No session with that code."}).encode()))
            await writer.drain()
            room = None
            return
        rooms.setdefault(room, {})[writer] = actor
        while True:
            header, body = await read_frame(reader)
            for other in list(rooms.get(room, {})):
                if other is not writer:
                    other.write(header + body)
            for other in list(rooms.get(room, {})):
                if other is not writer:
                    await other.drain()
    except (asyncio.IncompleteReadError, ConnectionError, ValueError, json.JSONDecodeError):
        pass
    finally:
        if room and room in rooms:
            rooms[room].pop(writer, None)
            for other in list(rooms[room]):
                other.write(frame(b"X" + json.dumps({"actor": actor}).encode()))
            if not rooms[room]:
                del rooms[room]
        writer.close()


async def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=47820)
    ap.add_argument("--host", default="0.0.0.0")
    args = ap.parse_args()
    server = await asyncio.start_server(client, args.host, args.port)
    print(f"Ynot relay listening on {args.host}:{args.port}", flush=True)
    async with server:
        await server.serve_forever()


if __name__ == "__main__":
    asyncio.run(main())

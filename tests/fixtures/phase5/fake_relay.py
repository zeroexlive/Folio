#!/usr/bin/env python3
"""Minimal WebSocket relay fixture for Phase 5 protocol tests.

Payloads are opaque base64 strings. This fixture proves room, role,
duplicate, and fan-out semantics only; it is not the production relay and
does not implement authentication or end-to-end encryption.
"""

import argparse
import base64
import hashlib
import json
import socket
import struct
import threading

GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
MAX_FRAME = 1024 * 1024


class Relay:
    def __init__(self):
        self.lock = threading.Lock()
        self.clients = set()
        self.seen_updates = set()
        self.next_peer = 1

    def broadcast(self, sender, message):
        with self.lock:
            peers = [
                client
                for client in self.clients
                if client is not sender and client.room_id == sender.room_id
            ]
        for peer in peers:
            peer.send(message)


class Client:
    def __init__(self, conn, relay):
        self.conn = conn
        self.relay = relay
        self.room_id = None
        self.role = None
        self.sender_id = None
        self.send_lock = threading.Lock()

    def read_exact(self, length):
        data = bytearray()
        while len(data) < length:
            chunk = self.conn.recv(length - len(data))
            if not chunk:
                raise ConnectionError("closed")
            data.extend(chunk)
        return bytes(data)

    def handshake(self):
        request = bytearray()
        while b"\r\n\r\n" not in request:
            chunk = self.conn.recv(4096)
            if not chunk:
                raise ConnectionError("closed")
            request.extend(chunk)
            if len(request) > 16384:
                raise ValueError("handshake too large")
        headers = {}
        for line in request.decode("iso-8859-1").split("\r\n")[1:]:
            if ":" in line:
                key, value = line.split(":", 1)
                headers[key.strip().lower()] = value.strip()
        key = headers.get("sec-websocket-key")
        if not key:
            raise ValueError("missing websocket key")
        accept = base64.b64encode(
            hashlib.sha1((key + GUID).encode()).digest()
        ).decode()
        response = (
            "HTTP/1.1 101 Switching Protocols\r\n"
            "Upgrade: websocket\r\n"
            "Connection: Upgrade\r\n"
            f"Sec-WebSocket-Accept: {accept}\r\n\r\n"
        )
        self.conn.sendall(response.encode())

    def recv(self):
        first, second = self.read_exact(2)
        opcode = first & 0x0F
        masked = bool(second & 0x80)
        length = second & 0x7F
        if length == 126:
            length = struct.unpack("!H", self.read_exact(2))[0]
        elif length == 127:
            length = struct.unpack("!Q", self.read_exact(8))[0]
        if length > MAX_FRAME:
            raise ValueError("frame too large")
        mask = self.read_exact(4) if masked else b"\0\0\0\0"
        payload = bytearray(self.read_exact(length))
        if masked:
            for index in range(length):
                payload[index] ^= mask[index % 4]
        return opcode, bytes(payload)

    def send_frame(self, opcode, payload):
        header = bytearray([0x80 | opcode])
        length = len(payload)
        if length < 126:
            header.append(length)
        elif length <= 0xFFFF:
            header.append(126)
            header.extend(struct.pack("!H", length))
        else:
            header.append(127)
            header.extend(struct.pack("!Q", length))
        with self.send_lock:
            self.conn.sendall(bytes(header) + payload)

    def send(self, message):
        self.send_frame(1, json.dumps(message, separators=(",", ":")).encode())

    def error(self, code, message):
        self.send({"type": "error", "code": code, "message": message})

    def handle(self, message):
        kind = message.get("type")
        if kind == "join":
            role = message.get("role")
            room_id = message.get("roomId")
            if role not in {"owner", "editor", "viewer"} or not room_id:
                self.error("invalid", "invalid join")
                return
            with self.relay.lock:
                self.sender_id = f"peer-{self.relay.next_peer}"
                self.relay.next_peer += 1
                self.room_id = room_id
                self.role = role
                self.relay.clients.add(self)
            self.send(
                {
                    "type": "joined",
                    "roomId": room_id,
                    "senderId": self.sender_id,
                    "role": role,
                }
            )
            return
        if not self.room_id:
            self.error("not_joined", "join a room first")
            return
        if message.get("roomId") != self.room_id:
            self.error("invalid", "room mismatch")
            return
        if kind == "presence":
            if message.get("senderId") != self.sender_id:
                self.error("invalid", "sender mismatch")
                return
            self.relay.broadcast(self, message)
            return
        if kind != "update":
            self.error("invalid", "unknown message")
            return
        if self.role == "viewer":
            self.error("forbidden", "viewers cannot submit updates")
            return
        if message.get("senderId") != self.sender_id:
            self.error("invalid", "sender mismatch")
            return
        update_id = message.get("updateId")
        if not update_id or not isinstance(message.get("payload"), str):
            self.error("invalid", "invalid update")
            return
        key = (self.room_id, update_id)
        with self.relay.lock:
            duplicate = key in self.relay.seen_updates
            if not duplicate:
                self.relay.seen_updates.add(key)
        self.send({"type": "ack", "updateId": update_id, "duplicate": duplicate})
        if not duplicate:
            self.relay.broadcast(self, message)

    def run(self):
        try:
            self.handshake()
            while True:
                opcode, payload = self.recv()
                if opcode == 8:
                    self.send_frame(8, b"")
                    return
                if opcode == 9:
                    self.send_frame(10, payload)
                    continue
                if opcode != 1:
                    self.error("invalid", "text frames only")
                    continue
                try:
                    message = json.loads(payload)
                except (UnicodeDecodeError, json.JSONDecodeError):
                    self.error("invalid", "invalid json")
                    continue
                if not isinstance(message, dict):
                    self.error("invalid", "message must be an object")
                    continue
                self.handle(message)
        except (ConnectionError, OSError, ValueError):
            return
        finally:
            with self.relay.lock:
                self.relay.clients.discard(self)
            self.conn.close()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", type=int, default=0)
    args = parser.parse_args()
    relay = Relay()
    listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    listener.bind(("127.0.0.1", args.port))
    listener.listen()
    print(f"PORT {listener.getsockname()[1]}", flush=True)
    while True:
        conn, _address = listener.accept()
        threading.Thread(target=Client(conn, relay).run, daemon=True).start()


if __name__ == "__main__":
    main()

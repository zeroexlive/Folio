#!/usr/bin/env python3
import base64
import json
import os
import socket
import struct
import subprocess
import sys
import threading
import time

HOST = sys.argv[1]
RELAY = sys.argv[2]
ROOM_KEY = base64.b64encode(bytes(range(32))).decode()
OWNER_TOKEN = "owner-token-0123456789abcdef"
EDITOR_TOKEN = "editor-token-0123456789abcdef"
VIEWER_TOKEN = "viewer-token-0123456789abcdef"


class Helper:
    def __init__(self, name):
        self.name = name
        self.proc = subprocess.Popen(
            [HOST], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.PIPE)
        self.next_id = 1
        self.messages = []
        self.condition = threading.Condition()
        self.thread = threading.Thread(target=self._reader, daemon=True)
        self.thread.start()

    def _reader(self):
        stream = self.proc.stdout
        while True:
            headers = {}
            while True:
                line = stream.readline()
                if not line:
                    return
                if line in (b"\r\n", b"\n"):
                    break
                key, value = line.decode().split(":", 1)
                headers[key.strip().lower()] = value.strip()
            length = int(headers["content-length"])
            payload = stream.read(length)
            if len(payload) != length:
                return
            message = json.loads(payload)
            with self.condition:
                self.messages.append(message)
                self.condition.notify_all()

    def request(self, method, params=None):
        request_id = self.next_id
        self.next_id += 1
        payload = json.dumps({
            "jsonrpc": "2.0", "id": request_id, "method": method,
            "params": params or {},
        }).encode()
        self.proc.stdin.write(
            b"Content-Length: %d\r\n\r\n" % len(payload) + payload)
        self.proc.stdin.flush()
        return request_id

    def wait_for(self, predicate, timeout=10):
        deadline = time.time() + timeout
        with self.condition:
            while True:
                for message in self.messages:
                    if predicate(message):
                        return message
                remaining = deadline - time.time()
                if remaining <= 0:
                    raise AssertionError(
                        f"{self.name} timed out; last messages={self.messages[-20:]!r}")
                self.condition.wait(remaining)

    def wait_result(self, request_id):
        message = self.wait_for(lambda m: m.get("id") == request_id)
        assert "result" in message, message
        return message["result"]

    def wait_error(self, request_id):
        message = self.wait_for(lambda m: m.get("id") == request_id)
        assert "error" in message, message
        return message["error"]

    def wait_status(self, state):
        return self.wait_for(
            lambda m: m.get("method") == "collab/status" and
            m.get("params", {}).get("state") == state)

    def wait_remote(self, text):
        return self.wait_for(
            lambda m: m.get("method") == "collab/remote-text" and
            m.get("params", {}).get("text") == text)

    def wait_remote_doc(self, doc_id, text):
        return self.wait_for(
            lambda m: m.get("method") == "collab/remote-text" and
            m.get("params", {}).get("docId") == doc_id and
            m.get("params", {}).get("text") == text)

    def start(self, port, role, token):
        self.wait_result(self.request("initialize"))
        self.wait_result(self.request("collab/start", {
            "relayUrl": f"ws://127.0.0.1:{port}",
            "roomId": "room-test",
            "displayName": self.name,
            "role": role,
            "authToken": token,
            "roomKey": ROOM_KEY,
        }))
        self.wait_status("connected")

    def close(self):
        if self.proc.poll() is None:
            try:
                self.request("shutdown")
                self.proc.wait(timeout=5)
            except Exception:
                self.proc.kill()


class RawWebSocket:
    def __init__(self, port):
        self.sock = socket.create_connection(("127.0.0.1", port), timeout=5)
        key = base64.b64encode(os.urandom(16)).decode()
        self.sock.sendall((
            "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\nUpgrade: websocket\r\n"
            "Connection: Upgrade\r\nSec-WebSocket-Key: %s\r\n"
            "Sec-WebSocket-Version: 13\r\n"
            "Sec-WebSocket-Protocol: folio-collab\r\n\r\n" % key
        ).encode())
        response = b""
        while b"\r\n\r\n" not in response:
            chunk = self.sock.recv(4096)
            assert chunk
            response += chunk
        assert b"101" in response.splitlines()[0], response

    def send(self, message):
        payload = json.dumps(message).encode()
        mask = os.urandom(4)
        header = bytearray([0x81])
        if len(payload) < 126:
            header.append(0x80 | len(payload))
        elif len(payload) <= 0xFFFF:
            header.append(0x80 | 126)
            header.extend(struct.pack("!H", len(payload)))
        else:
            header.append(0x80 | 127)
            header.extend(struct.pack("!Q", len(payload)))
        masked = bytes(b ^ mask[i % 4] for i, b in enumerate(payload))
        self.sock.sendall(bytes(header) + mask + masked)

    def recv(self):
        def exact(n):
            data = b""
            while len(data) < n:
                chunk = self.sock.recv(n - len(data))
                assert chunk
                data += chunk
            return data
        first, second = exact(2)
        length = second & 0x7F
        if length == 126:
            length = struct.unpack("!H", exact(2))[0]
        elif length == 127:
            length = struct.unpack("!Q", exact(8))[0]
        return json.loads(exact(length))

    def close(self):
        self.sock.close()


def main():
    relay = subprocess.Popen(
        [RELAY, "--port", "0"], stdout=subprocess.PIPE,
        stderr=subprocess.PIPE, text=True)
    helpers = []
    raw = None
    try:
        line = relay.stdout.readline()
        assert "listening" in line, line
        port = int(line.rsplit(":", 1)[1])

        owner = Helper("Owner")
        editor = Helper("Editor")
        viewer = Helper("Viewer")
        helpers = [owner, editor, viewer]

        owner.start(port, "owner", OWNER_TOKEN)
        owner.wait_result(owner.request("collab/register-invite", {
            "role": "editor", "authToken": EDITOR_TOKEN}))
        owner.wait_for(lambda m: m.get("method") ==
                       "collab/invite-registered" and
                       m.get("params", {}).get("role") == "editor")
        owner.wait_result(owner.request("collab/register-invite", {
            "role": "viewer", "authToken": VIEWER_TOKEN}))
        owner.wait_for(lambda m: m.get("method") ==
                       "collab/invite-registered" and
                       m.get("params", {}).get("role") == "viewer")
        owner.wait_result(owner.request("collab/share", {
            "docId": "doc-main", "displayPath": "src/main.c",
            "text": "hello\n"}))

        editor.start(port, "editor", EDITOR_TOKEN)
        editor.wait_result(editor.request("collab/map",
                                          {"docId": "doc-main"}))
        editor.wait_remote("hello\n")

        owner.wait_result(owner.request("collab/local-edit", {
            "docId": "doc-main", "text": "hello owner\n"}))
        editor.wait_remote("hello owner\n")
        editor.wait_result(editor.request("collab/local-edit", {
            "docId": "doc-main", "text": "hello owner and editor\n"}))
        owner.wait_remote("hello owner and editor\n")

        editor.wait_result(editor.request("collab/presence", {
            "docId": "doc-main", "cursor": 5, "selectionStart": 5,
            "selectionEnd": 10, "typing": True}))
        owner.wait_for(lambda m: m.get("method") == "collab/peers" and
                       any(p.get("displayName") == "Editor" and
                           p.get("cursor") == 5
                           for p in m.get("params", {}).get("peers", [])))

        # A second explicitly shared document syncs independently. The
        # idle pause also proves helper IPC is not starved while the
        # relay connection has no socket activity.
        time.sleep(1)
        owner.wait_result(owner.request("collab/share", {
            "docId": "doc-notes", "displayPath": "docs/notes.md",
            "text": "notes\n"}))
        editor.wait_for(lambda m: m.get("method") == "collab/document" and
                        m.get("params", {}).get("docId") == "doc-notes")
        editor.wait_result(editor.request("collab/map",
                                          {"docId": "doc-notes"}))
        editor.wait_remote_doc("doc-notes", "notes\n")
        editor.wait_result(editor.request("collab/local-edit", {
            "docId": "doc-notes", "text": "notes from editor\n"}))
        owner.wait_remote_doc("doc-notes", "notes from editor\n")

        # Partition: editor queues an offline edit while owner edits too.
        editor.wait_result(editor.request("collab/disconnect"))
        editor.wait_status("offline")
        editor.wait_result(editor.request("collab/local-edit", {
            "docId": "doc-main",
            "text": "hello owner and editor offline\n"}))
        owner.wait_result(owner.request("collab/local-edit", {
            "docId": "doc-main",
            "text": "hello owner and editor owner-side\n"}))
        editor.wait_result(editor.request("collab/reconnect"))
        editor.wait_status("connected")
        # Both concurrent suffixes must survive; exact RGA order is stable.
        def converged(message):
            text = message.get("params", {}).get("text", "")
            return (message.get("method") == "collab/remote-text" and
                    "offline" in text and "owner-side" in text)
        owner_text = owner.wait_for(converged)["params"]["text"]
        editor_text = editor.wait_for(converged)["params"]["text"]
        assert owner_text == editor_text, (owner_text, editor_text)

        viewer.start(port, "viewer", VIEWER_TOKEN)
        viewer.wait_result(viewer.request("collab/map",
                                          {"docId": "doc-main"}))
        viewer.wait_remote(owner_text)
        error = viewer.wait_error(viewer.request("collab/local-edit", {
            "docId": "doc-main", "text": "viewer overwrite\n"}))
        assert "viewers" in error["message"]

        # Relay itself also rejects a raw viewer update.
        raw = RawWebSocket(port)
        raw.send({
            "type": "join", "roomId": "room-test",
            "displayName": "Raw Viewer", "role": "viewer",
            "authToken": VIEWER_TOKEN,
            "senderId": "dddddddddddddddddddddddddddddddd",
        })
        joined = raw.recv()
        assert joined["type"] == "joined", joined
        # Drain replayed updates until the socket would block briefly.
        raw.sock.settimeout(0.3)
        try:
            while True:
                raw.recv()
        except (socket.timeout, TimeoutError):
            pass
        raw.sock.settimeout(5)
        raw.send({
            "type": "update", "roomId": "room-test", "docId": "doc-main",
            "epoch": 1,
            "senderId": "dddddddddddddddddddddddddddddddd",
            "sequence": 1, "updateId": "raw-viewer-update",
            "payload": "AAAA",
        })
        rejected = raw.recv()
        assert rejected["type"] == "error", rejected
        assert rejected["code"] == "forbidden", rejected
        print("collaboration host/relay tests passed")
    finally:
        if raw:
            raw.close()
        for helper in helpers:
            helper.close()
        relay.terminate()
        try:
            relay.wait(timeout=5)
        except subprocess.TimeoutExpired:
            relay.kill()


if __name__ == "__main__":
    main()

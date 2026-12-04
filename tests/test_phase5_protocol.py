#!/usr/bin/env python3

import base64
import json
import os
import pathlib
import socket
import struct
import subprocess
import sys
import urllib.error
import urllib.request

ROOT = pathlib.Path(__file__).resolve().parents[1]
FIXTURES = ROOT / "tests" / "fixtures" / "phase5"
SCHEMAS = ROOT / "protocol" / "phase5"


def start_fixture(name):
    process = subprocess.Popen(
        [sys.executable, str(FIXTURES / name), "--port", "0"],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
    )
    line = process.stdout.readline().strip()
    assert line.startswith("PORT "), (name, line, process.stderr.read())
    return process, int(line.split()[1])


def stop(process):
    process.terminate()
    try:
        process.wait(timeout=5)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait(timeout=5)


def validate_fixtures():
    schemas = {}
    for path in SCHEMAS.glob("*.schema.json"):
        schemas[path.name.removesuffix(".schema.json")] = json.loads(
            path.read_text()
        )
    assert set(schemas) == {"assistant", "collaboration", "helper-envelope"}
    cases = json.loads((FIXTURES / "messages.json").read_text())
    try:
        import jsonschema
    except ImportError:
        return
    for case in cases:
        validator = jsonschema.Draft202012Validator(schemas[case["schema"]])
        errors = list(validator.iter_errors(case["payload"]))
        assert bool(errors) != case["valid"], (case["name"], errors)


def provider_request(port, model, token="fake-token"):
    body = json.dumps(
        {
            "model": model,
            "stream": True,
            "messages": [{"role": "user", "content": "hello"}],
        }
    ).encode()
    request = urllib.request.Request(
        f"http://127.0.0.1:{port}/v1/chat/completions",
        data=body,
        headers={
            "Authorization": f"Bearer {token}",
            "Content-Type": "application/json",
        },
        method="POST",
    )
    return urllib.request.urlopen(request, timeout=5)


def test_provider():
    process, port = start_fixture("fake_assistant_provider.py")
    try:
        try:
            provider_request(port, "fake-model", token="secret-value")
            raise AssertionError("unauthorized request succeeded")
        except urllib.error.HTTPError as error:
            body = error.read().decode()
            assert error.code == 401
            assert "secret-value" not in body

        with provider_request(port, "fake-model") as response:
            events = []
            for raw in response:
                line = raw.decode().strip()
                if line.startswith("data: ") and line != "data: [DONE]":
                    events.append(json.loads(line[6:]))
            text = "".join(
                event["choices"][0]["delta"].get("content", "")
                for event in events
            )
            assert text == "hello world"
            assert events[-1]["usage"] == {
                "prompt_tokens": 3,
                "completion_tokens": 2,
            }

        with provider_request(port, "fake-malformed") as response:
            line = response.readline().decode().strip()
            assert line.startswith("data: ")
            try:
                json.loads(line[6:])
                raise AssertionError("malformed provider event parsed")
            except json.JSONDecodeError:
                pass
    finally:
        stop(process)


class WebSocketClient:
    def __init__(self, port):
        self.sock = socket.create_connection(("127.0.0.1", port), timeout=5)
        key = base64.b64encode(os.urandom(16)).decode()
        request = (
            "GET / HTTP/1.1\r\n"
            f"Host: 127.0.0.1:{port}\r\n"
            "Upgrade: websocket\r\n"
            "Connection: Upgrade\r\n"
            f"Sec-WebSocket-Key: {key}\r\n"
            "Sec-WebSocket-Version: 13\r\n\r\n"
        )
        self.sock.sendall(request.encode())
        response = bytearray()
        while b"\r\n\r\n" not in response:
            chunk = self.sock.recv(4096)
            assert chunk
            response.extend(chunk)
        assert b"101 Switching Protocols" in response

    def read_exact(self, length):
        data = bytearray()
        while len(data) < length:
            chunk = self.sock.recv(length - len(data))
            assert chunk
            data.extend(chunk)
        return bytes(data)

    def send(self, message):
        payload = json.dumps(message, separators=(",", ":")).encode()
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
        masked = bytes(byte ^ mask[index % 4] for index, byte in enumerate(payload))
        self.sock.sendall(bytes(header) + mask + masked)

    def recv(self):
        first, second = self.read_exact(2)
        assert first & 0x0F == 1
        length = second & 0x7F
        if length == 126:
            length = struct.unpack("!H", self.read_exact(2))[0]
        elif length == 127:
            length = struct.unpack("!Q", self.read_exact(8))[0]
        assert not second & 0x80
        return json.loads(self.read_exact(length))

    def close(self):
        self.sock.close()


def test_relay():
    process, port = start_fixture("fake_relay.py")
    editor = viewer = None
    try:
        editor = WebSocketClient(port)
        viewer = WebSocketClient(port)
        editor.send(
            {
                "type": "join",
                "roomId": "room-1",
                "displayName": "Editor",
                "role": "editor",
            }
        )
        viewer.send(
            {
                "type": "join",
                "roomId": "room-1",
                "displayName": "Viewer",
                "role": "viewer",
            }
        )
        editor_joined = editor.recv()
        viewer_joined = viewer.recv()
        assert editor_joined["role"] == "editor"
        assert viewer_joined["role"] == "viewer"

        viewer.send(
            {
                "type": "update",
                "roomId": "room-1",
                "docId": "doc-1",
                "epoch": 1,
                "senderId": viewer_joined["senderId"],
                "sequence": 1,
                "updateId": "viewer-update",
                "payload": "AAEC",
            }
        )
        assert viewer.recv()["code"] == "forbidden"

        update = {
            "type": "update",
            "roomId": "room-1",
            "docId": "doc-1",
            "epoch": 1,
            "senderId": editor_joined["senderId"],
            "sequence": 1,
            "updateId": "update-1",
            "payload": "AAEC",
        }
        editor.send(update)
        assert editor.recv() == {
            "type": "ack",
            "updateId": "update-1",
            "duplicate": False,
        }
        assert viewer.recv() == update

        editor.send(update)
        assert editor.recv()["duplicate"] is True
        viewer.sock.settimeout(0.2)
        try:
            viewer.recv()
            raise AssertionError("duplicate update was fanned out")
        except (socket.timeout, TimeoutError):
            pass
        viewer.sock.settimeout(5)

        presence = {
            "type": "presence",
            "roomId": "room-1",
            "docId": "doc-1",
            "senderId": editor_joined["senderId"],
            "payload": "BAUG",
        }
        editor.send(presence)
        assert viewer.recv() == presence
    finally:
        if editor:
            editor.close()
        if viewer:
            viewer.close()
        stop(process)


def main():
    validate_fixtures()
    test_provider()
    test_relay()
    print("Phase 5 schemas, fake provider, and fake relay passed")


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Integration tests for folio-assistant-host against the fake provider."""

import hashlib
import json
import os
import select
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PROVIDER = ROOT / "tests" / "fixtures" / "phase5" / "fake_assistant_provider.py"


def profile(port, model="fake-model", output=65536, context=262144,
            credential_type="env", credential_name="FOLIO_TEST_KEY"):
    return {
        "id": "default",
        "name": "Fake provider",
        "baseUrl": f"http://127.0.0.1:{port}/v1",
        "model": model,
        "credential": {"type": credential_type, "name": credential_name},
        "limits": {
            "contextBytes": context,
            "outputBytes": output,
            "timeoutMs": 10000,
        },
    }


class Helper:
    def __init__(self, executable, token="fake-token"):
        env = os.environ.copy()
        env["FOLIO_TEST_KEY"] = token
        self.process = subprocess.Popen(
            [executable],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            env=env,
        )
        self.buffer = b""
        self.frames = []

    def send(self, message):
        body = json.dumps(message, separators=(",", ":")).encode()
        self.process.stdin.write(b"Content-Length: %d\r\n\r\n" % len(body) + body)
        self.process.stdin.flush()

    def read_until(self, predicate, timeout=5):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            for frame in self.frames:
                if predicate(frame):
                    return frame
            if b"\r\n\r\n" in self.buffer:
                header, rest = self.buffer.split(b"\r\n\r\n", 1)
                length = None
                for line in header.split(b"\r\n"):
                    if line.lower().startswith(b"content-length:"):
                        length = int(line.split(b":", 1)[1])
                if length is not None and len(rest) >= length:
                    body = rest[:length]
                    self.buffer = rest[length:]
                    frame = json.loads(body)
                    self.frames.append(frame)
                    continue
            remaining = deadline - time.monotonic()
            ready, _, _ = select.select([self.process.stdout], [], [], remaining)
            if not ready:
                break
            chunk = os.read(self.process.stdout.fileno(), 8192)
            if not chunk:
                break
            self.buffer += chunk
        raise AssertionError(f"timed out waiting for helper frame; got {self.frames!r}")

    def initialize(self):
        self.send({
            "jsonrpc": "2.0",
            "id": 1,
            "method": "initialize",
            "params": {"protocolVersion": 1, "client": "folio-test"},
        })
        result = self.read_until(lambda frame: frame.get("id") == 1)
        assert result["result"]["protocolVersion"] == 1
        assert result["result"]["capabilities"]["readOnly"] is True
        assert result["result"]["capabilities"]["editProposals"] is True
        return result

    def close(self):
        if self.process.poll() is None:
            self.process.stdin.close()
            try:
                self.process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                self.process.kill()
                self.process.wait(timeout=5)
        stderr = self.process.stderr.read().decode(errors="replace")
        assert "fake-token" not in stderr
        assert "wrong-token" not in stderr
        for frame in self.frames:
            encoded = json.dumps(frame)
            assert "fake-token" not in encoded
            assert "wrong-token" not in encoded


def start_message(port, model="fake-model", output=65536, context=262144,
                  generation=1, mode="read-only"):
    text = "hello"
    return {
        "jsonrpc": "2.0",
        "id": 2,
        "method": "assistant/start",
        "params": {
            "generation": generation,
            "mode": mode,
            "profile": profile(port, model, output, context),
            "prompt": "Explain this",
            "attachments": [{
                "id": "selection",
                "kind": "selection",
                "path": "src/main.c",
                "range": {"start": 0, "end": len(text)},
                "bytes": len(text),
                "generation": 3,
                "sha256": hashlib.sha256(text.encode()).hexdigest(),
                "documentId": 42,
                "baseSha256": hashlib.sha256(text.encode()).hexdigest(),
                "text": text,
            }],
        },
    }


def main():
    if len(sys.argv) != 2:
        raise SystemExit("usage: test_assistant_host.py /path/to/folio-assistant-host")
    executable = sys.argv[1]
    provider = subprocess.Popen(
        [sys.executable, str(PROVIDER), "--port", "0"],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
    )
    try:
        line = provider.stdout.readline().strip()
        assert line.startswith("PORT ")
        port = int(line.split()[1])

        helper = Helper(executable)
        try:
            helper.initialize()
            helper.send({
                "jsonrpc": "2.0",
                "id": 2,
                "method": "assistant/test",
                "params": {"profile": profile(port)},
            })
            result = helper.read_until(lambda frame: frame.get("id") == 2)
            assert result["result"] == {"ok": True, "modelVerified": True}
        finally:
            helper.close()

        helper = Helper(executable)
        try:
            helper.initialize()
            helper.send(start_message(port))
            done = helper.read_until(
                lambda frame: frame.get("method") == "assistant/done")
            assert done["params"]["finishReason"] == "stop"
            assert done["params"]["usage"] == {
                "inputTokens": 3,
                "outputTokens": 2,
            }
            text = "".join(
                frame["params"]["text"]
                for frame in helper.frames
                if frame.get("method") == "assistant/delta"
            )
            assert text == "hello world"
            result = helper.read_until(lambda frame: frame.get("id") == 2)
            assert result["result"]["finishReason"] == "stop"
        finally:
            helper.close()

        helper = Helper(executable)
        try:
            helper.initialize()
            helper.send(start_message(
                port, model="fake-edit", mode="edit-proposal"))
            done = helper.read_until(
                lambda frame: frame.get("method") == "assistant/done")
            assert done["params"]["finishReason"] == "stop"
            text = "".join(
                frame["params"]["text"]
                for frame in helper.frames
                if frame.get("method") == "assistant/delta"
            )
            proposal = json.loads(text)
            assert proposal["version"] == 1
            assert proposal["edits"][0]["documentId"] == 42
            assert proposal["edits"][0]["expectedText"] == "hello"
            assert proposal["edits"][0]["replacement"] == "hello from Folio"
        finally:
            helper.close()

        helper = Helper(executable, token="wrong-token")
        try:
            helper.initialize()
            helper.send(start_message(port))
            error = helper.read_until(
                lambda frame: frame.get("method") == "assistant/error")
            assert error["params"]["message"] == "Provider authentication failed"
        finally:
            helper.close()

        helper = Helper(executable)
        try:
            helper.initialize()
            helper.send(start_message(port, model="fake-malformed"))
            error = helper.read_until(
                lambda frame: frame.get("method") == "assistant/error")
            assert "malformed" in error["params"]["message"]
        finally:
            helper.close()

        helper = Helper(executable)
        try:
            helper.initialize()
            helper.send(start_message(port, model="fake-large", output=1024))
            error = helper.read_until(
                lambda frame: frame.get("method") == "assistant/error")
            assert error["params"]["message"] == "Assistant output limit reached"
        finally:
            helper.close()

        helper = Helper(executable)
        try:
            helper.initialize()
            helper.send(start_message(port, model="fake-hang"))
            time.sleep(0.25)
            helper.send({
                "jsonrpc": "2.0",
                "method": "assistant/cancel",
                "params": {"requestId": 2, "generation": 1},
            })
            done = helper.read_until(
                lambda frame: frame.get("method") == "assistant/done",
                timeout=3,
            )
            assert done["params"]["finishReason"] == "cancelled"
        finally:
            helper.close()

        helper = Helper(executable)
        try:
            initialized = helper.initialize()
            refs = initialized["result"]["capabilities"]["credentialRefs"]
            if "secret-service" in refs:
                helper.send({
                    "jsonrpc": "2.0",
                    "id": 2,
                    "method": "assistant/test",
                    "params": {
                        "profile": profile(
                            port,
                            credential_type="secret-service",
                            credential_name="folio-test-missing-item",
                        )
                    },
                })
                result = helper.read_until(lambda frame: frame.get("id") == 2)
                assert "error" in result
                assert "Secret Service" in result["error"]["message"]
        finally:
            helper.close()
    finally:
        provider.terminate()
        try:
            provider.wait(timeout=5)
        except subprocess.TimeoutExpired:
            provider.kill()
            provider.wait(timeout=5)

    print("assistant host tests passed")


if __name__ == "__main__":
    main()

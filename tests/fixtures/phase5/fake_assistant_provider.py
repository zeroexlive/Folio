#!/usr/bin/env python3
"""Deterministic OpenAI-compatible provider fixture for Phase 5 tests.

It binds only to loopback, never logs credentials or request bodies, and is
not a production assistant helper.
"""

import argparse
import json
import re
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


class Handler(BaseHTTPRequestHandler):
    server_version = "FolioFakeProvider/1"

    def log_message(self, _format, *_args):
        pass

    def send_json(self, status, payload):
        body = json.dumps(payload, separators=(",", ":")).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.path != "/v1/models":
            self.send_json(404, {"error": {"message": "not found"}})
            return
        authorization = self.headers.get("Authorization")
        if authorization is not None and authorization != "Bearer fake-token":
            self.send_json(401, {"error": {"message": "unauthorized"}})
            return
        self.send_json(
            200,
            {
                "data": [
                    {"id": name}
                    for name in (
                        "fake-model",
                        "fake-malformed",
                        "fake-slow",
                        "fake-hang",
                        "fake-large",
                        "fake-edit",
                        "fake-edit-malformed",
                    )
                ]
            },
        )

    def do_POST(self):
        if self.path != "/v1/chat/completions":
            self.send_json(404, {"error": {"message": "not found"}})
            return
        if self.headers.get("Authorization") != "Bearer fake-token":
            self.send_json(401, {"error": {"message": "unauthorized"}})
            return
        try:
            length = int(self.headers.get("Content-Length", "0"))
        except ValueError:
            length = 0
        if length <= 0 or length > 262144:
            self.send_json(413, {"error": {"message": "request too large"}})
            return
        try:
            request = json.loads(self.rfile.read(length))
        except (UnicodeDecodeError, json.JSONDecodeError):
            self.send_json(400, {"error": {"message": "invalid json"}})
            return
        model = request.get("model")
        if model not in {
            "fake-model",
            "fake-malformed",
            "fake-slow",
            "fake-hang",
            "fake-large",
            "fake-edit",
            "fake-edit-malformed",
        }:
            self.send_json(404, {"error": {"message": "model not found"}})
            return

        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Cache-Control", "no-cache")
        self.end_headers()
        if model == "fake-hang":
            time.sleep(5)
        if model == "fake-large":
            chunk = {"choices": [{"delta": {"content": "x" * 5000}}]}
            self.wfile.write(
                b"data: " + json.dumps(chunk, separators=(",", ":")).encode() + b"\n\n"
            )
            self.wfile.write(b"data: [DONE]\n\n")
            return
        if model == "fake-malformed":
            self.wfile.write(b"data: {not-json}\n\n")
            return
        if model in {"fake-edit", "fake-edit-malformed"}:
            if model == "fake-edit-malformed":
                text = "Here is an edit you could make."
            else:
                content = request["messages"][-1]["content"]
                match = re.search(
                    r"Document ID: (\d+)\nDocument generation: (\d+)\n"
                    r"Path: ([^\n]+)\nBytes: \d+\nRange: (\d+)-(\d+)\n"
                    r"SHA-256: [0-9a-f]{64}\nBase SHA-256: ([0-9a-f]{64})\n"
                    r"---\n(.*?)\n--- End attachment ---",
                    content,
                    re.DOTALL,
                )
                if not match:
                    text = "missing attachment metadata"
                else:
                    expected = match.group(7)
                    replacement = (
                        expected.replace("hello", "hello from Folio", 1)
                        if "hello" in expected
                        else expected + " edited"
                    )
                    text = json.dumps(
                        {
                            "version": 1,
                            "summary": "Update greeting",
                            "edits": [
                                {
                                    "documentId": int(match.group(1)),
                                    "generation": int(match.group(2)),
                                    "path": match.group(3),
                                    "baseSha256": match.group(6),
                                    "start": int(match.group(4)),
                                    "end": int(match.group(5)),
                                    "expectedText": expected,
                                    "replacement": replacement,
                                    "rationale": "Make the greeting explicit",
                                }
                            ],
                        },
                        separators=(",", ":"),
                    )
            midpoint = len(text) // 2
            chunks = [
                {"choices": [{"delta": {"content": text[:midpoint]}}]},
                {"choices": [{"delta": {"content": text[midpoint:]}}]},
                {
                    "choices": [{"delta": {}, "finish_reason": "stop"}],
                    "usage": {"prompt_tokens": 3, "completion_tokens": 2},
                },
            ]
            for chunk in chunks:
                self.wfile.write(
                    b"data: "
                    + json.dumps(chunk, separators=(",", ":")).encode()
                    + b"\n\n"
                )
                self.wfile.flush()
            self.wfile.write(b"data: [DONE]\n\n")
            return
        chunks = [
            {"choices": [{"delta": {"content": "hello "}}]},
            {"choices": [{"delta": {"content": "world"}}]},
            {
                "choices": [{"delta": {}, "finish_reason": "stop"}],
                "usage": {"prompt_tokens": 3, "completion_tokens": 2},
            },
        ]
        for chunk in chunks:
            if model == "fake-slow":
                time.sleep(0.05)
            self.wfile.write(
                b"data: " + json.dumps(chunk, separators=(",", ":")).encode() + b"\n\n"
            )
            self.wfile.flush()
        self.wfile.write(b"data: [DONE]\n\n")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", type=int, default=0)
    args = parser.parse_args()
    server = ThreadingHTTPServer(("127.0.0.1", args.port), Handler)
    print(f"PORT {server.server_address[1]}", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()

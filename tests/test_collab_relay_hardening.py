#!/usr/bin/env python3
import base64
import importlib.util
import json
import os
import socket
import sqlite3
import subprocess
import sys
import tempfile
import time

HOST = sys.argv[1]
RELAY = sys.argv[2]
ROOM_KEY = base64.b64encode(bytes(range(32))).decode()
OWNER = "owner-token-0123456789abcdef"
EDITOR = "editor-token-0123456789abcdef"
EDITOR2 = "editor2-token-0123456789abcde"
EXPIRED = "expired-token-0123456789abcde"
AFTER_ROTATION = "rotated-token-0123456789abcd"

sys.argv = ["test_collab_host.py", HOST, RELAY]
spec = importlib.util.spec_from_file_location(
    "collab_host_test",
    os.path.join(os.path.dirname(__file__), "test_collab_host.py"))
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)


class Helper(module.Helper):
    def __init__(self, name, env=None):
        self.env = env
        super().__init__(name)

    # module.Helper does not accept env; override process creation by
    # restarting with env when requested.
    def start2(self, url, room, role, token, key=ROOM_KEY, epoch=1):
        if self.env:
            self.close()
            env = dict(os.environ)
            env.update(self.env)
            self.proc = subprocess.Popen(
                [HOST], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                stderr=subprocess.PIPE, env=env)
            import threading
            self.thread = threading.Thread(target=self._reader, daemon=True)
            self.thread.start()
        self.wait_result(self.request("initialize"))
        self.wait_result(self.request("collab/start", {
            "relayUrl": url, "roomId": room, "displayName": self.name,
            "role": role, "authToken": token, "roomKey": key,
            "epoch": epoch,
        }))

    def wait_count(self, predicate, count, timeout=15):
        deadline = time.time() + timeout
        with self.condition:
            while True:
                matches = [m for m in self.messages if predicate(m)]
                if len(matches) >= count:
                    return matches[-1]
                remaining = deadline - time.time()
                if remaining <= 0:
                    raise AssertionError(
                        f"{self.name} timed out waiting count {count}; "
                        f"last={self.messages[-20:]!r}")
                self.condition.wait(remaining)

    def wait_status_count(self, state, count):
        return self.wait_count(
            lambda m: m.get("method") == "collab/status" and
            m.get("params", {}).get("state") == state, count)


def free_port():
    sock = socket.socket()
    sock.bind(("127.0.0.1", 0))
    port = sock.getsockname()[1]
    sock.close()
    return port


class Relay:
    def __init__(self, args):
        self.proc = subprocess.Popen(
            [RELAY] + args, stdout=subprocess.PIPE,
            stderr=subprocess.PIPE, text=True)
        line = self.proc.stdout.readline()
        assert "listening" in line, (line, self.proc.stderr.read())
        self.url = line.rsplit(" ", 1)[1].strip()
        self.port = int(self.url.rsplit(":", 1)[1])

    def stop(self):
        self.proc.terminate()
        try:
            self.proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            self.proc.kill()
            self.proc.wait(timeout=5)


def main():
    helpers = []
    relays = []
    with tempfile.TemporaryDirectory() as tmp:
        try:
            # Non-loopback plain ws:// is refused.
            refused = subprocess.run(
                [RELAY, "--bind", "0.0.0.0", "--port", "0"],
                capture_output=True, text=True, timeout=10)
            assert refused.returncode == 2, refused
            assert "refusing non-loopback" in refused.stderr

            data_dir = os.path.join(tmp, "data")
            audit_log = os.path.join(tmp, "audit.log")
            port = free_port()
            args = ["--bind", "127.0.0.1", "--port", str(port),
                    "--data-dir", data_dir, "--audit-log", audit_log]
            relay = Relay(args)
            relays.append(relay)
            url = f"ws://127.0.0.1:{port}"

            owner = Helper("Owner")
            editor = Helper("Editor")
            helpers += [owner, editor]
            owner.start2(url, "room-hard", "owner", OWNER)
            owner.wait_status("connected")
            owner.wait_result(owner.request("collab/register-invite", {
                "role": "editor", "authToken": EDITOR,
                "expiresInSeconds": 3600, "maxUses": 1}))
            owner.wait_for(lambda m: m.get("method") ==
                           "collab/invite-registered")
            owner.wait_result(owner.request("collab/register-invite", {
                "role": "editor", "authToken": EDITOR2,
                "expiresInSeconds": 3600, "maxUses": 0}))
            owner.wait_result(owner.request("collab/register-invite", {
                "role": "viewer", "authToken": EXPIRED,
                "expiresInSeconds": 1, "maxUses": 0}))
            owner.wait_result(owner.request("collab/share", {
                "docId": "doc-main", "displayPath": "src/main.c",
                "text": "persistent\n"}))
            editor.start2(url, "room-hard", "editor", EDITOR)
            editor.wait_status("connected")
            editor.wait_result(editor.request("collab/map",
                                              {"docId": "doc-main"}))
            editor.wait_remote("persistent\n")

            # Audit metadata exists and contains no tokens or plaintext.
            time.sleep(0.2)
            audit = open(audit_log).read()
            assert "room_created" in audit and "join_ok" in audit
            assert OWNER not in audit and EDITOR not in audit
            assert "persistent" not in audit
            db_path = os.path.join(data_dir, "relay.sqlite3")
            assert oct(os.stat(db_path).st_mode)[-3:] == "600"

            # Restart: room, invites, docs, and encrypted updates persist.
            for helper in helpers:
                helper.close()
            helpers.clear()
            relay.stop()
            relays.clear()
            time.sleep(1.2)  # let the short-lived invite expire
            relay = Relay(args)
            relays.append(relay)

            owner = Helper("Owner")
            editor2 = Helper("Editor2")
            helpers += [owner, editor2]
            owner.start2(url, "room-hard", "owner", OWNER)
            owner.wait_status("connected")
            owner.wait_result(owner.request("collab/map",
                                            {"docId": "doc-main"}))
            owner.wait_remote("persistent\n")

            # Max-use invite was consumed by a different sender before restart.
            exhausted = Helper("Exhausted")
            helpers.append(exhausted)
            exhausted.start2(url, "room-hard", "editor", EDITOR)
            exhausted.wait_status("error")

            # Expired invite is rejected after restart.
            expired = Helper("Expired")
            helpers.append(expired)
            expired.start2(url, "room-hard", "viewer", EXPIRED)
            expired.wait_status("error")

            editor2.start2(url, "room-hard", "editor", EDITOR2)
            editor2.wait_status("connected")
            editor2.wait_result(editor2.request("collab/map",
                                                {"docId": "doc-main"}))
            editor2.wait_remote("persistent\n")

            # Revoke the connected editor; reconnect with same invite fails.
            peers = owner.wait_for(
                lambda m: m.get("method") == "collab/peers" and
                any(p.get("displayName") == "Editor2"
                    for p in m.get("params", {}).get("peers", [])))
            sender = [p["senderId"] for p in peers["params"]["peers"]
                      if p["displayName"] == "Editor2"][0]
            owner.wait_result(owner.request("collab/revoke-peer",
                                            {"senderId": sender}))
            editor2.wait_status("error")

            # A fresh editor joins, then key rotation moves both to epoch 2.
            editor3 = Helper("Editor3")
            helpers.append(editor3)
            owner.wait_result(owner.request("collab/register-invite", {
                "role": "editor", "authToken": AFTER_ROTATION,
                "expiresInSeconds": 3600, "maxUses": 0}))
            editor3.start2(url, "room-hard", "editor", AFTER_ROTATION)
            editor3.wait_status("connected")
            editor3.wait_result(editor3.request("collab/map",
                                                {"docId": "doc-main"}))
            editor3.wait_remote("persistent\n")
            owner.wait_result(owner.request("collab/rotate-key"))
            rotated = owner.wait_for(
                lambda m: m.get("method") == "collab/key-rotated")
            new_key = rotated["params"]["roomKey"]
            assert rotated["params"]["epoch"] == 2
            assert new_key != ROOM_KEY
            editor3.wait_for(lambda m: m.get("method") == "collab/key-rotated" and
                             m.get("params", {}).get("epoch") == 2)
            owner.wait_result(owner.request("collab/local-edit", {
                "docId": "doc-main", "text": "persistent rotated\n"}))
            editor3.wait_remote("persistent rotated\n")

            # Old key/epoch invite code no longer joins.
            stale = Helper("Stale")
            helpers.append(stale)
            stale.start2(url, "room-hard", "editor", AFTER_ROTATION,
                         key=ROOM_KEY, epoch=1)
            stale.wait_status("error")

            # New key/epoch joins and receives resent history.
            fresh = Helper("Fresh")
            helpers.append(fresh)
            fresh.start2(url, "room-hard", "editor", AFTER_ROTATION,
                         key=new_key, epoch=2)
            fresh.wait_status("connected")
            fresh.wait_result(fresh.request("collab/map",
                                            {"docId": "doc-main"}))
            fresh.wait_remote("persistent rotated\n")

            # Retention pruning removes old audit rows on restart.
            for helper in helpers:
                helper.close()
            helpers.clear()
            relay.stop()
            relays.clear()
            db = sqlite3.connect(db_path)
            db.execute("INSERT INTO audit(ts,event,room_id) VALUES(1,'old','x')")
            db.execute("UPDATE updates SET created_at=1")
            db.commit()
            db.close()
            relay = Relay(args + ["--retention-days", "1",
                                  "--update-retention-days", "1"])
            relays.append(relay)
            db = sqlite3.connect(db_path)
            assert db.execute(
                "SELECT count(*) FROM audit WHERE event='old'").fetchone()[0] == 0
            assert db.execute("SELECT count(*) FROM updates").fetchone()[0] == 0
            db.close()

            # Room deletion removes relay state and disconnects peers.
            owner = Helper("Owner")
            helpers.append(owner)
            owner.start2(url, "room-hard", "owner", OWNER, key=new_key, epoch=2)
            owner.wait_status("connected")
            owner.wait_result(owner.request("collab/delete-room"))
            owner.wait_for(lambda m: m.get("method") == "collab/room-deleted")
            time.sleep(0.3)
            db = sqlite3.connect(db_path)
            assert db.execute(
                "SELECT count(*) FROM rooms WHERE room_id='room-hard'"
            ).fetchone()[0] == 0
            db.close()
            relay.stop()
            relays.clear()

            # TLS: self-signed cert for localhost, verified via CA file.
            cert = os.path.join(tmp, "cert.pem")
            key = os.path.join(tmp, "key.pem")
            subprocess.run([
                "openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes",
                "-keyout", key, "-out", cert, "-days", "1",
                "-subj", "/CN=localhost",
                "-addext", "subjectAltName=DNS:localhost,IP:127.0.0.1",
            ], check=True, capture_output=True)
            os.chmod(key, 0o600)
            tls_port = free_port()
            relay = Relay(["--bind", "127.0.0.1", "--port", str(tls_port),
                           "--tls-cert", cert, "--tls-key", key])
            relays.append(relay)
            assert relay.url.startswith("wss://")
            tls_owner = Helper("TLS Owner",
                               env={"FOLIO_COLLAB_CA_FILE": cert})
            helpers.append(tls_owner)
            tls_owner.start2(f"wss://localhost:{tls_port}", "room-tls",
                             "owner", OWNER)
            tls_owner.wait_status("connected")

            print("collaboration relay hardening tests passed")
        finally:
            for helper in helpers:
                helper.close()
            for relay in relays:
                relay.stop()


if __name__ == "__main__":
    main()

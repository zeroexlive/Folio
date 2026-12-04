# Folio collaboration relay

`folio-collab-relay` is the optional self-hostable relay for Folio
collaboration. Document and presence payloads are end-to-end encrypted by
`folio-collab-host`; the relay stores and forwards opaque ciphertext. It
still sees room/document/sender IDs, roles, timing, message sizes, and peer
addresses, so treat relay metadata as sensitive.

## Local use

Build with `-DFOLIO_COLLAB_HOST=ON` (or `scripts/build.sh`), then run:

```sh
folio-collab-relay --bind 127.0.0.1 --port 8765 --data-dir ~/.local/state/folio-collab-relay
```

Use `ws://127.0.0.1:8765` in Folio. Plain `ws://` is accepted by the helper
only for loopback hosts.

## Self-hosted wss:// service

Non-loopback binds require TLS unless the operator explicitly passes
`--allow-insecure-nonloopback` (not recommended; invite auth tokens would
cross the network in clear text even though document payloads remain
encrypted).

```sh
folio-collab-relay \
  --bind 0.0.0.0 --port 8765 \
  --data-dir /var/lib/folio-collab-relay \
  --tls-cert /etc/folio-collab-relay/fullchain.pem \
  --tls-key /etc/folio-collab-relay/privkey.pem \
  --retention-days 90
```

Use `wss://relay.example:8765` in Folio. The private key must have mode
`0600` or stricter and be readable by the relay user. For a private CA or
self-signed certificate, set `FOLIO_COLLAB_CA_FILE=/path/to/ca.pem` in the
environment that launches Folio; hostname verification remains enabled.

The installed systemd unit is `folio-collab-relay.service`, with a
`folio-collab` system user from the installed sysusers file. Install the
certificate/key under `/etc/folio-collab-relay/` owned by that user before
enabling the unit. Put the relay behind a firewall or reverse proxy rate
limits appropriate for the deployment; the relay also enforces connection,
message, byte, queue, room, participant, document, invite, and update-log
caps, plus per-address failed-join throttling.

## Persistence, retention, and deletion

With `--data-dir`, the relay creates a `0700` directory and a `0600`
SQLite database (`relay.sqlite3`, WAL mode) containing:

- room IDs, owner/invite token hashes (never tokens), roles, epochs;
- invite expiry, max-use, revocation, and sender-use records;
- shared document IDs/display paths and encrypted update payloads;
- audit metadata (time, event, room, role, sender, peer address, detail).

`--retention-days N` (default 90) prunes audit rows, long-expired/revoked
invites, and rooms idle with no participants for longer than the window.
`--update-retention-days N` additionally prunes encrypted update history;
the default `0` retains updates until room deletion or key rotation,
because pruning CRDT history can prevent late joiners from converging.

Owner actions in Folio can revoke a participant, rotate the room key
(epoch), and delete the room. Rotation distributes a new room key to
connected participants encrypted under the old key, purges old-epoch relay
history, and resends current document history under the new epoch.
Disconnected participants need a new invite code after rotation. Deleting
a room removes its relay database rows and disconnects participants.
Invite codes contain the room key and auth token: treat them as secrets.
Folio invites expire after 7 days by default.

## Backup and restore

Stop the relay (or use SQLite online backup) and copy the data directory:

```sh
sqlite3 /var/lib/folio-collab-relay/relay.sqlite3 \
  ".backup '/var/backups/folio-collab-relay.sqlite3'"
```

Restore by stopping the relay, replacing `relay.sqlite3` in the data
directory, removing stale `relay.sqlite3-wal`/`-shm` files, restoring
ownership to the relay user and mode `0600`, then starting the relay.
Backups contain encrypted payloads and metadata, not room keys or tokens,
but should still be protected as sensitive operational data.

## Audit log file

`--audit-log FILE` appends the same metadata-only audit events as JSON
lines with mode `0600`. Rotate it with the system log rotator; the relay
opens it per event, so rotation does not require a restart.

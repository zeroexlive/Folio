# Phase 5 design: real collaboration

Date: 2026-12-04
Status: design baseline; Phase 5.0 protocol spikes and the Phase 5.3-5.4
collaboration slices are implemented.

Phase 5 adds the live-collaboration elements shown in the
reference only when they are backed by real, explicitly configured services.
Folio must not show fake teammates, cursors, avatars, model names, token
or a Go Live state.

## Goals

- Keep the editor native, fast, and ultra-lightweight when the feature is
  disabled or unused.
- Make every code-egress and sharing decision visible and revocable.
- Support self-hostable collaboration without exposing the host filesystem,
  terminal, secrets, or Git credentials.
- Treat peer output as untrusted input.
- Preserve local editing, session recovery, and Git behavior when a service
  fails or disconnects.

## Non-goals for the first implementation

- A Folio-operated collaboration cloud.
- Automatic workspace indexing or background upload.
- Shared terminals, tasks, language servers, debugging, or arbitrary files.
- Voice, video, screen sharing, or external avatar fetching.
- Claiming VS Code Live Share compatibility.

## Architecture

Network, cryptography, and CRDT code stay out of the editor process
and out of UltraLite startup:

```text
Folio UI
  documents, consent, presence rendering
      | stdio JSON-RPC, length-prefixed and bounded
      +-- folio-collab-host (optional, on demand)
            CRDT state, WSS transport, room cryptography, reconnect

folio-relay (separate optional service)
  room membership, encrypted update log, presence fan-out, retention
```

Build and packaging rules:

- Add a `FOLIO_COLLAB_HOST` option, defaulting to `OFF` until its first
  verified slice lands.
- Package helpers separately where the distribution format permits.
- The UI may contain the small client state machines, but it must not link
  TLS, WebSocket, or CRDT libraries.
- No helper starts at Folio startup. A collaboration helper runs only
  while joining or hosting a room.
- If the helper is absent, the presence controls remain hidden.
- Helpers receive document data only through IPC. They do not scan the
  workspace and do not inherit broad filesystem authority from Folio.
- Apply resource limits and, where available, Landlock/seccomp restrictions.
  Process separation alone must not be described as a sandbox.

### Helper IPC

Use the same broad framing style as Folio's LSP client:

- JSON-RPC 2.0 messages with `Content-Length` headers over stdio.
- A versioned `initialize` handshake returning protocol version and explicit
  capabilities. Unknown major versions fail closed.
- Monotonic request IDs, cancellation notifications, and generation tags so
  stale responses cannot update a newer request, document, or room.
- Maximum frame size of 1 MiB. Larger context and snapshots are chunked into
  bounded messages with total byte limits.
- Bounded inbound and outbound queues. Collaboration updates may not be
  dropped.
- Structured errors with a stable code, user-safe message, and retryability.
  Credentials are never copied into logs.

## Collaboration

### Scope

The first collaboration slice shares explicitly selected text documents in a
room. It does not share a whole filesystem by default.

Deferred until the document protocol is proven:

- File creation, rename, and deletion.
- Binary documents and large files above Folio's document limit.
- Terminals, tasks, debugging, language servers, and Git operations.
- Guest access to the host's local paths or credentials.

A shared document has a room-scoped UUID and a display path. The display path
is not authority to read or write a local file. Each participant maps it to a
local document only through explicit local action. Saving remains a local,
manual operation; collaboration never commits or pushes to Git.

### CRDT choice

Use a sequence CRDT for text so concurrent and offline edits converge without
a central transform authority. Before implementation, run a recorded spike
comparing an existing C-accessible CRDT such as Automerge with a small
Fugue/RGA implementation.

The spike must measure:

- License and notice requirements.
- Helper binary size and idle/active RSS.
- Metadata overhead for a 1 MiB document and 10,000 edits.
- Snapshot, incremental update, state-vector, and compaction behavior.
- Convergence under randomized concurrent edits, duplication, reordering,
  partition, and reconnect.
- Fuzz resistance and malformed-update handling.

Folio should not write a custom CRDT merely to avoid a dependency, and should
not adopt a library that breaks the lightweight or licensing constraints.

### Relay and transport

The relay is a separate, self-hostable service using WebSocket over TLS and
SQLite for room metadata and encrypted update logs. It performs no code
execution and cannot read document or presence payloads when end-to-end
encryption is enabled.

Protocol requirements:

- Versioned room, membership, snapshot, update, acknowledgement, presence,
  and error messages.
- Maximum message, snapshot, queue, participant, and document counts.
- Per-room and per-connection rate limits.
- Idempotent update IDs and replay protection.
- State-vector or version-summary exchange on reconnect.
- Bounded offline queue: initially 4 MiB or 10,000 operations per room.
  When full, shared editing pauses with a clear warning instead of dropping
  operations.
- Snapshot compaction with explicit retention and room deletion controls.
- Backpressure that never blocks local typing in unshared documents.

Initial room limits are eight participants and ten shared documents. These
are product limits to validate, not claims about relay capacity.

### Identity, invites, and roles

The first identity model is invite-based and self-hostable:

- The owner creates an invite with role, expiry, and maximum uses.
- Invite tokens contain at least 256 bits of randomness. The relay stores
  only a hash.
- Each device generates a signing key. Joining binds the display name,
  device public key, role, and room membership.
- Membership changes are signed by an owner device and verified by clients;
  the relay also enforces role permissions.
- Roles are `owner`, `editor`, and `viewer`. Viewers cannot submit document
  updates. Only owners can invite, revoke, change roles, or delete the room.
- Optional OIDC identity can be added later for hosted deployments. It is not
  required to use a self-hosted relay.

Invite links are secrets. They must not be logged, placed in shell history,
or included in crash reports. Folio warns before copying or opening one.

### End-to-end encryption

End-to-end encryption is the default design:

- Each room epoch has a random symmetric key carried only in the invite.
- Document updates, snapshots, and presence use XChaCha20-Poly1305 with a
  random nonce and authenticated data binding room, document, epoch, sender,
  and sequence.
- The relay sees room IDs, connection timing, IP addresses, message sizes,
  roles, and retention metadata. The UI and relay documentation must disclose
  this metadata exposure.
- Revoking a participant rotates the room epoch and key. Remaining
  participants receive the new key through owner-signed membership updates;
  the revoked participant cannot read later epochs. Content already received
  cannot be clawed back.
- Losing every owner device and invite key can make a room unrecoverable.
  Folio must say so before the owner relies on it.

If implementation constraints force a non-E2EE prototype, it must be labelled
as a trusted-relay prototype and must not ship as the default collaboration
mode.

### Presence

Presence is ephemeral and encrypted with the room epoch:

- Display name, initials, deterministic color, active shared document,
  cursor anchor, selection range, and typing state.
- Cursor and selection use CRDT relative positions, not raw byte offsets.
- Updates are throttled to at most two per second per participant and expire
  after ten seconds without refresh.
- No external avatar URL is fetched by default. Initials are the avatar.
- Presence never appears for a participant who is not currently connected.

### Disk and Git conflicts

Remote operations apply to the shared buffer as a separate undo group from
local typing. They mark the buffer dirty but do not save it.

If the underlying local file changes externally while shared, Folio pauses
sync for that document and offers explicit choices: reload from disk into the
shared document, keep the shared copy and overwrite on manual save, or detach
the local file from the room. It does not merge disk, Git, and CRDT state
silently.

Branch checkout, commit, pull, and push remain local Git actions. Other
participants see only shared buffer changes, not the actor's repository state.

## User interface

Collaboration controls appear only when the helper exists.

Collaboration states:

- Not in a room: Share and Join actions only when configured.
- Hosting or joined: room name, role, participant initials, connection state,
  shared documents, invite/revoke controls for owners, and Leave.
- Reconnecting or offline queue full: local state and paused-sync scope are
  explicit.
- Revoked or epoch changed: editing stops until membership is re-established.

All controls require keyboard access, visible focus, text labels in addition
to color, and reduced-motion behavior. Presence colors are never the only
identity signal.

## Performance budgets

Phase 5 must preserve the existing editor budgets:

- Disabled or unused: no helper process, no network connection, and no
  measurable UltraLite startup or idle-memory regression.
- Collaboration helper active: target at most 24 MiB RSS for ten documents
  and eight participants.
- Presence updates do not force continuous redraw when nothing
  visible changed.
- Applying remote operations to a 1 MiB document must not block input for
  more than one frame budget; larger work is chunked or rejected by limit.

These are gates to measure, not current results.

## Threat model

| Threat | Required response |
| --- | --- |
| Credential leaks through logs or argv | Credential references only, helper lookup, redacted errors |
| Relay reads documents | E2EE by default, metadata exposure disclosed |
| Viewer submits writes | Relay role enforcement plus client membership verification |
| Invite is replayed or leaked | Expiry, use limit, hashed storage, revocation and epoch rotation |
| Peer sends malformed or huge updates | Schema validation, size/rate limits, fuzzing, bounded queues |
| Shared path escapes workspace | Room document IDs separate from local paths, explicit local mapping |
| Disconnect duplicates or loses edits | Idempotent updates, state summaries, bounded offline queue |

## Implementation slices

### 5.0 Spikes and protocol fixtures

- Prototype helper IPC with a fake relay.
- Record CRDT and TLS/WebSocket dependency evaluations.
- Define versioned JSON schemas and malformed-input fixtures.

Exit gate: dependency, license, size, and memory decisions are recorded.

Phase 5.0 result: bounded helper IPC, schemas/fixtures, and a fake relay
are implemented and tested. Decisions and local measurements are
recorded in `PHASE5-DEPENDENCY-EVALUATION.md`. Automerge and libwebsockets
still require minimal-build size/memory measurement before production use.

### 5.3 Collaboration local prototype

- Two real Folio clients through a local relay.
- Explicitly shared text documents, editor/viewer roles, presence.
- Reconnect and offline queue behavior.

Exit gate: randomized convergence tests and two-client partition/reconnect
tests pass; unauthorized viewer writes are rejected.

Phase 5.3 result: the local prototype is implemented behind
`FOLIO_COLLAB_HOST=ON`. `folio-collab-host` owns the loopback WebSocket
connection, room key, CRDT replicas, presence, reconnect, and bounded
offline queue; `folio-collab-relay` is loopback-only and in-memory. The
Folio panel creates a room and shares the current document, or joins with an
invite code and maps the first shared document onto the current buffer.
Owner/editor/viewer roles are enforced by the relay, and viewer updates are
also rejected by the helper. Document and presence payloads use
XChaCha20-Poly1305 with room/document/sender/update authenticated data; the
relay sees room, document, sender, timing, size, and role metadata and must
be treated as a trusted local prototype. Invite codes contain the room key
and are secrets. Shared documents are capped at 256 KiB, ten documents and
eight participants per room. Remote edits mark buffers dirty, use the
bulk-edit snapshot, and never save, commit, or push automatically. External
disk changes pause remote application for the mapped document.

Automerge was not adopted for this slice: the reference VM has no Cargo or
Rust toolchain, and automerge-c requires Cargo, CMake, CMocka, Doxygen, and
Ninja to build/install. No prebuilt C library was available to measure, so
claiming its size or memory would be unsupported. Phase 5.3 therefore uses a
bounded Folio-owned run-based RGA behind the `collab_crdt` API. Concurrent
runs stay contiguous, deletes tombstone ranges, missing anchors/targets are
retained pending, and duplicate/reordered operations converge in randomized
tests. This does not close the production CRDT decision; Automerge remains
the candidate to measure before a non-local collaboration release.

Verification: ASan/UBSan and normal GUI passed 20/20 tests; UltraLite passed
18/18 with collaboration helper/relay integration excluded and measured
22,112 KiB RSS / 16,285 KiB PSS with no libwebsockets/libsodium mapping.
The connected collaboration helper measured 8,768 KiB RSS / 4,563 KiB PSS;
the relay measured 8,624 KiB RSS / 4,436 KiB PSS. Automated two-client
tests use two real helper processes through the relay plus a raw viewer
WebSocket client; interactive two-Folio-window use is implemented in the UI
but was not GUI-automated.

### 5.4 Self-hostable relay hardening

- Invite lifecycle, revocation, epoch rotation, retention, room deletion.
- Rate limits, audit metadata, backup/restore documentation.
- Packaging and clean install/remove tests for helpers and relay.

Exit gate: security review of auth, crypto, path handling, and resource limits.

Phase 5.4 result: the relay is self-hostable behind the same
`FOLIO_COLLAB_HOST=ON` option. Plain ws:// is loopback-only in both helper
and relay; non-loopback binds require wss:// TLS unless the operator
explicitly overrides, and the TLS private key must be mode 0600 or
stricter. `FOLIO_COLLAB_CA_FILE` supports private CAs without disabling
hostname verification. With `--data-dir`, a 0700 directory holds a 0600
SQLite database with room/invite token hashes, invite expiry/max-use/
revocation/sender-use records, document metadata, encrypted updates, and
metadata-only audit events; `--audit-log` appends the same audit events as
JSON lines. Retention prunes audit rows, long-expired/revoked invites, and
idle empty rooms; update-history pruning is opt-in because it can break
late-join convergence. Owner UI actions revoke participants, rotate the
room key/epoch (new key distributed to connected peers encrypted under the
old key, old relay history purged, current history resent), and delete the
room. Folio invites expire after 7 days and carry transport/epoch. Relay
caps cover connections, rooms, participants, documents, invites, message
count/bytes, queue bytes, and update-log size, with per-address
failed-join throttling. A systemd unit, sysusers file, relay docs, and a
clean relay-component install/remove test are included; see
`docs/RELAY.md` for backup/restore.

Verification: ASan/UBSan and normal GUI passed 22/22; UltraLite passed
18/18 with helper/relay integration excluded and measured 22,012 KiB RSS /
17,105 KiB PSS with no libwebsockets/libsodium mapping. The connected
helper measured 8,656 KiB RSS / 4,605 KiB PSS; the persistent relay
measured 10,424 KiB RSS / 6,171 KiB PSS. Hardening tests cover
non-loopback refusal, persistence/restart, expiry, max-use, revocation,
rotation with stale-invite rejection, deletion, retention pruning, audit
secret non-disclosure, TLS with a self-signed localhost certificate, and
install/remove. No hosted relay, OIDC, or Automerge adoption is included.

### 5.5 Optional extensions

Only after the above gates: shared file-tree operations, OIDC, or a hosted
relay. Each requires its own permission and privacy review.

Phase 5.5 result: the review is recorded in
`docs/PHASE5-5-OPTIONAL-EXTENSIONS-REVIEW.md`. Shared file-tree sync is
no-go; OIDC is deferred; a hosted relay is no-go until license and
operations decisions are made. No optional extension was implemented in
this phase.

Multi-document mapping update: the collaboration panel now lists every
shared document in the room with mapped/unmapped and dirty state. Joining
still maps the first shared document onto the current buffer; further
shared documents are mapped to new tabs only when the user requests it,
and unmapping is local only (the document remains shared in the room).
Local edits, remote text, presence, and viewer read-only state are tracked
per mapped document, up to the existing ten-document room limit. The
helper event loop also services libwebsockets non-blockingly so idle relay
connections cannot starve stdin IPC.

## Decisions and defaults

Defaults chosen by this design:

- Self-hostable relay; no Folio cloud dependency.
- Invite identity first; OIDC later.
- End-to-end encryption by default.
- Initials instead of fetched avatars.

Decisions Lucas should confirm before implementation:

1. Whether a hosted relay is ever desired, or self-hosting is the only target.
2. Whether invite-only identity is sufficient for the first release.
3. Whether E2EE is mandatory even if it delays collaboration.

Until those choices are made, Phase 6 polish can proceed without blocking on
Phase 5 implementation.

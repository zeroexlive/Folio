# Phase 5 design: real assistant and collaboration

Date: 2026-12-04
Status: design baseline; Phase 5.0 protocol spikes, the Phase 5.1
read-only assistant slice, and Phase 5.2 assistant edit review are
implemented. Collaboration is not implemented.

Phase 5 adds the assistant and live-collaboration elements shown in the
reference only when they are backed by real, explicitly configured services.
Folio must not show fake teammates, cursors, avatars, model names, token
counts, or a Go Live state.

## Goals

- Keep the editor native, fast, and ultra-lightweight when both features are
  disabled or unused.
- Make every code-egress and sharing decision visible and revocable.
- Support local and remote assistant providers without tying Folio to one
  vendor.
- Support self-hostable collaboration without exposing the host filesystem,
  terminal, secrets, or Git credentials.
- Treat provider and peer output as untrusted input.
- Preserve local editing, session recovery, and Git behavior when a service
  fails or disconnects.

## Non-goals for the first implementation

- A Folio-operated model or collaboration cloud.
- Automatic workspace indexing or background upload.
- Assistant shell, filesystem, browser, or network tools.
- Assistant edits applied without review.
- Shared terminals, tasks, language servers, debugging, or arbitrary files.
- Voice, video, screen sharing, or external avatar fetching.
- Claiming VS Code Live Share or full agent compatibility.

## Architecture

Network, provider, cryptography, and CRDT code stay out of the editor process
and out of UltraLite startup:

```text
Folio UI
  documents, consent, context preview, edit review, presence rendering
      | stdio JSON-RPC, length-prefixed and bounded
      +-- folio-assistant-host (optional, on demand)
      |     provider adapters, TLS, credential lookup, streaming
      |
      +-- folio-collab-host (optional, on demand)
            CRDT state, WSS transport, room cryptography, reconnect

folio-relay (separate optional service)
  room membership, encrypted update log, presence fan-out, retention
```

Build and packaging rules:

- Add separate `FOLIO_ASSISTANT_HOST` and `FOLIO_COLLAB_HOST` options, both
  defaulting to `OFF` until their first verified slices land.
- Package helpers separately where the distribution format permits.
- The UI may contain the small client state machines, but it must not link
  TLS, provider SDKs, WebSocket, or CRDT libraries.
- No helper starts at Folio startup. An assistant helper starts on the first
  configured request and exits after an idle timeout or when disabled. A
  collaboration helper runs only while joining or hosting a room.
- If a helper is absent, Settings explains that the optional component is not
  installed. The floating assistant and presence controls remain hidden.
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
  bounded attachments with total byte limits.
- Bounded inbound and outbound queues. Streaming deltas may be coalesced for
  display, but edit proposals and collaboration updates may not be dropped.
- Structured errors with a stable code, user-safe message, and retryability.
  Provider response bodies and credentials are never copied into logs.

## Assistant

### Provider model

The first adapter is an OpenAI-compatible chat-completions endpoint because it
covers both hosted providers and local servers such as Ollama or LM Studio.
This is a transport choice, not a claim that every compatible server behaves
identically.

A provider profile contains only non-secret configuration:

- Display name and adapter type.
- Base URL and model identifier.
- Credential reference type and name.
- Optional context, output, timeout, and spending limits.
- Whether the endpoint is local or remote.

Rules:

- Remote endpoints require HTTPS with certificate verification.
- Plain HTTP is allowed only for loopback and only after an explicit warning.
- Redirects are limited and may not downgrade HTTPS or change to an unrelated
  host without failing the request.
- Model discovery is optional. A manually entered model always remains
  possible because provider catalogs differ.
- Anthropic, Gemini, and Agent Client Protocol adapters can be added behind
  the same Folio event model later; they are not required for the first slice.
- The UI shows the configured provider and model exactly as configured. It
  does not invent a Folio model name.

### Credentials

Secrets never enter Folio settings, session recovery, command lines, logs, or
IPC context manifests.

Supported credential references, in order of preference:

1. Freedesktop Secret Service item looked up by the assistant helper.
2. An environment-variable name chosen by the user; the helper reads that one
   variable from its inherited environment.
3. No credential, for a local endpoint that does not require one.

The settings UI stores only the reference. It can test a profile without
sending code. Authentication failures identify the profile but do not echo
the credential or provider response body.

### Context and consent

The default request contains the user's prompt and, when present, the current
selection. Nothing else is attached automatically.

Optional attachments are individually selectable:

- Current file or a specified range.
- Diagnostics for the current file.
- Current Git diff.
- Search results or files explicitly chosen by the user.

Before the first request to a remote profile, and whenever attachments change
materially, Folio shows a context manifest containing attachment type,
display path, range, byte count, document generation, and content hash. The
user can inspect the exact text that will be sent. Remembered consent is
scoped to workspace, provider profile, and attachment classes; it never
authorizes new files silently.

Local retrieval, if added, runs locally and returns candidate snippets for
selection. It does not upload an index. Binary files, `.git` internals,
credential-looking filenames, and ignored files are excluded by default, but
the UI must state that filename filtering is not a secret-detection guarantee.

Default limits:

- 256 KiB total context per request.
- 64 KiB streamed output retained per response.
- 120-second request deadline, configurable per profile.
- One active request per assistant panel.

Limits are visible when reached. Folio does not silently truncate an
attachment and then present the result as if the model saw all of it.

### Streaming, usage, and cancellation

The helper normalizes provider streams into `delta`, `usage`, `proposal`,
`done`, and `error` events. The UI batches redraws and preserves partial text
after cancellation or failure, clearly labelled as incomplete.

Token usage is shown only when the provider returns it. Cost is shown only
when the provider returns it or the user configures pricing; estimates are
labelled as estimates. A profile may set a maximum output-token or estimated
cost limit, and the helper stops the request when that limit is reached.

Cancel must close or abort the provider request promptly, discard late
events by request generation, and leave the editor fully usable.

### Edit proposals

The assistant cannot write files. In edit-proposal mode it returns one
strict JSON object that Folio renders as a diff:

- Stable document ID and generation.
- SHA-256 of the base document.
- UTF-8 byte range and exact expected original text. Folio derives and
  checks the expected-text SHA-256 locally; the model is not asked to
  compute a hash for an arbitrary subrange.
- Replacement text and a short rationale.
- At most 64 non-overlapping edits across at most 16 attached documents.

Edits may target only ranges inside an explicitly attached selection, file,
or range. Folio preflights every selected entry before Apply. If any
document changed, the proposal is stale and must be regenerated or manually
copied; Folio does not fuzzy-apply it. Apply allocates every resulting
buffer before modifying any document, so malformed, stale, overlapping, or
multi-file proposals cannot partially apply. Accepted hunks form one undo
group, mark buffers dirty, and do not save automatically. Saving an affected
document invalidates that undo group. Rejecting a proposal changes nothing.

### Tools

Shell, filesystem, browser, and arbitrary network tools are deferred. A later
tool phase requires a separate permission design:

- Read tools limited to explicitly shared workspace paths.
- Every write or command approved individually unless the user creates a
  narrow, revocable rule.
- Canonical path checks, symlink rules, timeouts, output caps, and an audit
  record for each call.
- No access to credential stores, SSH agents, terminal sessions, or files
  outside the workspace by default.

### Transcript privacy

Transcripts live in memory by default and disappear when the panel closes or
Folio exits. Optional local history is opt-in, stored with mode `0600`, and
can be exported or deleted from Settings. The provider profile shows that
remote retention is governed by that provider, not by Folio.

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

Assistant and collaboration controls appear only when the corresponding
helper and configuration exist.

Assistant panel states:

- Not configured, with a Settings action.
- Ready, showing provider, model, attachments, and limits.
- Streaming, with Cancel and partial-output state.
- Proposal review, with per-hunk accept/reject and stale-state handling.
- Error, with retry only when retry cannot duplicate a billable request
  unknowingly.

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
- Assistant helper active: target at most 16 MiB RSS, excluding a local model
  server process.
- Collaboration helper active: target at most 24 MiB RSS for ten documents
  and eight participants.
- Presence and streaming updates do not force continuous redraw when nothing
  visible changed.
- Applying remote operations to a 1 MiB document must not block input for
  more than one frame budget; larger work is chunked or rejected by limit.

These are gates to measure, not current results.

## Threat model

| Threat | Required response |
| --- | --- |
| Provider returns malicious edits or markup | Render as text/diff, validate ranges and base hashes, require review |
| Prompt or attachment contains secrets | Exact context preview, scoped consent, no automatic attachments |
| Credential leaks through logs or argv | Credential references only, helper lookup, redacted errors |
| Relay reads documents | E2EE by default, metadata exposure disclosed |
| Viewer submits writes | Relay role enforcement plus client membership verification |
| Invite is replayed or leaked | Expiry, use limit, hashed storage, revocation and epoch rotation |
| Peer sends malformed or huge updates | Schema validation, size/rate limits, fuzzing, bounded queues |
| Shared path escapes workspace | Room document IDs separate from local paths, explicit local mapping |
| Disconnect duplicates or loses edits | Idempotent updates, state summaries, bounded offline queue |
| Assistant requests tools | No tools in first slice; later per-call permission design |

## Implementation slices

### 5.0 Spikes and protocol fixtures

- Prototype helper IPC with a fake assistant provider and fake relay.
- Record CRDT and TLS/WebSocket dependency evaluations.
- Define versioned JSON schemas and malformed-input fixtures.

Exit gate: dependency, license, size, and memory decisions are recorded.

Phase 5.0 result: bounded helper IPC, schemas/fixtures, a fake provider, and
a fake relay are implemented and tested. Decisions and local measurements are
recorded in `PHASE5-DEPENDENCY-EVALUATION.md`. Automerge and libwebsockets
still require minimal-build size/memory measurement before production use.

### 5.1 Assistant read-only slice

- Provider profile and credential-reference settings.
- OpenAI-compatible streaming adapter for local and remote endpoints.
- Context manifest, exact preview, cancellation, usage, and errors.
- No edit application and no tools.

Exit gate: local fake-provider tests cover streaming, cancellation, limits,
authentication failure, malformed events, and secret non-disclosure.

Phase 5.1 result: `folio-assistant-host` is an optional on-demand helper
using libcurl/OpenSSL and optional libsecret. Folio stores one non-secret
profile at `$XDG_CONFIG_HOME/folio/assistant.json` (mode 0600), shows the
assistant rail item only when the profile and helper exist, and requires
exact-context review before each remote request. The preview shows the exact
provider JSON body, including the system instruction and attachment
wrappers; only the Authorization header is omitted. Attachment paths inside
the workspace are sent workspace-relative. Profile testing uses the
provider `/models` endpoint, so a chat-only endpoint without `/models` can
fail the test even if chat completions would work. Attachments in this slice
are current selection, current file, and current diagnostics; Git-diff and
search-result attachments, remembered consent, multiple profiles, edit
proposals, and tools remain deferred. Fake-provider integration tests cover
profile test, streaming/usage, authentication failure, malformed SSE,
output limit, cancellation, missing Secret Service item, and secret
non-disclosure. Measured helper use during a hanging request was
12,764 KiB RSS / 9,087 KiB PSS; UltraLite remained 22,012 KiB RSS /
17,107 KiB PSS with no libcurl/libsecret mapping.

### 5.2 Assistant edit review

- Structured proposals, stale detection, diff review, undo grouping.
- Multi-file preflight without automatic saving.

Exit gate: stale, overlapping, malformed, and multi-file proposals cannot
partially apply.

Phase 5.2 result: the assistant panel has Ask and Propose edits modes.
Edit mode requires an attached selection, current file, or all open files;
attachment metadata carries document ID, generation, path, byte range, and
base SHA-256 in the exact-context preview. The provider must return one
strict version-1 JSON proposal with exact expected text. Folio validates
UTF-8/control characters, limits, attached ranges, document generation/path/
base hash, expected text, capacity, and overlap; renders a context diff with
per-hunk selection; and applies selected hunks only to dirty buffers as one
undo group. Core tests cover multi-file apply, selected-hunk apply, stale
second-document rejection without partial change, overlap, malformed
markdown, outside-selection, and capacity. Fake-provider host tests cover a
streamed structured proposal. ASan/UBSan and normal GUI passed 18/18;
UltraLite passed 17/17 with helper integration excluded and measured
21,060 KiB RSS / 14,378 KiB PSS. The helper measured 12,888 KiB RSS /
9,335 KiB PSS during a hanging request. No real provider/local model or
successful Secret Service retrieval has been verified yet.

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

Only after the above gates: ACP or additional providers, assistant tools,
shared file-tree operations, OIDC, or a hosted relay. Each requires its own
permission and privacy review.

Phase 5.5 result: the review is recorded in
`docs/PHASE5-5-OPTIONAL-EXTENSIONS-REVIEW.md`. ACP is approved only for an
opt-in fake-agent spike with no filesystem/terminal capabilities and
deny-by-default permissions; additional providers should start with real
OpenAI-compatible conformance verification; general assistant tools and
shared file-tree sync are no-go; OIDC is deferred; a hosted relay is no-go
until license and operations decisions are made. No optional extension was
implemented in this phase.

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

- Assistant first, collaboration second.
- OpenAI-compatible adapter first; no vendor account required.
- No assistant tools or automatic edits.
- Self-hostable relay; no Folio cloud dependency.
- Invite identity first; OIDC later.
- End-to-end encryption by default.
- Initials instead of fetched avatars.

Decisions Lucas should confirm before implementation:

1. Whether a hosted relay is ever desired, or self-hosting is the only target.
2. Whether invite-only identity is sufficient for the first release.
3. Whether E2EE is mandatory even if it delays collaboration.
4. Which provider profile should be tested first against a real account or
   local model server.

Until those choices are made, Phase 6 polish can proceed without blocking on
Phase 5 implementation.

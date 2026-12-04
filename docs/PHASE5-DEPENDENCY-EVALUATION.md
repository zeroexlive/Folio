# Phase 5.0 dependency evaluation

Date: 2026-12-04

This records the dependency decisions needed to start Phase 5 implementation.
It does not add these libraries to Folio yet. Network, TLS, WebSocket,
cryptography, and CRDT code remain confined to optional helper processes;
the editor and UltraLite profile do not link them.

## Decisions

| Area | Decision | Status |
| --- | --- | --- |
| Helper IPC | Folio-owned bounded Content-Length JSON-RPC profile | Implemented in `helper_protocol.c` |
| WebSocket | libwebsockets in `folio-collab-host` and relay, OpenSSL backend by default | Implemented in 5.3 with distribution build |
| Room cryptography | libsodium XChaCha20-Poly1305, Ed25519, and X25519 where needed | XChaCha20-Poly1305 implemented in 5.3 |
| TLS backend | OpenSSL by default; mbedTLS only as a later constrained-device option | Approved |
| CRDT | Automerge C FFI is the leading production candidate, not yet adopted | Not measurable in reference VM; bounded Folio RGA used for 5.3 local prototype |
| JSON | Existing json-c dependency | Retained |
| Relay storage | Existing SQLite dependency | Retained |

Folio still has no project license. The candidate licenses below are
permissive, but distribution still requires Lucas to choose Folio's license
and the project to ship complete third-party notices.

## Local measurements

Measured on the reference VM on 2026-12-04. These are shared-library file
sizes, not resident-memory measurements and not a substitute for measuring a
real helper process.

| Library | Local state | File size |
| --- | --- | ---: |
| OpenSSL libssl 3.0.13 | Present | 696,512 bytes |
| OpenSSL libcrypto 3.0.13 | Present | 5,309,400 bytes |
| libsodium runtime | Present | 355,040 bytes |
| mbedTLS crypto runtime | Present; full TLS/X.509 stack not measured | 489,648 bytes |
| libwebsockets 4.3.3 runtime | Present in Phase 5.3 measurement | 485 KiB shared library |
| Automerge C library | Absent; Cargo/Rust toolchain absent | Not measured |

## WebSocket: libwebsockets

Decision: use libwebsockets for the collaboration helper and relay, subject
to a minimal-build measurement before implementation.

Reasons:

- Pure C client and server library with a nonblocking event loop.
- MIT license.
- Supports OpenSSL and mbedTLS backends. OpenSSL is the Linux default;
  mbedTLS remains an option where memory is more constrained, with explicit
  trust-store and performance testing.

Constraints:

- Pin a maintained release at implementation time and record its commit or
  package version; do not silently accept an old distribution build.
- Build only the WebSocket client/server roles Folio needs. Disable HTTP/2,
  HTTP/3, MQTT, plugins, and unrelated protocols unless a later design needs
  them.
- Enforce message, queue, participant, document, and rate limits in Folio
  protocol code rather than relying on library defaults.
- Measure minimal helper and relay binary size and RSS before 5.3. If the
  minimal build cannot meet the 24 MiB collaboration-helper target, revisit
  the choice before writing production transport code.

Reference: <https://libwebsockets.org/>

## Room cryptography: libsodium

Decision: use libsodium inside the collaboration helper.

Reasons:

- ISC license and a small local runtime library.
- Provides XChaCha20-Poly1305 AEAD with random 192-bit nonces, Ed25519
  signatures, X25519 key exchange, secure randomness, and constant-time
  utilities through one C API.
- Avoids Folio implementing cryptographic primitives or protocol glue from
  low-level OpenSSL APIs.

Constraints:

- Authenticate room, document, epoch, sender, and sequence as AEAD
  additional data.
- Rotate room epoch and key on revocation.
- Zeroize keys and invite secrets after use where the API permits.
- Do not use libsodium as a TLS replacement; transport TLS and room E2EE are
  separate layers.

Reference:
<https://download.libsodium.org/doc/secret-key_cryptography/aead/chacha20-poly1305/xchacha20-poly1305_construction>

## TLS backend

Decision: OpenSSL by default on Linux.

OpenSSL is larger on disk than mbedTLS, but it integrates with the system
trust store and is the default
libwebsockets backend on non-embedded platforms. Because TLS lives only in
optional helpers, its shared-library size does not affect UltraLite startup
or idle memory.

mbedTLS may be evaluated later for constrained ARM packages. That evaluation
must include trust-store provisioning, handshake latency, helper RSS, and
security-update policy; file size alone is not sufficient.

## CRDT: Automerge candidate

Automerge is the leading candidate because its core is Rust, it exposes a C
library, it is MIT licensed, and it provides text CRDT, compressed history,
and a transport-independent sync protocol.

It is not adopted yet. Before 5.3, build the C FFI in a disposable spike and
record:

- Exact Automerge version/commit and Rust toolchain requirement.
- Helper binary size and idle/active RSS.
- Metadata and snapshot size for a 1 MiB document after 10,000 edits.
- Incremental update size for typing, paste, delete, and concurrent edits.
- Convergence under randomized concurrent edits, duplication, reordering,
  partition, and reconnect.
- Malformed-update and fuzz behavior.
- History-retention and compaction behavior against Folio's room-deletion and
  revocation requirements.

If Automerge fails the size, memory, packaging, or retention gates, evaluate
another maintained CRDT before considering a Folio-owned Fugue/RGA
implementation. Correctness risk makes a custom CRDT the last resort, not
the default.

Reference: <https://github.com/automerge/automerge/>

## Phase 5.0 result

Implemented in this slice:

- `helper_protocol.h` and `helper_protocol.c`: bounded incremental
  Content-Length framing and strict JSON-RPC envelope validation.
- `protocol/phase5/*.schema.json`: versioned collaboration and
  helper-envelope schemas.
- `tests/fixtures/phase5/messages.json`: valid and invalid protocol fixtures.
- Fake WebSocket relay with join, editor/viewer roles, duplicate update
  suppression, presence fan-out, and opaque payloads.

Not implemented in 5.0:

- Collaboration helper executables.
- Production relay, authentication, E2EE, CRDT sync, or presence UI.
- Any fake collaboration surface in Folio.

## Phase 5.3 result

The distribution libwebsockets 4.3.3 and libsodium 1.0.18 builds are used
only by `folio-collab-host` and `folio-collab-relay`. This is not a minimal
vendored libwebsockets build: the distribution library includes HTTP/1,
HTTP/2, WebSocket, and OpenSSL support. The connected helper measured
8,768 KiB RSS / 4,563 KiB PSS and the relay measured 8,624 KiB RSS /
4,436 KiB PSS, within the 24 MiB collaboration-helper target. A minimal
vendored build remains a packaging decision for Phase 5.4/6.

Automerge could not be measured honestly in the reference VM. There is no
Cargo or Rust toolchain, and automerge-c also requires CMocka, Doxygen, and
Ninja for its documented build/install path. Phase 5.3 therefore uses a
bounded Folio-owned run-based RGA (`collab_crdt.c`) with randomized
convergence, duplication, reordering, pending-dependency, partition, and
reconnect tests. The API is intentionally small so Automerge can replace it
if a later spike proves better size, memory, metadata, compaction, and
packaging behavior. The prototype caps shared text at 256 KiB, 20,000
insert runs, and 100,000 retained operations per document.

## Phase 5.4 result

The relay now also links the system SQLite library (already a Folio core
dependency) for optional `--data-dir` persistence; the editor/UltraLite
dependency set is unchanged and still excludes libwebsockets/libsodium.
TLS uses libwebsockets' OpenSSL backend. The persistent relay measured
10,424 KiB RSS / 6,171 KiB PSS while connected; the helper measured
8,656 KiB RSS / 4,605 KiB PSS. Automerge remains unmeasured for the
reasons above.

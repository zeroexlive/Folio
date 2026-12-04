# Phase 5.5 optional extensions review

Status: review complete on 2026-12-04. This phase intentionally implements
none of the optional extensions. It records permission, privacy, dependency,
and sequencing gates so a later slice cannot quietly widen Folio's trust
boundary.

## Baseline being protected

- The editor and UltraLite profile link no collaboration network,
  TLS, WebSocket, or crypto dependency beyond the existing core set.
- Collaboration shares explicitly selected text documents, encrypts
  document/presence payloads, and never saves, commits, or pushes.
- The relay is self-hostable, stores ciphertext plus metadata, and requires
  TLS for non-loopback use.
- Folio still has no project license file. That blocks knowingly publishing
  or operating a hosted service around the imported code until Lucas chooses
  a license and maintainer/contact path.

## Decision matrix

| Option | Decision | First safe slice |
| --- | --- | --- |
| Shared file tree | **No-go for tree sync** | Multi-document mapping for explicitly shared documents first |
| OIDC | **Defer** | Only with a hosted or multi-tenant relay requirement |
| Hosted relay | **No-go for now** | Self-hosting remains the product; revisit after license/operations decisions |

## 1. Shared file tree

Full shared file-tree synchronization is a **no-go**. Create/rename/delete,
binary files, permissions, symlinks, generated files, secrets, and Git state
turn collaboration into a distributed filesystem with data-loss modes Folio
does not currently model. The relay/helper support up to ten documents, but
the UI originally mapped only one; multi-document mapping has since
closed that gap, but tree operations remain a no-go.

Safer sequence:

1. Multi-document mapping UI for explicitly shared documents, with clear
   per-document role, dirty state, and unshare behavior.
2. Shared document list metadata only (name/path/role), still no implicit
   file creation on join.
3. File operations, if ever, as owner-approved proposals with conflict
   detection. No automatic delete/rename, no symlink following, no binary
   or oversized files, no `.git`/secret paths, and no save/commit/push.

Exit gate: two-window GUI verification, conflict/loss tests, and a written
recovery story for divergent trees before any filesystem mutation is shared.

## 2. OIDC identity

OIDC is deferred. Invite codes already provide room-scoped identity for the
self-hosted relay, and OIDC adds issuer trust, account recovery, token
storage, privacy correlation, and relay authorization complexity. It becomes
relevant only for a hosted or multi-tenant relay where operators need user
accounts, bans, quotas, or organization membership.

If required later:

- Authorization code flow with PKCE (S256) in the system browser, loopback
  redirect, state and nonce validation; no embedded web view and no client
  secret in the desktop app.
- Tokens stored only through Secret Service references; relay validates
  issuer, audience, expiry, and signature via JWKS with key-rotation and
  clock-skew handling.
- OIDC identity supplements rather than replaces room invites and E2EE keys.
  The relay must not gain document plaintext access.
- Privacy review covers subject identifiers, email/profile claims, audit
  retention, account deletion, and issuer outage behavior.

Exit gate: threat model for token theft/replay, issuer compromise, and
account recovery, plus interoperability tests against a local issuer.

## 3. Hosted relay

A Folio-operated hosted relay is a **no-go for now**. Even with E2EE
payloads, operating it creates abuse handling, spam/room quotas, metadata
retention, lawful-request, uptime, backup, incident-response, privacy-policy,
terms, support, and cost obligations. The current relay also lacks account
quotas, global abuse controls beyond per-address throttling, and operational
dashboards.

Revisit only after Lucas decides:

- project license, maintainer, and public contact/security disclosure path;
- whether hosting is a product goal or self-hosting remains the only target;
- data-retention, deletion, abuse, and transparency commitments;
- identity model (invites only vs OIDC/accounts) and quota enforcement;
- funding/operations ownership and incident response.

Until then, packaging and documenting the self-hosted relay is the correct
scope.

## Recommended sequence

1. Phase 6 polish/release hardening, including license decision support,
   packaging notices, clean install/remove, GUI verification, and ARM tests.
2. Multi-document collaboration mapping.
3. OIDC/hosted relay only as a separate product decision.

## Decisions for Lucas

1. Is self-hosting the only relay target, or is a hosted relay ever desired?
2. Is invite-only identity sufficient for the first collaboration release?
3. Which license should Folio use?

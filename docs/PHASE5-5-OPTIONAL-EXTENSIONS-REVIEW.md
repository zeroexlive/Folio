# Phase 5.5 optional extensions review

Status: review complete on 2026-12-04. This phase intentionally implements
none of the optional extensions. It records permission, privacy, dependency,
and sequencing gates so a later slice cannot quietly widen Folio's trust
boundary.

## Baseline being protected

- The editor and UltraLite profile link no assistant/collaboration network,
  TLS, WebSocket, or crypto dependency beyond the existing core set.
- Assistant context is explicit, previewable, and consent-gated for remote
  providers. The assistant has no tools, cannot save, and can only propose
  reviewed edits to dirty buffers.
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
| ACP client | **Go for a spike** | User-configured local agent executable, no filesystem/terminal capabilities advertised, permission requests denied by default |
| Additional providers | **Go for conformance work** | Verify real OpenAI-compatible local/remote endpoints before native provider adapters |
| Assistant tools | **No-go for general tools** | At most read-only workspace search/read with per-call preview and consent |
| Shared file tree | **No-go for tree sync** | Multi-document mapping for explicitly shared documents first |
| OIDC | **Defer** | Only with a hosted or multi-tenant relay requirement |
| Hosted relay | **No-go for now** | Self-hosting remains the product; revisit after license/operations decisions |

## 1. Agent Client Protocol (ACP)

ACP is an editor-to-agent JSON-RPC protocol over stdio: the editor launches
an agent subprocess, initializes a session, sends prompts, streams updates,
and may receive permission, filesystem, and terminal callbacks. That shape
fits Folio's helper-process model, but an ACP agent is arbitrary local code
with its own provider credentials and tool behavior. Folio must not imply
that ACP permission prompts make an untrusted agent safe.

Gate for a spike:

- Agent command is user-configured as an argv array, never a shell string.
  No agent registry download, auto-install, or bundled agent.
- Launch only on explicit user action from an assistant surface that names
  the executable and working directory. Nothing runs at startup.
- Advertise no `fs/*` or `terminal/*` client capabilities in the first
  slice. Permission requests default to reject; any future allow choice is
  per-request, never "always allow" persisted silently.
- Environment is an allowlist (PATH, HOME, locale, and user-named variables),
  not the editor's full environment. Provider secrets stay with the agent's
  own credential store; Folio does not proxy or log them.
- Bounded newline-delimited JSON-RPC frames, message counts, transcript
  memory, stderr capture, cancellation, and process-group termination.
  Malformed agent output cannot resize editor buffers without caps.
- Session transcript remains in memory unless the user explicitly exports
  it. Agent-proposed edits, if ever shown, reuse the Phase 5.2 diff review
  and dirty-buffer-only application.
- Measure helper/editor memory with a fake ACP agent and one real agent
  chosen by Lucas. UltraLite must not link new dependencies.

Exit gate: fake-agent protocol tests for initialize/session/prompt/cancel,
permission denial, malformed/oversized frames, agent exit, and environment
non-disclosure; documented trust warning in UI copy.

## 2. Additional assistant providers

The current OpenAI-compatible adapter already covers many local and hosted
endpoints, but no real provider or local model server has been verified.
Adding native Anthropic/Gemini/etc. adapters before that verification would
multiply request/response, streaming, error, and credential surfaces without
proving the existing contract.

Gate:

- First verify one local OpenAI-compatible server and one remote provider
  chosen by Lucas, including `/models` test behavior, streaming, usage,
  cancellation, timeout, and error redaction.
- Record provider quirks as conformance fixtures. Prefer profile fields and
  compatibility fixes over provider-specific code.
- A native adapter is justified only by a capability the compatible API
  cannot express (for example a required auth flow) and must preserve exact
  context preview, credential references, TLS rules, output caps, and
  no-tools/no-save behavior.
- Multiple profiles are a smaller, safer extension than native adapters if
  users need local plus remote switching.

Exit gate: real-endpoint verification notes with secrets redacted, plus
fixture tests that run offline in CI.

## 3. Assistant tools

General assistant tools are a **no-go**. Shell execution, arbitrary file
write, network fetch, package installation, Git mutation, and workspace
indexing would break the current consent model and create prompt-injection
paths from attached files, diagnostics, web content, and collaboration
payloads.

A future read-only slice could be considered only with all of:

- A fixed tool allowlist such as workspace-relative file list, text search,
  and bounded file read. No shell, no write, no network, no environment or
  credential access.
- Dirfd-relative path handling under the workspace root, symlink escape
  rejection, binary/large-file refusal, and secret-file denylist
  (`.env`, keys, credential stores) that cannot be overridden by the model.
- Exact per-call preview showing tool name, arguments, and byte budget;
  user approval before execution; results shown as untrusted data and added
  to the context manifest before any follow-up provider request.
- Call count, total bytes, time, and cancellation budgets; audit metadata
  without file contents.
- Edit outcomes still go through structured proposals and diff review.
  Tools never save, commit, push, or run formatters/tests.

Exit gate: prompt-injection fixtures proving attached text cannot trigger a
tool call, path-escape tests, and secret-file refusal tests.

## 4. Shared file tree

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

## 5. OIDC identity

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

## 6. Hosted relay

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
2. Provider conformance verification against endpoints Lucas chooses.
3. ACP fake-agent spike behind an explicit opt-in, if Lucas wants external
   agents inside Folio.
4. Multi-document collaboration mapping.
5. Read-only assistant tools only if a concrete workflow needs them and the
   gates above are met.
6. OIDC/hosted relay only as a separate product decision.

## Decisions for Lucas

1. Is self-hosting the only relay target, or is a hosted relay ever desired?
2. Is invite-only identity sufficient for the first collaboration release?
3. Which real provider/local model should be verified first?
4. Is an ACP external-agent spike desired, and with which agent?
5. Which license should Folio use?

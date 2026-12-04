#ifndef FOLIO_ASSISTANT_H
#define FOLIO_ASSISTANT_H

#include <stdbool.h>
#include <stddef.h>

/* Assistant core.
 *
 * This module owns non-secret profile configuration, context manifests,
 * helper IPC payload construction/parsing, OpenAI-compatible SSE
 * normalization, and structured edit-proposal validation. It contains no
 * networking or credential lookup; those stay in folio-assistant-host. The
 * assistant never writes files directly: proposals are reviewed and applied
 * to in-memory buffers by the editor. */

#define FOLIO_ASSISTANT_PROTOCOL_VERSION 1
#define FOLIO_ASSISTANT_MAX_CONTEXT_BYTES (256 * 1024)
#define FOLIO_ASSISTANT_MAX_OUTPUT_BYTES (64 * 1024)
#define FOLIO_ASSISTANT_MAX_PROMPT_BYTES (64 * 1024)
#define FOLIO_ASSISTANT_MAX_TIMEOUT_MS 120000
#define FOLIO_ASSISTANT_MAX_ATTACHMENTS 32
#define FOLIO_ASSISTANT_MAX_EDITS 64
#define FOLIO_ASSISTANT_MAX_EDIT_DOCUMENTS 16

typedef enum {
    FOLIO_ASSISTANT_CREDENTIAL_NONE,
    FOLIO_ASSISTANT_CREDENTIAL_ENV,
    FOLIO_ASSISTANT_CREDENTIAL_SECRET_SERVICE
} FolioAssistantCredentialType;

typedef struct {
    bool configured;
    char id[64];
    char name[96];
    char base_url[512];
    char model[256];
    FolioAssistantCredentialType credential_type;
    /* Environment-variable name or Secret Service item name. Never a secret. */
    char credential_name[128];
    int context_bytes;
    int output_bytes;
    int timeout_ms;
} FolioAssistantProfile;

typedef enum {
    FOLIO_ASSISTANT_ATTACHMENT_SELECTION,
    FOLIO_ASSISTANT_ATTACHMENT_FILE,
    FOLIO_ASSISTANT_ATTACHMENT_RANGE,
    FOLIO_ASSISTANT_ATTACHMENT_DIAGNOSTICS,
    FOLIO_ASSISTANT_ATTACHMENT_DIFF,
    FOLIO_ASSISTANT_ATTACHMENT_SEARCH
} FolioAssistantAttachmentKind;

typedef enum {
    FOLIO_ASSISTANT_MODE_READ_ONLY,
    FOLIO_ASSISTANT_MODE_EDIT_PROPOSAL
} FolioAssistantMode;

typedef struct {
    char id[64];
    FolioAssistantAttachmentKind kind;
    char path[1024];
    size_t start;
    size_t end;
    size_t bytes;
    unsigned long generation;
    char sha256[65];
    /* Set for selection/file/range attachments that may be edit targets.
     * document_id is Folio's stable in-memory document ID; base_sha256 is
     * the hash of the complete document at generation. */
    long long document_id;
    char base_sha256[65];
    const char *text;
    size_t text_len;
} FolioAssistantAttachment;

typedef struct {
    FolioAssistantProfile profile;
    unsigned long generation;
    FolioAssistantMode mode;
    char *prompt;
    FolioAssistantAttachment attachments[FOLIO_ASSISTANT_MAX_ATTACHMENTS];
    char *owned_text[FOLIO_ASSISTANT_MAX_ATTACHMENTS];
    size_t attachment_count;
} FolioAssistantRequest;

typedef struct {
    long long document_id;
    unsigned long generation;
    char path[1024];
    char base_sha256[65];
    size_t allowed_start;
    size_t allowed_end;
} FolioAssistantEditTarget;

typedef struct {
    long long document_id;
    unsigned long generation;
    char path[1024];
    char base_sha256[65];
    size_t start;
    size_t end;
    char expected_sha256[65];
    char *expected;
    size_t expected_len;
    char *replacement;
    size_t replacement_len;
    char rationale[512];
} FolioAssistantEdit;

typedef struct {
    char summary[512];
    FolioAssistantEdit edits[FOLIO_ASSISTANT_MAX_EDITS];
    size_t edit_count;
} FolioAssistantEditProposal;

typedef struct {
    long long id;
    unsigned long generation;
    const char *path;
    const char *text;
    size_t text_len;
    /* Buffer capacity including the terminating NUL; 0 means unchecked. */
    size_t capacity;
} FolioAssistantDocumentSnapshot;

typedef struct {
    long long id;
    unsigned long generation;
    const char *path;
    char *code;
    size_t capacity;
} FolioAssistantMutableDocument;

void folio_assistant_profile_defaults(FolioAssistantProfile *profile);
int folio_assistant_profile_validate(const FolioAssistantProfile *profile,
                                     char *error, size_t error_cap);
bool folio_assistant_profile_is_loopback(const FolioAssistantProfile *profile);
const char *folio_assistant_credential_type_name(
    FolioAssistantCredentialType type);
int folio_assistant_credential_type_parse(const char *name,
                                          FolioAssistantCredentialType *out);
const char *folio_assistant_attachment_kind_name(
    FolioAssistantAttachmentKind kind);
const char *folio_assistant_mode_name(FolioAssistantMode mode);
int folio_assistant_mode_parse(const char *name, FolioAssistantMode *out);

/* Build the chat-completions or models endpoint for a validated profile. */
int folio_assistant_endpoint(const FolioAssistantProfile *profile, bool models,
                             char *out, size_t out_cap);

/* Profile persistence. The file contains only non-secret configuration and
 * is written atomically with mode 0600. Load returns 0 when a profile was
 * loaded, 1 when no profile file exists, and -1 on malformed/unreadable data. */
int folio_assistant_profile_default_path(char *out, size_t out_cap);
int folio_assistant_profile_load(const char *path,
                                 FolioAssistantProfile *profile);
int folio_assistant_profile_save(const char *path,
                                 const FolioAssistantProfile *profile);
int folio_assistant_profile_clear(const char *path);

/* Locate folio-assistant-host next to Folio or in libexec locations.
 * FOLIO_ASSISTANT_HOST_PATH may name an explicit helper for development. */
int folio_assistant_helper_path(char *out, size_t out_cap);

void folio_assistant_sha256_hex(const char *data, size_t len, char out[65]);
int folio_assistant_attachment_init(FolioAssistantAttachment *attachment,
                                    const char *id,
                                    FolioAssistantAttachmentKind kind,
                                    const char *path, size_t start, size_t end,
                                    unsigned long generation, const char *text,
                                    size_t text_len);
int folio_assistant_attachment_set_document(
    FolioAssistantAttachment *attachment, long long document_id,
    const char *document_text, size_t document_len);

/* JSON payload builders. Returned strings are malloc-owned by the caller. */
char *folio_assistant_build_initialize(long long id);
char *folio_assistant_build_test(long long id,
                                 const FolioAssistantProfile *profile);
char *folio_assistant_build_start(long long id, unsigned long generation,
                                  FolioAssistantMode mode,
                                  const FolioAssistantProfile *profile,
                                  const char *prompt,
                                  const FolioAssistantAttachment *attachments,
                                  size_t attachment_count);
char *folio_assistant_build_cancel(long long request_id,
                                   unsigned long generation);

/* Helper-side request parsing. These validate the complete params object,
 * attachment byte counts, ranges, limits, and SHA-256 values. */
int folio_assistant_parse_test(const char *json, size_t len,
                               FolioAssistantProfile *profile,
                               char *error, size_t error_cap);
int folio_assistant_parse_start(const char *json, size_t len,
                                FolioAssistantRequest *request,
                                char *error, size_t error_cap);
void folio_assistant_request_free(FolioAssistantRequest *request);

/* Structured edit proposals. Parsing is strict and bounded; preflight
 * checks every selected edit against the captured targets and current
 * documents before apply modifies any buffer. Apply allocates every result
 * first, so malformed, stale, overlapping, or multi-file proposals cannot
 * partially apply. It never saves files. */
int folio_assistant_edit_targets_from_attachments(
    const FolioAssistantAttachment *attachments, size_t attachment_count,
    FolioAssistantEditTarget *targets, size_t target_cap,
    size_t *target_count, char *error, size_t error_cap);
int folio_assistant_edit_proposal_parse(const char *json, size_t len,
                                        FolioAssistantEditProposal *proposal,
                                        char *error, size_t error_cap);
void folio_assistant_edit_proposal_free(FolioAssistantEditProposal *proposal);
int folio_assistant_edit_proposal_preflight(
    const FolioAssistantEditProposal *proposal, const bool *selected,
    const FolioAssistantEditTarget *targets, size_t target_count,
    const FolioAssistantDocumentSnapshot *documents, size_t document_count,
    char *error, size_t error_cap);
int folio_assistant_edit_proposal_apply(
    const FolioAssistantEditProposal *proposal, const bool *selected,
    const FolioAssistantEditTarget *targets, size_t target_count,
    FolioAssistantMutableDocument *documents, size_t document_count,
    char *error, size_t error_cap);
char *folio_assistant_edit_proposal_diff(
    const FolioAssistantEditProposal *proposal, const bool *selected,
    const FolioAssistantDocumentSnapshot *documents, size_t document_count);

/* Build the OpenAI-compatible provider request body. No tools are offered. */
char *folio_assistant_build_provider_payload(
    const FolioAssistantRequest *request);

/* Incremental Server-Sent Events normalizer for chat-completions streams. */
typedef int (*FolioAssistantDeltaFn)(void *user, const char *text, size_t len);

typedef struct {
    char *line;
    size_t line_len;
    size_t line_cap;
    char *data;
    size_t data_len;
    size_t data_cap;
    size_t raw_bytes;
    bool done;
    bool saw_event;
    char finish_reason[32];
    bool has_usage;
    long long input_tokens;
    long long output_tokens;
    char error[160];
} FolioAssistantSseParser;

void folio_assistant_sse_init(FolioAssistantSseParser *parser);
void folio_assistant_sse_free(FolioAssistantSseParser *parser);
/* Returns 0 on success, -1 on malformed/oversized provider data, and -2 when
 * the delta callback rejects more output (for example, the output limit). */
int folio_assistant_sse_feed(FolioAssistantSseParser *parser, const char *data,
                             size_t len, FolioAssistantDeltaFn delta,
                             void *user);
int folio_assistant_sse_finish(FolioAssistantSseParser *parser,
                               FolioAssistantDeltaFn delta, void *user);

#endif

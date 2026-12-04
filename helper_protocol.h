#ifndef FOLIO_HELPER_PROTOCOL_H
#define FOLIO_HELPER_PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>

/* Phase 5 helper IPC: bounded Content-Length framed JSON-RPC 2.0.
 * This module contains no networking, provider, crypto, or CRDT code. */
#define FOLIO_HELPER_MAX_FRAME (1024 * 1024)
#define FOLIO_HELPER_MAX_HEADER 8192
#define FOLIO_HELPER_METHOD_CAP 128

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} FolioHelperParser;

typedef enum {
    FOLIO_HELPER_REQUEST,
    FOLIO_HELPER_NOTIFICATION,
    FOLIO_HELPER_RESULT,
    FOLIO_HELPER_ERROR
} FolioHelperKind;

typedef struct {
    FolioHelperKind kind;
    long long id; /* 0 when absent */
    char method[FOLIO_HELPER_METHOD_CAP];
    long long error_code;
    bool retryable;
} FolioHelperEnvelope;

void folio_helper_parser_init(FolioHelperParser *parser);
void folio_helper_parser_free(FolioHelperParser *parser);

/* Append bytes. The caller must drain complete frames with
 * folio_helper_parser_next(); buffered data is capped at one maximum frame
 * plus its header. Returns 0 on success and -1 on invalid/oversized input. */
int folio_helper_parser_feed(FolioHelperParser *parser, const char *data,
                             size_t len);

/* Extract one complete JSON payload. Returns 1 and transfers ownership of
 * *out (NUL-terminated, *out_len excludes the terminator), 0 when more bytes
 * are needed, and -1 on a malformed or oversized frame. */
int folio_helper_parser_next(FolioHelperParser *parser, char **out,
                             size_t *out_len);

/* Encode one JSON payload as a Content-Length frame. Caller frees *out. */
int folio_helper_frame_encode(const char *json, size_t len, char **out,
                              size_t *out_len);

/* Validate Folio's strict JSON-RPC envelope profile. Params and error data,
 * when present, must be objects. Unknown top-level fields are rejected. */
int folio_helper_validate_envelope(const char *json, size_t len,
                                   FolioHelperEnvelope *out);

#endif

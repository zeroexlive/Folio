#ifndef FOLIO_ASSISTANT_CLIENT_H
#define FOLIO_ASSISTANT_CLIENT_H

#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

#include "assistant.h"
#include "helper_protocol.h"

/* UI-side client for one on-demand folio-assistant-host process.
 * A client is used for one profile test or one assistant request, then
 * closed. It never links provider, TLS, or credential libraries. */

typedef enum {
    FOLIO_ASSISTANT_CLIENT_IDLE,
    FOLIO_ASSISTANT_CLIENT_RUNNING,
    FOLIO_ASSISTANT_CLIENT_CANCELLING,
    FOLIO_ASSISTANT_CLIENT_DONE,
    FOLIO_ASSISTANT_CLIENT_ERROR
} FolioAssistantClientState;

typedef struct {
    pid_t pid;
    int to_helper;
    int from_helper;
    FolioHelperParser parser;
    FolioAssistantClientState state;
    bool test_only;
    FolioAssistantMode mode;
    long long request_id;
    unsigned long generation;
    int output_limit;
    char *response;
    size_t response_len;
    size_t response_cap;
    char status[256];
    char error[256];
    char finish_reason[32];
    bool incomplete;
    bool has_usage;
    long long input_tokens;
    long long output_tokens;
    bool model_verified;
    long long deadline_ms;
    long long cancel_deadline_ms;
} FolioAssistantClient;

void folio_assistant_client_init(FolioAssistantClient *client);
int folio_assistant_client_start_test(FolioAssistantClient *client,
                                      const char *helper_path,
                                      const FolioAssistantProfile *profile);
int folio_assistant_client_start(FolioAssistantClient *client,
                                 const char *helper_path,
                                 unsigned long generation,
                                 FolioAssistantMode mode,
                                 const FolioAssistantProfile *profile,
                                 const char *prompt,
                                 const FolioAssistantAttachment *attachments,
                                 size_t attachment_count);
/* Poll without blocking. Returns 1 when visible state changed, 0 when no
 * event arrived, and -1 when the client entered an error state. */
int folio_assistant_client_poll(FolioAssistantClient *client);
int folio_assistant_client_cancel(FolioAssistantClient *client);
void folio_assistant_client_close(FolioAssistantClient *client);
bool folio_assistant_client_active(const FolioAssistantClient *client);

#endif

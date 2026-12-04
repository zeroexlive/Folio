#include "../../assistant.h"
#include "../../collab_crdt.h"
#include "../../collab_wire.h"
#include "../../helper_protocol.h"

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Coverage-guided libFuzzer targets for Folio's untrusted-input parsers.
 * CMake builds one executable per FOLIO_FUZZ_TARGET value:
 *   1 helper envelope + Content-Length frame parser
 *   2 collaboration CRDT batch JSON
 *   3 collaboration presence JSON + base64
 *   4 assistant edit-proposal JSON
 *   5 assistant SSE stream parser
 * Seed corpora live in tests/fuzz/corpus/<target>/. */
#ifndef FOLIO_FUZZ_TARGET
#define FOLIO_FUZZ_TARGET 1
#endif

#define FOLIO_FUZZ_MAX_INPUT (1024u * 1024u)

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    const char *input = (const char *)data;
    if (!data || size > FOLIO_FUZZ_MAX_INPUT)
        return 0;

#if FOLIO_FUZZ_TARGET == 1
    {
        FolioHelperEnvelope envelope;
        FolioHelperParser parser;
        char *frame = NULL;
        size_t frame_len = 0;
        folio_helper_validate_envelope(input, size, &envelope);
        folio_helper_parser_init(&parser);
        if (!folio_helper_parser_feed(&parser, input, size)) {
            while (folio_helper_parser_next(&parser, &frame,
                                            &frame_len) == 1) {
                folio_helper_validate_envelope(frame, frame_len,
                                               &envelope);
                free(frame);
                frame = NULL;
            }
        }
        folio_helper_parser_free(&parser);
    }
#elif FOLIO_FUZZ_TARGET == 2
    {
        FolioCollabBatch batch;
        char doc_id[FOLIO_COLLAB_ID_CAP];
        folio_collab_batch_init(&batch);
        folio_collab_batch_from_json(input, size, doc_id, sizeof doc_id,
                                     &batch);
        folio_collab_batch_free(&batch);
    }
#elif FOLIO_FUZZ_TARGET == 3
    {
        FolioCollabPresence presence;
        unsigned char *decoded = NULL;
        size_t decoded_len = 0;
        char *text = malloc(size + 1);
        folio_collab_presence_from_json(input, size, &presence);
        if (text) {
            memcpy(text, input, size);
            text[size] = '\0';
            folio_collab_base64_decode(text, &decoded, &decoded_len);
            free(decoded);
            free(text);
        }
    }
#elif FOLIO_FUZZ_TARGET == 4
    {
        FolioAssistantEditProposal proposal = {0};
        char error[128];
        folio_assistant_edit_proposal_parse(input, size, &proposal,
                                            error, sizeof error);
        folio_assistant_edit_proposal_free(&proposal);
    }
#elif FOLIO_FUZZ_TARGET == 5
    {
        FolioAssistantSseParser sse;
        size_t split = size / 2;
        folio_assistant_sse_init(&sse);
        folio_assistant_sse_feed(&sse, input, split, NULL, NULL);
        folio_assistant_sse_feed(&sse, input + split, size - split,
                                 NULL, NULL);
        folio_assistant_sse_finish(&sse, NULL, NULL);
        folio_assistant_sse_free(&sse);
    }
#else
#error "Unknown FOLIO_FUZZ_TARGET"
#endif
    return 0;
}

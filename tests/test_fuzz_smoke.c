#include "../assistant.h"
#include "../collab_crdt.h"
#include "../collab_wire.h"
#include "../helper_protocol.h"

#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Deterministic mutation smoke test. This is not a substitute for
 * coverage-guided fuzzing; it keeps parser entry points exercised under
 * ASan/UBSan in normal CI without requiring libFuzzer. */
static uint64_t state = 0x464f4c494f365653ULL;

static uint32_t next_random(void)
{
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return (uint32_t)(state >> 32);
}

static char *mutate(const char *seed, size_t *len_out)
{
    size_t len = strlen(seed);
    size_t cap = len + 64;
    char *out = malloc(cap);
    size_t i, mutations;
    assert(out);
    memcpy(out, seed, len + 1);
    mutations = 1 + next_random() % 8;
    for (i = 0; i < mutations; i++) {
        size_t pos;
        switch (next_random() % 4) {
        case 0:
            if (len) out[next_random() % len] = (char)(next_random() & 0x7f);
            break;
        case 1:
            if (len > 1) {
                pos = next_random() % len;
                memmove(out + pos, out + pos + 1, len - pos);
                len--;
            }
            break;
        case 2:
            if (len + 1 < cap) {
                pos = len ? next_random() % (len + 1) : 0;
                memmove(out + pos + 1, out + pos, len - pos + 1);
                out[pos] = (char)(32 + next_random() % 95);
                len++;
            }
            break;
        default:
            if (len) len = next_random() % (len + 1);
            break;
        }
    }
    out[len] = 0;
    *len_out = len;
    return out;
}

int main(void)
{
    static const char *seeds[] = {
        "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{}}",
        "{\"version\":1,\"docId\":\"doc-main\",\"ops\":[{\"kind\":\"insert\","
        "\"actor\":\"0123456789abcdef\",\"counter\":1,\"parent\":null,"
        "\"text\":\"aGVsbG8=\"}]}",
        "{\"version\":1,\"docId\":\"doc-main\",\"cursor\":5,"
        "\"selectionStart\":5,\"selectionEnd\":10,\"typing\":true}",
        "{\"version\":1,\"edits\":[{\"path\":\"src/main.c\",\"start\":0,"
        "\"end\":5,\"expectedText\":\"hello\",\"replacement\":\"hi\","
        "\"rationale\":\"shorter\"}]}",
        "data: {\"choices\":[{\"delta\":{\"content\":\"hello\"}}]}\n\n",
        "Content-Length: 52\r\n\r\n{\"jsonrpc\":\"2.0\",\"id\":1,"
        "\"method\":\"initialize\",\"params\":{}}",
    };
    int i;
    for (i = 0; i < 6000; i++) {
        size_t len;
        char *input = mutate(seeds[i % 6], &len);
        FolioHelperEnvelope envelope;
        FolioCollabBatch batch;
        FolioCollabPresence presence;
        FolioAssistantEditProposal proposal;
        FolioAssistantSseParser sse;
        char doc_id[FOLIO_COLLAB_ID_CAP];
        unsigned char *decoded = NULL;
        size_t decoded_len = 0;
        FolioHelperParser parser;
        char *frame = NULL;
        size_t frame_len = 0;

        folio_helper_validate_envelope(input, len, &envelope);
        folio_collab_batch_init(&batch);
        folio_collab_batch_from_json(input, len, doc_id, sizeof doc_id,
                                     &batch);
        folio_collab_batch_free(&batch);
        folio_collab_presence_from_json(input, len, &presence);
        folio_collab_base64_decode(input, &decoded, &decoded_len);
        free(decoded);
        char error[128];
        folio_assistant_edit_proposal_parse(input, len, &proposal,
                                            error, sizeof error);
        folio_assistant_edit_proposal_free(&proposal);
        folio_assistant_sse_init(&sse);
        folio_assistant_sse_feed(&sse, input, len, NULL, NULL);
        folio_assistant_sse_finish(&sse, NULL, NULL);
        folio_assistant_sse_free(&sse);
        folio_helper_parser_init(&parser);
        if (!folio_helper_parser_feed(&parser, input, len)) {
            while (folio_helper_parser_next(&parser, &frame,
                                            &frame_len) == 1)
                free(frame);
        }
        folio_helper_parser_free(&parser);
        free(input);
    }
    return 0;
}

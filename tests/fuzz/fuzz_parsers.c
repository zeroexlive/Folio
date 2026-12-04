#include "../../collab_crdt.h"
#include "../../collab_wire.h"
#include "../../helper_protocol.h"

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

/* Coverage-guided libFuzzer targets for Folio's untrusted-input parsers.
 * CMake builds one executable per FOLIO_FUZZ_TARGET value:
 *   1 helper envelope + Content-Length frame parser
 *   2 collaboration CRDT batch JSON
 *   3 collaboration presence JSON + base64
 *   4 CRDT operation sequences: two replicas generate local insert/delete
 *     operations from the input, exchange them in different orders with
 *     duplicates, and must converge to identical text
 * Seed corpora live in tests/fuzz/corpus/<target>/. */
#ifndef FOLIO_FUZZ_TARGET
#define FOLIO_FUZZ_TARGET 1
#endif

#define FOLIO_FUZZ_MAX_INPUT (1024u * 1024u)

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    const char *input = (const char *)data;
    (void)input;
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
        /* Deterministic byte-driven operation sequence. */
        FolioCollabDoc *a = folio_collab_doc_new("aaaaaaaa");
        FolioCollabDoc *b = folio_collab_doc_new("bbbbbbbb");
        FolioCollabBatch all;
        size_t pos = 0;
        folio_collab_batch_init(&all);
        if (!a || !b) {
            folio_collab_doc_free(a);
            folio_collab_doc_free(b);
            folio_collab_batch_free(&all);
            return 0;
        }
        for (int step = 0; step < 64 && pos + 4 <= size; step++) {
            unsigned action = data[pos++];
            unsigned pick = data[pos++];
            unsigned span = data[pos++];
            FolioCollabDoc *doc = (action & 1) ? b : a;
            size_t visible = folio_collab_doc_visible_len(doc);
            if (action % 3 == 2 && visible > 0) {
                size_t start = pick % visible;
                size_t end = start + 1 + (span % (visible - start));
                folio_collab_doc_local_delete(doc, start, end, &all);
            } else {
                /* Short ASCII run derived from the input bytes. */
                char text[9];
                size_t len = 1 + (span % 8);
                if (pos + len > size)
                    break;
                for (size_t i = 0; i < len; i++)
                    text[i] = (char)('a' + (data[pos + i] % 26));
                pos += len;
                size_t offset = visible ? pick % (visible + 1) : 0;
                folio_collab_doc_local_insert(doc, offset, text, len, &all);
            }
        }
        /* Deliver every operation to both replicas: forward to A,
         * reverse with duplicates to B. Own operations are duplicates. */
        for (size_t i = 0; i < all.count; i++) {
            bool changed = false;
            folio_collab_doc_apply(a, &all.ops[i], &changed);
        }
        for (size_t i = all.count; i-- > 0;) {
            bool changed = false;
            folio_collab_doc_apply(b, &all.ops[i], &changed);
            folio_collab_doc_apply(b, &all.ops[i], &changed);
        }
        if (folio_collab_doc_pending_count(a) == 0 &&
            folio_collab_doc_pending_count(b) == 0) {
            size_t len_a = 0, len_b = 0;
            char *text_a = folio_collab_doc_text(a, &len_a);
            char *text_b = folio_collab_doc_text(b, &len_b);
            if (!text_a || !text_b || len_a != len_b ||
                (len_a && memcmp(text_a, text_b, len_a) != 0)) {
                fprintf(stderr, "CRDT replicas diverged\n");
                abort();
            }
            free(text_a);
            free(text_b);
        }
        folio_collab_batch_free(&all);
        folio_collab_doc_free(a);
        folio_collab_doc_free(b);
    }
#else
#error "Unknown FOLIO_FUZZ_TARGET"
#endif
    return 0;
}

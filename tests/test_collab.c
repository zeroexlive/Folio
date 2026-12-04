#include "../collab_crdt.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t rng_state = 0x123456789abcdefULL;
static uint32_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return (uint32_t)(rng_state >> 32);
}

static void assert_text(FolioCollabDoc *doc, const char *expected)
{
    char *text = folio_collab_doc_text(doc, NULL);
    assert(text);
    if (strcmp(text, expected)) {
        fprintf(stderr, "expected <%s>, got <%s>\n", expected, text);
        assert(0);
    }
    free(text);
}

static void test_basic_and_pending(void)
{
    FolioCollabDoc *a = folio_collab_doc_new("aaaaaaaaaaaaaaaa");
    FolioCollabDoc *b = folio_collab_doc_new("bbbbbbbbbbbbbbbb");
    FolioCollabBatch batch, reversed;
    size_t i;
    assert(a && b);
    folio_collab_batch_init(&batch);
    assert(!folio_collab_doc_local_insert(a, 0, "hello", 5, &batch));
    assert(!folio_collab_doc_local_insert(a, 5, " world", 6, &batch));
    assert(!folio_collab_doc_local_delete(a, 0, 1, &batch));
    assert_text(a, "ello world");
    folio_collab_batch_init(&reversed);
    for (i = batch.count; i > 0; i--)
        assert(!folio_collab_batch_append(&reversed, &batch.ops[i - 1]));
    /* Deliver twice, dependencies last. */
    assert(!folio_collab_doc_apply_batch(b, &reversed, NULL));
    assert(!folio_collab_doc_apply_batch(b, &reversed, NULL));
    assert(folio_collab_doc_pending_count(b) == 0);
    assert_text(b, "ello world");
    folio_collab_batch_free(&batch);
    folio_collab_batch_free(&reversed);
    folio_collab_doc_free(a);
    folio_collab_doc_free(b);
}

static void test_concurrent_runs(void)
{
    FolioCollabDoc *a = folio_collab_doc_new("aaaaaaaaaaaaaaaa");
    FolioCollabDoc *b = folio_collab_doc_new("bbbbbbbbbbbbbbbb");
    FolioCollabBatch seed, a_ops, b_ops;
    char *a_text, *b_text;
    folio_collab_batch_init(&seed);
    folio_collab_batch_init(&a_ops);
    folio_collab_batch_init(&b_ops);
    assert(!folio_collab_doc_local_insert(a, 0, "[]", 2, &seed));
    assert(!folio_collab_doc_apply_batch(b, &seed, NULL));
    assert(!folio_collab_doc_local_insert(a, 1, "alpha", 5, &a_ops));
    assert(!folio_collab_doc_local_insert(b, 1, "beta", 4, &b_ops));
    assert(!folio_collab_doc_apply_batch(a, &b_ops, NULL));
    assert(!folio_collab_doc_apply_batch(b, &a_ops, NULL));
    a_text = folio_collab_doc_text(a, NULL);
    b_text = folio_collab_doc_text(b, NULL);
    assert(a_text && b_text && !strcmp(a_text, b_text));
    assert(strstr(a_text, "alpha") && strstr(a_text, "beta"));
    free(a_text);
    free(b_text);
    folio_collab_batch_free(&seed);
    folio_collab_batch_free(&a_ops);
    folio_collab_batch_free(&b_ops);
    folio_collab_doc_free(a);
    folio_collab_doc_free(b);
}

static void test_randomized_convergence(void)
{
    const char *actors[3] = {
        "aaaaaaaaaaaaaaaa", "bbbbbbbbbbbbbbbb", "cccccccccccccccc"
    };
    FolioCollabDoc *docs[3];
    FolioCollabBatch all;
    size_t i;
    int round;
    folio_collab_batch_init(&all);
    for (i = 0; i < 3; i++) {
        docs[i] = folio_collab_doc_new(actors[i]);
        assert(docs[i]);
    }
    assert(!folio_collab_doc_local_insert(docs[0], 0,
                                          "seed text\n", 10, &all));
    for (i = 1; i < 3; i++)
        assert(!folio_collab_doc_apply_batch(docs[i], &all, NULL));
    for (round = 0; round < 300; round++) {
        size_t replica = rng_next() % 3;
        size_t len = folio_collab_doc_visible_len(docs[replica]);
        FolioCollabBatch generated;
        folio_collab_batch_init(&generated);
        if (len && rng_next() % 3 == 0) {
            size_t start = rng_next() % len;
            size_t end = start + 1 + rng_next() % 4;
            if (end > len) end = len;
            assert(!folio_collab_doc_local_delete(
                docs[replica], start, end, &generated));
        } else {
            char text[8];
            size_t offset = len ? rng_next() % (len + 1) : 0;
            size_t text_len = 1 + rng_next() % 5;
            size_t j;
            for (j = 0; j < text_len; j++)
                text[j] = (char)('a' + rng_next() % 26);
            text[text_len] = 0;
            assert(!folio_collab_doc_local_insert(
                docs[replica], offset, text, text_len, &generated));
        }
        for (i = 0; i < generated.count; i++)
            assert(!folio_collab_batch_append(&all, &generated.ops[i]));
        folio_collab_batch_free(&generated);
    }
    /* Shuffle all operations and deliver every one twice. */
    for (i = all.count; i > 1; i--) {
        size_t j = rng_next() % i;
        FolioCollabOp tmp = all.ops[i - 1];
        all.ops[i - 1] = all.ops[j];
        all.ops[j] = tmp;
    }
    for (i = 0; i < 3; i++) {
        assert(!folio_collab_doc_apply_batch(docs[i], &all, NULL));
        assert(!folio_collab_doc_apply_batch(docs[i], &all, NULL));
        assert(folio_collab_doc_pending_count(docs[i]) == 0);
    }
    {
        char *first = folio_collab_doc_text(docs[0], NULL);
        assert(first);
        for (i = 1; i < 3; i++) {
            char *text = folio_collab_doc_text(docs[i], NULL);
            assert(text && !strcmp(first, text));
            free(text);
        }
        free(first);
    }
    folio_collab_batch_free(&all);
    for (i = 0; i < 3; i++) folio_collab_doc_free(docs[i]);
}

static void test_malformed_and_versions(void)
{
    FolioCollabDoc *doc = folio_collab_doc_new("aaaaaaaaaaaaaaaa");
    FolioCollabBatch batch, missing;
    FolioCollabOp op;
    FolioCollabVersion *versions = NULL;
    size_t count = 0;
    assert(doc);
    folio_collab_batch_init(&batch);
    assert(!folio_collab_doc_local_insert(doc, 0, "abc", 3, &batch));
    memset(&op, 0, sizeof op);
    op.kind = FOLIO_COLLAB_OP_INSERT;
    strcpy(op.actor, "bbbbbbbbbbbbbbbb");
    op.counter = 1;
    op.text = "\xff";
    op.text_len = 1;
    assert(folio_collab_doc_apply(doc, &op, NULL) < 0);
    assert(!folio_collab_doc_versions(doc, &versions, &count));
    assert(count == 1 && versions[0].counter == 1);
    folio_collab_batch_init(&missing);
    assert(!folio_collab_doc_ops_after(doc, NULL, 0, &missing));
    assert(missing.count == 1);
    folio_collab_batch_free(&missing);
    folio_collab_batch_init(&missing);
    assert(!folio_collab_doc_ops_after(doc, versions, count, &missing));
    assert(missing.count == 0);
    free(versions);
    folio_collab_batch_free(&missing);
    folio_collab_batch_free(&batch);
    folio_collab_doc_free(doc);
}

int main(void)
{
    test_basic_and_pending();
    test_concurrent_runs();
    test_randomized_convergence();
    test_malformed_and_versions();
    puts("collaboration CRDT tests passed");
    return 0;
}

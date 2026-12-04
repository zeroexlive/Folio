#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../assistant.h"

static char collected[256];
static size_t collected_len;
static int collect(void *user, const char *text, size_t len)
{
    (void)user;
    if (collected_len + len >= sizeof collected)
        return -1;
    memcpy(collected + collected_len, text, len);
    collected_len += len;
    collected[collected_len] = 0;
    return 0;
}
static int reject_delta(void *user, const char *text, size_t len)
{
    (void)user;
    (void)text;
    (void)len;
    return -1;
}

int main(void)
{
    char hash[65];
    char error[192];
    char endpoint[768];
    FolioAssistantProfile profile;
    FolioAssistantProfile loaded;
    FolioAssistantAttachment attachment;
    FolioAssistantRequest request;
    char *json;
    char *payload;
    char dir[] = "/tmp/folio-assistant-test-XXXXXX";
    char path[512];
    struct stat st;
    FolioAssistantSseParser parser;
    const char *stream =
        ": keepalive\n"
        "data: {\"choices\":[{\"delta\":{\"content\":\"hel\"}}]}\n\n"
        "data: {\"choices\":[{\"delta\":{\"content\":\"lo\"},"
        "\"finish_reason\":\"stop\"}],\"usage\":{\"prompt_tokens\":3,"
        "\"completion_tokens\":2}}\n\n"
        "data: [DONE]\n\n";
    size_t i;

    folio_assistant_sha256_hex("", 0, hash);
    assert(!strcmp(hash,
                   "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
    folio_assistant_sha256_hex("abc", 3, hash);
    assert(!strcmp(hash,
                   "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));

    folio_assistant_profile_defaults(&profile);
    snprintf(profile.base_url, sizeof profile.base_url,
             "http://127.0.0.1:11434/v1");
    snprintf(profile.model, sizeof profile.model, "fake-model");
    profile.credential_type = FOLIO_ASSISTANT_CREDENTIAL_ENV;
    snprintf(profile.credential_name, sizeof profile.credential_name,
             "FOLIO_TEST_KEY");
    assert(!folio_assistant_profile_validate(&profile, error, sizeof error));
    assert(folio_assistant_profile_is_loopback(&profile));
    assert(!folio_assistant_endpoint(&profile, false, endpoint,
                                     sizeof endpoint));
    assert(!strcmp(endpoint, "http://127.0.0.1:11434/v1/chat/completions"));
    assert(!folio_assistant_endpoint(&profile, true, endpoint,
                                     sizeof endpoint));
    assert(!strcmp(endpoint, "http://127.0.0.1:11434/v1/models"));

    snprintf(profile.base_url, sizeof profile.base_url,
             "http://example.com/v1");
    assert(folio_assistant_profile_validate(&profile, error, sizeof error));
    snprintf(profile.base_url, sizeof profile.base_url,
             "https://user@example.com/v1?key=secret");
    assert(folio_assistant_profile_validate(&profile, error, sizeof error));
    snprintf(profile.base_url, sizeof profile.base_url,
             "https://example.com/v1");
    snprintf(profile.credential_name, sizeof profile.credential_name,
             "BAD-NAME");
    assert(folio_assistant_profile_validate(&profile, error, sizeof error));
    snprintf(profile.credential_name, sizeof profile.credential_name,
             "FOLIO_TEST_KEY");
    profile.context_bytes = 512;
    assert(folio_assistant_profile_validate(&profile, error, sizeof error));
    profile.context_bytes = 262144;

    assert(mkdtemp(dir));
    snprintf(path, sizeof path, "%s/nested/assistant.json", dir);
    assert(!folio_assistant_profile_save(path, &profile));
    assert(!stat(path, &st));
    assert((st.st_mode & 0777) == 0600);
    assert(!folio_assistant_profile_load(path, &loaded));
    assert(loaded.configured);
    assert(!strcmp(loaded.model, "fake-model"));
    assert(!strcmp(loaded.credential_name, "FOLIO_TEST_KEY"));
    assert(!folio_assistant_profile_clear(path));
    assert(folio_assistant_profile_load(path, &loaded) == 1);
    {
        char nested[512];
        snprintf(nested, sizeof nested, "%s/nested", dir);
        rmdir(nested);
        rmdir(dir);
    }

    assert(!folio_assistant_attachment_init(
        &attachment, "selection", FOLIO_ASSISTANT_ATTACHMENT_SELECTION,
        "src/main.c", 10, 15, 7, "hello", 5));
    assert(!folio_assistant_attachment_set_document(
        &attachment, 42, "0123456789hello world", 21));
    json = folio_assistant_build_start(
        2, 9, FOLIO_ASSISTANT_MODE_EDIT_PROPOSAL, &profile, "Explain",
        &attachment, 1);
    assert(json);
    assert(!strstr(json, "secret-value"));
    assert(!folio_assistant_parse_start(json, strlen(json), &request, error,
                                        sizeof error));
    assert(request.generation == 9);
    assert(request.mode == FOLIO_ASSISTANT_MODE_EDIT_PROPOSAL);
    assert(request.attachment_count == 1);
    assert(request.attachments[0].document_id == 42);
    assert(strlen(request.attachments[0].base_sha256) == 64);
    assert(!strcmp(request.attachments[0].text, "hello"));
    payload = folio_assistant_build_provider_payload(&request);
    assert(payload);
    assert(strstr(payload, "\"stream\":true"));
    assert(strstr(payload, "hello"));
    assert(strstr(payload, "exactly one JSON object"));
    assert(strstr(payload, "Document ID: 42"));
    assert(!strstr(payload, "\"tools\""));
    free(payload);
    folio_assistant_request_free(&request);

    /* Tampered attachment text must fail its manifest hash. */
    {
        char *tampered = strdup(json);
        char *hello = strstr(tampered, "hello");
        assert(hello);
        hello[0] = 'H';
        assert(folio_assistant_parse_start(tampered, strlen(tampered),
                                           &request, error, sizeof error));
        free(tampered);
    }
    free(json);


    /* Structured edit proposals: multi-file apply, selected hunks, stale,
     * overlap, malformed, outside-context, and capacity checks. */
    {
        const char *doc1 = "hello world\n";
        const char *doc2 = "abc\n";
        char base1[65], base2[65];
        char proposal_json[4096];
        FolioAssistantAttachment attachments[2];
        FolioAssistantEditTarget targets[2];
        size_t target_count = 0;
        FolioAssistantEditProposal proposal;
        FolioAssistantDocumentSnapshot snapshots[2];
        FolioAssistantMutableDocument mutable_docs[2];
        char code1[64], code2[64];
        bool selected[2] = {true, true};
        char *diff;

        folio_assistant_sha256_hex(doc1, strlen(doc1), base1);
        folio_assistant_sha256_hex(doc2, strlen(doc2), base2);
        assert(!folio_assistant_attachment_init(
            &attachments[0], "doc-42", FOLIO_ASSISTANT_ATTACHMENT_FILE,
            "src/main.c", 0, strlen(doc1), 7, doc1, strlen(doc1)));
        assert(!folio_assistant_attachment_set_document(
            &attachments[0], 42, doc1, strlen(doc1)));
        assert(!folio_assistant_attachment_init(
            &attachments[1], "doc-43", FOLIO_ASSISTANT_ATTACHMENT_FILE,
            "src/other.c", 0, strlen(doc2), 2, doc2, strlen(doc2)));
        assert(!folio_assistant_attachment_set_document(
            &attachments[1], 43, doc2, strlen(doc2)));
        assert(!folio_assistant_edit_targets_from_attachments(
            attachments, 2, targets, 2, &target_count, error, sizeof error));
        assert(target_count == 2);

        snprintf(proposal_json, sizeof proposal_json,
                 "{\"version\":1,\"summary\":\"Update two files\",\"edits\":["
                 "{\"documentId\":42,\"generation\":7,\"path\":\"src/main.c\","
                 "\"baseSha256\":\"%s\",\"start\":0,\"end\":5,"
                 "\"expectedText\":\"hello\",\"replacement\":\"goodbye\","
                 "\"rationale\":\"Change greeting\"},"
                 "{\"documentId\":43,\"generation\":2,\"path\":\"src/other.c\","
                 "\"baseSha256\":\"%s\",\"start\":4,\"end\":4,"
                 "\"expectedText\":\"\",\"replacement\":\"xyz\\n\","
                 "\"rationale\":\"Append marker\"}]}",
                 base1, base2);
        assert(!folio_assistant_edit_proposal_parse(
            proposal_json, strlen(proposal_json), &proposal, error,
            sizeof error));
        assert(proposal.edit_count == 2);
        strcpy(code1, doc1);
        strcpy(code2, doc2);
        snapshots[0] = (FolioAssistantDocumentSnapshot){
            42, 7, "src/main.c", code1, strlen(code1), sizeof code1};
        snapshots[1] = (FolioAssistantDocumentSnapshot){
            43, 2, "src/other.c", code2, strlen(code2), sizeof code2};
        assert(!folio_assistant_edit_proposal_preflight(
            &proposal, selected, targets, target_count, snapshots, 2, error,
            sizeof error));
        diff = folio_assistant_edit_proposal_diff(&proposal, selected,
                                                  snapshots, 2);
        assert(diff);
        assert(strstr(diff, "- hello"));
        assert(strstr(diff, "+ goodbye"));
        assert(strstr(diff, "Append marker"));
        free(diff);

        /* A stale second document prevents the first from changing. */
        snapshots[1].generation = 3;
        mutable_docs[0] = (FolioAssistantMutableDocument){
            42, 7, "src/main.c", code1, sizeof code1};
        mutable_docs[1] = (FolioAssistantMutableDocument){
            43, 3, "src/other.c", code2, sizeof code2};
        assert(folio_assistant_edit_proposal_apply(
            &proposal, selected, targets, target_count, mutable_docs, 2,
            error, sizeof error));
        assert(strstr(error, "stale"));
        assert(!strcmp(code1, doc1));
        assert(!strcmp(code2, doc2));

        /* Applying only the first selected hunk leaves the second alone. */
        selected[1] = false;
        mutable_docs[1].generation = 2;
        assert(!folio_assistant_edit_proposal_apply(
            &proposal, selected, targets, target_count, mutable_docs, 2,
            error, sizeof error));
        assert(!strcmp(code1, "goodbye world\n"));
        assert(!strcmp(code2, doc2));
        folio_assistant_edit_proposal_free(&proposal);

        /* Overlapping and malformed proposals are rejected at parse time. */
        snprintf(proposal_json, sizeof proposal_json,
                 "{\"version\":1,\"summary\":\"Overlap\",\"edits\":["
                 "{\"documentId\":42,\"generation\":7,\"path\":\"src/main.c\","
                 "\"baseSha256\":\"%s\",\"start\":0,\"end\":5,"
                 "\"expectedText\":\"hello\",\"replacement\":\"hi\","
                 "\"rationale\":\"One\"},"
                 "{\"documentId\":42,\"generation\":7,\"path\":\"src/main.c\","
                 "\"baseSha256\":\"%s\",\"start\":4,\"end\":11,"
                 "\"expectedText\":\"o world\",\"replacement\":\"o\","
                 "\"rationale\":\"Two\"}]}",
                 base1, base1);
        assert(folio_assistant_edit_proposal_parse(
            proposal_json, strlen(proposal_json), &proposal, error,
            sizeof error));
        assert(strstr(error, "overlapping"));
        assert(folio_assistant_edit_proposal_parse(
            "```json\n{}\n```", 14, &proposal, error, sizeof error));

        /* An edit outside the attached selection cannot preflight. */
        assert(!folio_assistant_attachment_init(
            &attachments[0], "selection",
            FOLIO_ASSISTANT_ATTACHMENT_SELECTION, "src/main.c", 0, 5, 7,
            doc1, 5));
        assert(!folio_assistant_attachment_set_document(
            &attachments[0], 42, doc1, strlen(doc1)));
        assert(!folio_assistant_edit_targets_from_attachments(
            attachments, 1, targets, 2, &target_count, error, sizeof error));
        snprintf(proposal_json, sizeof proposal_json,
                 "{\"version\":1,\"summary\":\"Outside\",\"edits\":["
                 "{\"documentId\":42,\"generation\":7,\"path\":\"src/main.c\","
                 "\"baseSha256\":\"%s\",\"start\":6,\"end\":11,"
                 "\"expectedText\":\"world\",\"replacement\":\"folio\","
                 "\"rationale\":\"Outside selection\"}]}",
                 base1);
        assert(!folio_assistant_edit_proposal_parse(
            proposal_json, strlen(proposal_json), &proposal, error,
            sizeof error));
        strcpy(code1, doc1);
        snapshots[0] = (FolioAssistantDocumentSnapshot){
            42, 7, "src/main.c", code1, strlen(code1), sizeof code1};
        selected[0] = true;
        assert(folio_assistant_edit_proposal_preflight(
            &proposal, selected, targets, target_count, snapshots, 1, error,
            sizeof error));
        assert(strstr(error, "outside"));
        snapshots[0].capacity = 8;
        targets[0].allowed_end = strlen(doc1);
        assert(folio_assistant_edit_proposal_preflight(
            &proposal, selected, targets, target_count, snapshots, 1, error,
            sizeof error));
        assert(strstr(error, "capacity"));
        folio_assistant_edit_proposal_free(&proposal);
    }

    folio_assistant_sse_init(&parser);
    collected[0] = 0;
    collected_len = 0;
    for (i = 0; stream[i]; i++)
        assert(!folio_assistant_sse_feed(&parser, stream + i, 1, collect,
                                         NULL));
    assert(!folio_assistant_sse_finish(&parser, collect, NULL));
    assert(!strcmp(collected, "hello"));
    assert(parser.has_usage);
    assert(parser.input_tokens == 3 && parser.output_tokens == 2);
    assert(!strcmp(parser.finish_reason, "stop"));
    folio_assistant_sse_free(&parser);

    folio_assistant_sse_init(&parser);
    assert(folio_assistant_sse_feed(&parser, "data: {not-json}\n\n", 18,
                                    collect, NULL) == -1);
    folio_assistant_sse_free(&parser);

    folio_assistant_sse_init(&parser);
    assert(folio_assistant_sse_feed(
               &parser,
               "data: {\"choices\":[{\"delta\":{\"content\":\"x\"}}]}\n\n",
               49, reject_delta, NULL) == -2);
    folio_assistant_sse_free(&parser);

    puts("assistant core tests passed");
    return 0;
}

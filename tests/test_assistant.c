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
    json = folio_assistant_build_start(2, 9, &profile, "Explain", &attachment,
                                       1);
    assert(json);
    assert(!strstr(json, "secret-value"));
    assert(!folio_assistant_parse_start(json, strlen(json), &request, error,
                                        sizeof error));
    assert(request.generation == 9);
    assert(request.attachment_count == 1);
    assert(!strcmp(request.attachments[0].text, "hello"));
    payload = folio_assistant_build_provider_payload(&request);
    assert(payload);
    assert(strstr(payload, "\"stream\":true"));
    assert(strstr(payload, "hello"));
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

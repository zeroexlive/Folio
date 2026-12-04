#include "../helper_protocol.h"

#include <assert.h>
#include <stdlib.h>
#include <string.h>

static void expect_envelope(const char *json, FolioHelperKind kind) {
    FolioHelperEnvelope envelope;
    assert(!folio_helper_validate_envelope(json, strlen(json), &envelope));
    assert(envelope.kind == kind);
}

static void reject_envelope(const char *json) {
    FolioHelperEnvelope envelope;
    assert(folio_helper_validate_envelope(json, strlen(json), &envelope));
}

int main(void) {
    FolioHelperParser parser;
    FolioHelperEnvelope envelope;
    char *frame = NULL;
    char *message = NULL;
    size_t frame_len = 0;
    size_t message_len = 0;
    const char *request =
        "{\"jsonrpc\":\"2.0\",\"id\":7,\"method\":\"assistant/start\","
        "\"params\":{\"generation\":3}}";
    const char *second =
        "Content-Type: application/json\r\nContent-Length: 45\r\n\r\n"
        "{\"jsonrpc\":\"2.0\",\"method\":\"assistant/cancel\"}";

    folio_helper_parser_init(&parser);
    assert(!folio_helper_frame_encode(request, strlen(request), &frame,
                                      &frame_len));
    assert(!folio_helper_parser_feed(&parser, frame, 9));
    assert(!folio_helper_parser_next(&parser, &message, &message_len));
    assert(!folio_helper_parser_feed(&parser, frame + 9, frame_len - 9));
    assert(folio_helper_parser_next(&parser, &message, &message_len) == 1);
    assert(message_len == strlen(request));
    assert(!strcmp(message, request));
    assert(!folio_helper_validate_envelope(message, message_len, &envelope));
    assert(envelope.kind == FOLIO_HELPER_REQUEST && envelope.id == 7);
    assert(!strcmp(envelope.method, "assistant/start"));
    free(message);
    message = NULL;

    assert(strlen(second) > 44);
    assert(!folio_helper_parser_feed(&parser, second, strlen(second)));
    assert(folio_helper_parser_next(&parser, &message, &message_len) == 1);
    assert(!folio_helper_validate_envelope(message, message_len, &envelope));
    assert(envelope.kind == FOLIO_HELPER_NOTIFICATION && envelope.id == 0);
    free(message);
    free(frame);
    folio_helper_parser_free(&parser);

    folio_helper_parser_init(&parser);
    assert(!folio_helper_parser_feed(
        &parser, "Content-Length: 2\r\nContent-Length: 2\r\n\r\n{}",
        strlen("Content-Length: 2\r\nContent-Length: 2\r\n\r\n{}")));
    assert(folio_helper_parser_next(&parser, &message, &message_len) == -1);
    folio_helper_parser_free(&parser);

    folio_helper_parser_init(&parser);
    assert(!folio_helper_parser_feed(
        &parser, "Content-Length: 1048577\r\n\r\n",
        strlen("Content-Length: 1048577\r\n\r\n")));
    assert(folio_helper_parser_next(&parser, &message, &message_len) == -1);
    folio_helper_parser_free(&parser);

    folio_helper_parser_init(&parser);
    assert(!folio_helper_parser_feed(
        &parser, "X-Secret: nope\r\nContent-Length: 2\r\n\r\n{}",
        strlen("X-Secret: nope\r\nContent-Length: 2\r\n\r\n{}")));
    assert(folio_helper_parser_next(&parser, &message, &message_len) == -1);
    folio_helper_parser_free(&parser);

    expect_envelope("{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":null}",
                    FOLIO_HELPER_RESULT);
    expect_envelope(
        "{\"jsonrpc\":\"2.0\",\"id\":2,\"error\":{\"code\":-32000,"
        "\"message\":\"Provider unavailable\",\"data\":{\"retryable\":true}}}",
        FOLIO_HELPER_ERROR);
    assert(!folio_helper_validate_envelope(
        "{\"jsonrpc\":\"2.0\",\"id\":2,\"error\":{\"code\":-32000,"
        "\"message\":\"Provider unavailable\",\"data\":{\"retryable\":true}}}",
        strlen("{\"jsonrpc\":\"2.0\",\"id\":2,\"error\":{\"code\":-32000,"
               "\"message\":\"Provider unavailable\",\"data\":"
               "{\"retryable\":true}}}"),
        &envelope));
    assert(envelope.retryable);

    reject_envelope("{\"jsonrpc\":\"1.0\",\"id\":1,\"result\":null}");
    reject_envelope("{\"jsonrpc\":\"2.0\",\"id\":0,\"result\":null}");
    reject_envelope(
        "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"x\",\"result\":null}");
    reject_envelope(
        "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":null,\"error\":{}}");
    reject_envelope(
        "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"x\",\"params\":[]}");
    reject_envelope(
        "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":null,\"secret\":\"x\"}");
    reject_envelope("{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":null} junk");
    return 0;
}

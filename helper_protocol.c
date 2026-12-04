#include "helper_protocol.h"

#include <ctype.h>
#include <json-c/json.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void folio_helper_parser_init(FolioHelperParser *parser) {
    if (parser) memset(parser, 0, sizeof *parser);
}

void folio_helper_parser_free(FolioHelperParser *parser) {
    if (!parser) return;
    free(parser->data);
    memset(parser, 0, sizeof *parser);
}

int folio_helper_parser_feed(FolioHelperParser *parser, const char *data,
                             size_t len) {
    size_t limit = (size_t)FOLIO_HELPER_MAX_FRAME + FOLIO_HELPER_MAX_HEADER;
    size_t need;
    size_t cap;
    char *next;

    if (!parser || (!data && len)) return -1;
    if (len > limit || parser->len > limit - len) return -1;
    need = parser->len + len;
    if (need > parser->cap) {
        cap = parser->cap ? parser->cap : 4096;
        while (cap < need) {
            if (cap > limit / 2) {
                cap = limit;
                break;
            }
            cap *= 2;
        }
        next = realloc(parser->data, cap);
        if (!next) return -1;
        parser->data = next;
        parser->cap = cap;
    }
    if (len) memcpy(parser->data + parser->len, data, len);
    parser->len = need;
    return 0;
}

static int header_name_eq(const char *start, size_t len, const char *name) {
    size_t i;
    if (len != strlen(name)) return 0;
    for (i = 0; i < len; i++) {
        if (tolower((unsigned char)start[i]) !=
            tolower((unsigned char)name[i]))
            return 0;
    }
    return 1;
}

static int parse_header(const char *data, size_t len, size_t *body_len) {
    size_t pos = 0;
    int seen_length = 0;
    unsigned long long value = 0;

    while (pos < len) {
        size_t end = pos;
        size_t colon;
        size_t vstart;
        size_t vend;

        while (end + 1 < len && !(data[end] == '\r' && data[end + 1] == '\n'))
            end++;
        if (end + 1 >= len) return -1;
        if (end == pos) return -1;
        colon = pos;
        while (colon < end && data[colon] != ':') colon++;
        if (colon == pos || colon >= end) return -1;
        vstart = colon + 1;
        while (vstart < end &&
               (data[vstart] == ' ' || data[vstart] == '\t'))
            vstart++;
        vend = end;
        while (vend > vstart &&
               (data[vend - 1] == ' ' || data[vend - 1] == '\t'))
            vend--;

        if (header_name_eq(data + pos, colon - pos, "Content-Length")) {
            size_t i;
            if (seen_length || vstart == vend) return -1;
            seen_length = 1;
            for (i = vstart; i < vend; i++) {
                unsigned digit;
                if (!isdigit((unsigned char)data[i])) return -1;
                digit = (unsigned)(data[i] - '0');
                if (value > (ULLONG_MAX - digit) / 10) return -1;
                value = value * 10 + digit;
                if (value > FOLIO_HELPER_MAX_FRAME) return -1;
            }
            if (!value) return -1;
        } else if (!header_name_eq(data + pos, colon - pos, "Content-Type")) {
            return -1;
        }
        pos = end + 2;
    }
    if (!seen_length) return -1;
    *body_len = (size_t)value;
    return 0;
}

int folio_helper_parser_next(FolioHelperParser *parser, char **out,
                             size_t *out_len) {
    size_t i;
    size_t header_len = 0;
    size_t body_len = 0;
    size_t frame_len;
    char *message;

    if (!parser || !out || !out_len) return -1;
    *out = NULL;
    *out_len = 0;
    if (parser->len < 4) return 0;
    for (i = 0; i + 3 < parser->len && i < FOLIO_HELPER_MAX_HEADER; i++) {
        if (!memcmp(parser->data + i, "\r\n\r\n", 4)) {
            header_len = i + 4;
            break;
        }
    }
    if (!header_len) {
        return parser->len > FOLIO_HELPER_MAX_HEADER ? -1 : 0;
    }
    if (parse_header(parser->data, header_len - 2, &body_len)) return -1;
    frame_len = header_len + body_len;
    if (parser->len < frame_len) return 0;
    message = malloc(body_len + 1);
    if (!message) return -1;
    memcpy(message, parser->data + header_len, body_len);
    message[body_len] = 0;
    parser->len -= frame_len;
    if (parser->len)
        memmove(parser->data, parser->data + frame_len, parser->len);
    *out = message;
    *out_len = body_len;
    return 1;
}

int folio_helper_frame_encode(const char *json, size_t len, char **out,
                              size_t *out_len) {
    char header[64];
    int header_len;
    char *frame;

    if (!json || !len || len > FOLIO_HELPER_MAX_FRAME || !out || !out_len)
        return -1;
    header_len = snprintf(header, sizeof header,
                          "Content-Length: %zu\r\n\r\n", len);
    if (header_len < 0 || (size_t)header_len >= sizeof header) return -1;
    frame = malloc((size_t)header_len + len);
    if (!frame) return -1;
    memcpy(frame, header, (size_t)header_len);
    memcpy(frame + header_len, json, len);
    *out = frame;
    *out_len = (size_t)header_len + len;
    return 0;
}

static json_object *member(json_object *object, const char *key, int *present) {
    json_object *value = NULL;
    *present = json_object_object_get_ex(object, key, &value);
    return value;
}

int folio_helper_validate_envelope(const char *json, size_t len,
                                   FolioHelperEnvelope *out) {
    json_tokener *tokener;
    json_object *root = NULL;
    json_object *value;
    int present;
    int has_id, has_method, has_params, has_result, has_error;
    size_t consumed;
    int rc = -1;

    if (!json || !len || len > FOLIO_HELPER_MAX_FRAME || !out) return -1;
    memset(out, 0, sizeof *out);
    tokener = json_tokener_new();
    if (!tokener) return -1;
    root = json_tokener_parse_ex(tokener, json, (int)len);
    consumed = json_tokener_get_parse_end(tokener);
    if (!root || json_tokener_get_error(tokener) != json_tokener_success)
        goto done;
    while (consumed < len && isspace((unsigned char)json[consumed])) consumed++;
    if (consumed != len || !json_object_is_type(root, json_type_object))
        goto done;

    json_object_object_foreach(root, key, ignored) {
        (void)ignored;
        if (strcmp(key, "jsonrpc") && strcmp(key, "id") &&
            strcmp(key, "method") && strcmp(key, "params") &&
            strcmp(key, "result") && strcmp(key, "error"))
            goto done;
    }

    value = member(root, "jsonrpc", &present);
    if (!present || !json_object_is_type(value, json_type_string) ||
        strcmp(json_object_get_string(value), "2.0"))
        goto done;

    value = member(root, "id", &has_id);
    if (has_id) {
        if (!json_object_is_type(value, json_type_int)) goto done;
        out->id = json_object_get_int64(value);
        if (out->id <= 0) goto done;
    }
    value = member(root, "method", &has_method);
    if (has_method) {
        const char *method;
        size_t i, method_len;
        if (!json_object_is_type(value, json_type_string)) goto done;
        method = json_object_get_string(value);
        method_len = strlen(method);
        if (!method_len || method_len >= sizeof out->method) goto done;
        for (i = 0; i < method_len; i++) {
            unsigned char c = (unsigned char)method[i];
            if (c < 32 || c == 127) goto done;
        }
        memcpy(out->method, method, method_len + 1);
    }
    value = member(root, "params", &has_params);
    if (has_params && !json_object_is_type(value, json_type_object)) goto done;
    (void)member(root, "result", &has_result);
    value = member(root, "error", &has_error);

    if (has_method) {
        if (has_result || has_error) goto done;
        out->kind = has_id ? FOLIO_HELPER_REQUEST : FOLIO_HELPER_NOTIFICATION;
        rc = 0;
        goto done;
    }
    if (!has_id || has_params || has_result == has_error) goto done;
    if (has_result) {
        out->kind = FOLIO_HELPER_RESULT;
        rc = 0;
        goto done;
    }

    out->kind = FOLIO_HELPER_ERROR;
    if (!json_object_is_type(value, json_type_object)) goto done;
    {
        json_object *code = member(value, "code", &present);
        json_object *message;
        json_object *data;
        int has_data;
        if (!present || !json_object_is_type(code, json_type_int)) goto done;
        out->error_code = json_object_get_int64(code);
        message = member(value, "message", &present);
        if (!present || !json_object_is_type(message, json_type_string) ||
            !json_object_get_string(message)[0] ||
            strlen(json_object_get_string(message)) > 512)
            goto done;
        data = member(value, "data", &has_data);
        if (has_data) {
            json_object *retryable;
            int has_retryable;
            if (!json_object_is_type(data, json_type_object)) goto done;
            retryable = member(data, "retryable", &has_retryable);
            if (has_retryable) {
                if (!json_object_is_type(retryable, json_type_boolean))
                    goto done;
                out->retryable = json_object_get_boolean(retryable);
            }
        }
    }
    rc = 0;

done:
    if (root) json_object_put(root);
    json_tokener_free(tokener);
    return rc;
}

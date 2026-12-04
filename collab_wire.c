#define _POSIX_C_SOURCE 200809L
#include "collab_wire.h"

#include <json-c/json.h>
#include <stdlib.h>
#include <string.h>

bool folio_collab_id_valid(const char *id)
{
    size_t i, len;
    if (!id) return false;
    len = strlen(id);
    if (!len || len >= FOLIO_COLLAB_ID_CAP) return false;
    for (i = 0; i < len; i++) {
        char c = id[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '-' || c == '_' ||
              c == '.' || c == ':'))
            return false;
    }
    return true;
}

char *folio_collab_base64_encode(const unsigned char *data, size_t len)
{
    static const char table[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    char *out;
    size_t i, pos = 0;
    if (!data && len) return NULL;
    out = malloc(((len + 2) / 3) * 4 + 1);
    if (!out) return NULL;
    for (i = 0; i < len; i += 3) {
        unsigned v = (unsigned)data[i] << 16;
        int remain = (int)(len - i);
        if (remain > 1) v |= (unsigned)data[i + 1] << 8;
        if (remain > 2) v |= data[i + 2];
        out[pos++] = table[(v >> 18) & 63];
        out[pos++] = table[(v >> 12) & 63];
        out[pos++] = remain > 1 ? table[(v >> 6) & 63] : '=';
        out[pos++] = remain > 2 ? table[v & 63] : '=';
    }
    out[pos] = 0;
    return out;
}

static int base64_value(char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

int folio_collab_base64_decode(const char *text, unsigned char **out,
                               size_t *len_out)
{
    size_t len, i, pos = 0, pad = 0;
    unsigned char *data;
    if (!text || !out || !len_out) return -1;
    *out = NULL;
    *len_out = 0;
    len = strlen(text);
    if (!len || len % 4 || len > FOLIO_COLLAB_MAX_PAYLOAD * 2) return -1;
    if (text[len - 1] == '=') pad++;
    if (len > 1 && text[len - 2] == '=') pad++;
    data = malloc(len / 4 * 3 + 1);
    if (!data) return -1;
    for (i = 0; i < len; i += 4) {
        int v[4], j;
        unsigned triple;
        for (j = 0; j < 4; j++) {
            char c = text[i + j];
            if (c == '=') {
                if (i + (size_t)j < len - pad) { free(data); return -1; }
                v[j] = 0;
            } else {
                v[j] = base64_value(c);
                if (v[j] < 0) { free(data); return -1; }
            }
        }
        triple = ((unsigned)v[0] << 18) | ((unsigned)v[1] << 12) |
                 ((unsigned)v[2] << 6) | (unsigned)v[3];
        data[pos++] = (unsigned char)(triple >> 16);
        if (!(i + 4 == len && pad >= 2))
            data[pos++] = (unsigned char)(triple >> 8);
        if (!(i + 4 == len && pad >= 1))
            data[pos++] = (unsigned char)triple;
    }
    data[pos] = 0;
    *out = data;
    *len_out = pos;
    return 0;
}

static bool get_string(json_object *obj, const char *key, const char **out)
{
    json_object *value;
    if (!json_object_object_get_ex(obj, key, &value) ||
        !json_object_is_type(value, json_type_string))
        return false;
    *out = json_object_get_string(value);
    return *out != NULL;
}

static bool get_u64(json_object *obj, const char *key, uint64_t *out)
{
    json_object *value;
    int64_t n;
    if (!json_object_object_get_ex(obj, key, &value) ||
        !json_object_is_type(value, json_type_int))
        return false;
    n = json_object_get_int64(value);
    if (n < 0) return false;
    *out = (uint64_t)n;
    return true;
}

static bool get_size(json_object *obj, const char *key, size_t *out)
{
    uint64_t n;
    if (!get_u64(obj, key, &n) || n > FOLIO_COLLAB_MAX_TEXT) return false;
    *out = (size_t)n;
    return true;
}

char *folio_collab_batch_to_json(const char *doc_id,
                                 const FolioCollabBatch *batch)
{
    json_object *root, *ops;
    const char *json;
    char *copy;
    size_t i;
    if (!folio_collab_id_valid(doc_id) || !batch ||
        batch->count > FOLIO_COLLAB_MAX_BATCH_OPS)
        return NULL;
    root = json_object_new_object();
    ops = json_object_new_array();
    if (!root || !ops) {
        json_object_put(root); json_object_put(ops); return NULL;
    }
    json_object_object_add(root, "version", json_object_new_int(1));
    json_object_object_add(root, "docId", json_object_new_string(doc_id));
    for (i = 0; i < batch->count; i++) {
        const FolioCollabOp *op = &batch->ops[i];
        json_object *item = json_object_new_object();
        if (!item) { json_object_put(root); json_object_put(ops); return NULL; }
        json_object_object_add(item, "kind", json_object_new_string(
            op->kind == FOLIO_COLLAB_OP_INSERT ? "insert" : "delete"));
        json_object_object_add(item, "actor",
                               json_object_new_string(op->actor));
        json_object_object_add(item, "counter",
                               json_object_new_int64((int64_t)op->counter));
        if (op->kind == FOLIO_COLLAB_OP_INSERT) {
            char *encoded = folio_collab_base64_encode(
                (const unsigned char *)op->text, op->text_len);
            if (!encoded) {
                json_object_put(item); json_object_put(root);
                json_object_put(ops); return NULL;
            }
            json_object_object_add(item, "parentActor",
                json_object_new_string(op->parent_actor));
            json_object_object_add(item, "parentCounter",
                json_object_new_int64((int64_t)op->parent_counter));
            json_object_object_add(item, "parentOffset",
                json_object_new_int64((int64_t)op->parent_offset));
            json_object_object_add(item, "text",
                                   json_object_new_string(encoded));
            free(encoded);
        } else {
            json_object_object_add(item, "targetActor",
                json_object_new_string(op->target_actor));
            json_object_object_add(item, "targetCounter",
                json_object_new_int64((int64_t)op->target_counter));
            json_object_object_add(item, "targetOffset",
                json_object_new_int64((int64_t)op->target_offset));
            json_object_object_add(item, "targetLen",
                json_object_new_int64((int64_t)op->target_len));
        }
        json_object_array_add(ops, item);
    }
    json_object_object_add(root, "ops", ops);
    json = json_object_to_json_string_ext(root, JSON_C_TO_STRING_PLAIN);
    copy = json ? strdup(json) : NULL;
    json_object_put(root);
    return copy;
}

int folio_collab_batch_from_json(const char *json, size_t len,
                                 char *doc_id, size_t doc_id_cap,
                                 FolioCollabBatch *batch)
{
    json_object *root, *ops, *version;
    const char *id;
    size_t i, count;
    if (!json || !len || len > FOLIO_COLLAB_MAX_PAYLOAD || !doc_id ||
        doc_id_cap < FOLIO_COLLAB_ID_CAP || !batch)
        return -1;
    {
        json_tokener *tokener = json_tokener_new();
        if (!tokener) return -1;
        root = json_tokener_parse_ex(tokener, json, (int)len);
        json_tokener_free(tokener);
    }
    if (!root || !json_object_is_type(root, json_type_object)) {
        json_object_put(root);
        return -1;
    }
    if (!json_object_object_get_ex(root, "version", &version) ||
        json_object_get_int(version) != 1 ||
        !get_string(root, "docId", &id) || !folio_collab_id_valid(id) ||
        !json_object_object_get_ex(root, "ops", &ops) ||
        !json_object_is_type(ops, json_type_array)) {
        json_object_put(root);
        return -1;
    }
    count = json_object_array_length(ops);
    if (count > FOLIO_COLLAB_MAX_BATCH_OPS) {
        json_object_put(root);
        return -1;
    }
    strcpy(doc_id, id);
    for (i = 0; i < count; i++) {
        json_object *item = json_object_array_get_idx(ops, i);
        FolioCollabOp op;
        const char *kind, *actor;
        uint64_t counter;
        memset(&op, 0, sizeof op);
        if (!item || !json_object_is_type(item, json_type_object) ||
            !get_string(item, "kind", &kind) ||
            !get_string(item, "actor", &actor) ||
            !folio_collab_actor_valid(actor) ||
            !get_u64(item, "counter", &counter) || !counter) {
            json_object_put(root);
            return -1;
        }
        strcpy(op.actor, actor);
        op.counter = counter;
        if (!strcmp(kind, "insert")) {
            const char *parent_actor, *encoded;
            unsigned char *decoded;
            size_t decoded_len;
            op.kind = FOLIO_COLLAB_OP_INSERT;
            if (!get_string(item, "parentActor", &parent_actor) ||
                !get_u64(item, "parentCounter", &op.parent_counter) ||
                !get_size(item, "parentOffset", &op.parent_offset) ||
                !get_string(item, "text", &encoded) ||
                folio_collab_base64_decode(encoded, &decoded,
                                           &decoded_len)) {
                json_object_put(root);
                return -1;
            }
            if (op.parent_counter) {
                if (!folio_collab_actor_valid(parent_actor)) {
                    free(decoded); json_object_put(root); return -1;
                }
                strcpy(op.parent_actor, parent_actor);
            }
            op.text = (char *)decoded;
            op.text_len = decoded_len;
            if (folio_collab_batch_append(batch, &op)) {
                free(decoded); json_object_put(root); return -1;
            }
            free(decoded);
        } else if (!strcmp(kind, "delete")) {
            const char *target_actor;
            op.kind = FOLIO_COLLAB_OP_DELETE;
            if (!get_string(item, "targetActor", &target_actor) ||
                !folio_collab_actor_valid(target_actor) ||
                !get_u64(item, "targetCounter", &op.target_counter) ||
                !get_size(item, "targetOffset", &op.target_offset) ||
                !get_size(item, "targetLen", &op.target_len)) {
                json_object_put(root);
                return -1;
            }
            strcpy(op.target_actor, target_actor);
            if (folio_collab_batch_append(batch, &op)) {
                json_object_put(root);
                return -1;
            }
        } else {
            json_object_put(root);
            return -1;
        }
    }
    json_object_put(root);
    return 0;
}

char *folio_collab_presence_to_json(const FolioCollabPresence *presence)
{
    json_object *root;
    const char *json;
    char *copy;
    if (!presence || !folio_collab_id_valid(presence->doc_id)) return NULL;
    root = json_object_new_object();
    if (!root) return NULL;
    json_object_object_add(root, "version", json_object_new_int(1));
    json_object_object_add(root, "docId",
                           json_object_new_string(presence->doc_id));
    json_object_object_add(root, "cursor",
        json_object_new_int64((int64_t)presence->cursor));
    json_object_object_add(root, "selectionStart",
        json_object_new_int64((int64_t)presence->selection_start));
    json_object_object_add(root, "selectionEnd",
        json_object_new_int64((int64_t)presence->selection_end));
    json_object_object_add(root, "typing",
                           json_object_new_boolean(presence->typing));
    json = json_object_to_json_string_ext(root, JSON_C_TO_STRING_PLAIN);
    copy = json ? strdup(json) : NULL;
    json_object_put(root);
    return copy;
}

int folio_collab_presence_from_json(const char *json, size_t len,
                                    FolioCollabPresence *presence)
{
    json_object *root, *version, *typing;
    const char *id;
    if (!json || !len || len > 65536 || !presence) return -1;
    memset(presence, 0, sizeof *presence);
    {
        json_tokener *tokener = json_tokener_new();
        if (!tokener) return -1;
        root = json_tokener_parse_ex(tokener, json, (int)len);
        json_tokener_free(tokener);
    }
    if (!root || !json_object_is_type(root, json_type_object) ||
        !json_object_object_get_ex(root, "version", &version) ||
        json_object_get_int(version) != 1 ||
        !get_string(root, "docId", &id) || !folio_collab_id_valid(id) ||
        !get_size(root, "cursor", &presence->cursor) ||
        !get_size(root, "selectionStart", &presence->selection_start) ||
        !get_size(root, "selectionEnd", &presence->selection_end) ||
        !json_object_object_get_ex(root, "typing", &typing) ||
        !json_object_is_type(typing, json_type_boolean)) {
        json_object_put(root);
        return -1;
    }
    strcpy(presence->doc_id, id);
    presence->typing = json_object_get_boolean(typing);
    json_object_put(root);
    return 0;
}

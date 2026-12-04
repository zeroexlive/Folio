#define _POSIX_C_SOURCE 200809L
#include "collab_crdt.h"
#include "collab_wire.h"
#include "helper_protocol.h"

#include <fcntl.h>
#include <json-c/json.h>
#include <libwebsockets.h>
#include <poll.h>
#include <signal.h>
#include <sodium.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* Phase 5.4 collaboration helper.
 *
 * The editor never links libwebsockets or libsodium. This optional process
 * owns the WebSocket connection, room key, CRDT replicas, presence,
 * reconnect, and bounded offline queue. Plain ws:// is accepted only for
 * loopback; remote relays require wss://. Payloads are encrypted with
 * XChaCha20-Poly1305; the relay still sees room/document/sender metadata.
 */
#define MAX_DOCS 10
#define MAX_PEERS 8
#define MAX_QUEUE_MESSAGES 10000
#define MAX_QUEUE_BYTES (4 * 1024 * 1024)
#define MAX_WS_MESSAGE (1024 * 1024)

typedef struct {
    char doc_id[FOLIO_COLLAB_ID_CAP];
    char display_path[512];
    FolioCollabDoc *crdt;
    bool mapped;
    bool known;
} HostDoc;

typedef struct {
    char sender_id[33];
    char display_name[65];
    char role[16];
    char presence_doc[FOLIO_COLLAB_ID_CAP];
    size_t cursor;
    size_t selection_start;
    size_t selection_end;
    bool typing;
    long long presence_at_ms;
} HostPeer;

static struct lws_context *ws_context;
static struct lws *ws_wsi;
static bool started;
static bool connected;
static bool joined;
static bool manual_disconnect;
static bool fatal_error;
static bool ws_closing;
static bool shutting_down;
static char relay_host[256];
static bool relay_tls;
static long long room_epoch = 1;
static int relay_port;
static char relay_path[256];
static char room_id[FOLIO_COLLAB_ID_CAP];
static char display_name[65];
static char role[16];
static char auth_token[129];
static unsigned char room_key[crypto_aead_xchacha20poly1305_ietf_KEYBYTES];
static char actor_id[33];
static char sender_id[33];
static uint64_t sequence_number;
static HostDoc docs[MAX_DOCS];
static size_t doc_count;
static HostPeer peers[MAX_PEERS];
static size_t peer_count;
static char **out_queue;
static size_t out_count;
static size_t out_cap;
static size_t out_head;
static size_t out_bytes;
static char *fragment;
static size_t fragment_len;
static size_t fragment_cap;
static long long reconnect_at_ms;
static char status_error[256];

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static bool get_string(json_object *obj, const char *key, const char **out)
{
    json_object *value;
    if (!obj || !json_object_object_get_ex(obj, key, &value) ||
        !json_object_is_type(value, json_type_string))
        return false;
    *out = json_object_get_string(value);
    return *out != NULL;
}

static bool get_size(json_object *obj, const char *key, size_t *out)
{
    json_object *value;
    int64_t n;
    if (!obj || !json_object_object_get_ex(obj, key, &value) ||
        !json_object_is_type(value, json_type_int))
        return false;
    n = json_object_get_int64(value);
    if (n < 0 || n > FOLIO_COLLAB_MAX_TEXT) return false;
    *out = (size_t)n;
    return true;
}

static int ipc_write_json(json_object *obj)
{
    const char *json = json_object_to_json_string_ext(
        obj, JSON_C_TO_STRING_PLAIN);
    char *frame = NULL;
    size_t frame_len = 0, written = 0;
    int rc = -1;
    if (json && !folio_helper_frame_encode(json, strlen(json),
                                           &frame, &frame_len)) {
        rc = 0;
        while (written < frame_len) {
            ssize_t n = write(STDOUT_FILENO, frame + written,
                              frame_len - written);
            if (n <= 0) { rc = -1; break; }
            written += (size_t)n;
        }
    }
    free(frame);
    json_object_put(obj);
    return rc;
}

static void ipc_notify(const char *method, json_object *params)
{
    json_object *obj = json_object_new_object();
    if (!obj) { json_object_put(params); return; }
    json_object_object_add(obj, "jsonrpc", json_object_new_string("2.0"));
    json_object_object_add(obj, "method", json_object_new_string(method));
    json_object_object_add(obj, "params", params);
    ipc_write_json(obj);
}

static void ipc_result(long long id, json_object *result)
{
    json_object *obj = json_object_new_object();
    if (!obj) { json_object_put(result); return; }
    json_object_object_add(obj, "jsonrpc", json_object_new_string("2.0"));
    json_object_object_add(obj, "id", json_object_new_int64(id));
    json_object_object_add(obj, "result", result);
    ipc_write_json(obj);
}

static void ipc_error(long long id, const char *message)
{
    json_object *obj = json_object_new_object();
    json_object *error = json_object_new_object();
    if (!obj || !error) {
        json_object_put(obj); json_object_put(error); return;
    }
    json_object_object_add(error, "code", json_object_new_int(-32000));
    json_object_object_add(error, "message",
                           json_object_new_string(message));
    json_object_object_add(obj, "jsonrpc", json_object_new_string("2.0"));
    json_object_object_add(obj, "id", json_object_new_int64(id));
    json_object_object_add(obj, "error", error);
    ipc_write_json(obj);
}

static size_t queued_count(void)
{
    return out_count - out_head;
}

static void notify_status(const char *state)
{
    json_object *params = json_object_new_object();
    json_object_object_add(params, "state", json_object_new_string(state));
    json_object_object_add(params, "roomId",
                           json_object_new_string(room_id));
    json_object_object_add(params, "role", json_object_new_string(role));
    json_object_object_add(params, "senderId",
                           json_object_new_string(sender_id));
    json_object_object_add(params, "epoch",
                           json_object_new_int64(room_epoch));
    json_object_object_add(params, "queued",
                           json_object_new_int64((int64_t)queued_count()));
    json_object_object_add(params, "error",
                           json_object_new_string(status_error));
    ipc_notify("collab/status", params);
}

static void notify_error(const char *code, const char *message)
{
    json_object *params = json_object_new_object();
    snprintf(status_error, sizeof status_error, "%s", message);
    json_object_object_add(params, "code", json_object_new_string(code));
    json_object_object_add(params, "message",
                           json_object_new_string(message));
    ipc_notify("collab/error", params);
}

static int queue_relay_json(const char *json, bool allow_offline)
{
    char *copy;
    size_t len;
    if (!json) return -1;
    len = strlen(json);
    if (!allow_offline && !joined) return -1;
    if (queued_count() >= MAX_QUEUE_MESSAGES ||
        out_bytes + len > MAX_QUEUE_BYTES)
        return -1;
    if (out_count == out_cap) {
        size_t next = out_cap ? out_cap * 2 : 16;
        char **tmp = realloc(out_queue, next * sizeof *tmp);
        if (!tmp) return -1;
        out_queue = tmp;
        out_cap = next;
    }
    copy = strdup(json);
    if (!copy) return -1;
    out_queue[out_count++] = copy;
    out_bytes += len;
    if (ws_wsi && joined) lws_callback_on_writable(ws_wsi);
    return 0;
}

static int queue_relay_object(json_object *obj, bool allow_offline)
{
    const char *json = json_object_to_json_string_ext(
        obj, JSON_C_TO_STRING_PLAIN);
    int rc = json ? queue_relay_json(json, allow_offline) : -1;
    json_object_put(obj);
    return rc;
}

static char *encrypt_payload_key(const char *doc_id, const char *update_id,
                                 const char *plaintext,
                                 const unsigned char *key)
{
    size_t plain_len = strlen(plaintext);
    size_t cipher_len = plain_len +
        crypto_aead_xchacha20poly1305_ietf_ABYTES;
    size_t total = crypto_aead_xchacha20poly1305_ietf_NPUBBYTES +
                   cipher_len;
    unsigned char *buffer = malloc(total);
    char ad[512];
    char *encoded;
    unsigned long long actual = 0;
    if (!buffer) return NULL;
    randombytes_buf(buffer, crypto_aead_xchacha20poly1305_ietf_NPUBBYTES);
    snprintf(ad, sizeof ad, "%s|%s|%s|%s", room_id, doc_id,
             sender_id, update_id);
    if (crypto_aead_xchacha20poly1305_ietf_encrypt(
            buffer + crypto_aead_xchacha20poly1305_ietf_NPUBBYTES,
            &actual, (const unsigned char *)plaintext, plain_len,
            (const unsigned char *)ad, strlen(ad), NULL, buffer,
            key)) {
        free(buffer);
        return NULL;
    }
    encoded = folio_collab_base64_encode(buffer, total);
    free(buffer);
    return encoded;
}

static char *encrypt_payload(const char *doc_id, const char *update_id,
                             const char *plaintext)
{
    return encrypt_payload_key(doc_id, update_id, plaintext, room_key);
}

static char *decrypt_payload_key(const char *doc_id, const char *sender,
                                 const char *update_id,
                                 const char *encoded,
                                 const unsigned char *key)
{
    unsigned char *buffer = NULL;
    size_t total = 0, plain_cap;
    unsigned char *plain;
    unsigned long long plain_len = 0;
    char ad[512];
    if (folio_collab_base64_decode(encoded, &buffer, &total) ||
        total <= crypto_aead_xchacha20poly1305_ietf_NPUBBYTES +
                     crypto_aead_xchacha20poly1305_ietf_ABYTES) {
        free(buffer);
        return NULL;
    }
    plain_cap = total - crypto_aead_xchacha20poly1305_ietf_NPUBBYTES -
                crypto_aead_xchacha20poly1305_ietf_ABYTES;
    plain = malloc(plain_cap + 1);
    if (!plain) { free(buffer); return NULL; }
    snprintf(ad, sizeof ad, "%s|%s|%s|%s", room_id, doc_id,
             sender, update_id);
    if (crypto_aead_xchacha20poly1305_ietf_decrypt(
            plain, &plain_len, NULL,
            buffer + crypto_aead_xchacha20poly1305_ietf_NPUBBYTES,
            total - crypto_aead_xchacha20poly1305_ietf_NPUBBYTES,
            (const unsigned char *)ad, strlen(ad), buffer, key)) {
        free(buffer);
        free(plain);
        return NULL;
    }
    plain[plain_len] = 0;
    free(buffer);
    return (char *)plain;
}

static char *decrypt_payload(const char *doc_id, const char *sender,
                             const char *update_id, const char *encoded)
{
    return decrypt_payload_key(doc_id, sender, update_id, encoded, room_key);
}

static HostDoc *find_doc(const char *doc_id, bool create)
{
    size_t i;
    for (i = 0; i < doc_count; i++) {
        if (!strcmp(docs[i].doc_id, doc_id)) return &docs[i];
    }
    if (!create || doc_count >= MAX_DOCS) return NULL;
    memset(&docs[doc_count], 0, sizeof docs[doc_count]);
    strcpy(docs[doc_count].doc_id, doc_id);
    docs[doc_count].crdt = folio_collab_doc_new(actor_id);
    if (!docs[doc_count].crdt) return NULL;
    return &docs[doc_count++];
}

static void notify_document(HostDoc *doc)
{
    json_object *params = json_object_new_object();
    json_object_object_add(params, "docId",
                           json_object_new_string(doc->doc_id));
    json_object_object_add(params, "displayPath",
                           json_object_new_string(doc->display_path));
    ipc_notify("collab/document", params);
}

static void notify_remote_text(HostDoc *doc)
{
    char *text = folio_collab_doc_text(doc->crdt, NULL);
    json_object *params;
    if (!text) return;
    params = json_object_new_object();
    json_object_object_add(params, "docId",
                           json_object_new_string(doc->doc_id));
    json_object_object_add(params, "text", json_object_new_string(text));
    free(text);
    ipc_notify("collab/remote-text", params);
}

static void notify_peers(void)
{
    json_object *params = json_object_new_object();
    json_object *array = json_object_new_array();
    size_t i;
    long long now = now_ms();
    for (i = 0; i < peer_count; i++) {
        json_object *peer = json_object_new_object();
        bool fresh = peers[i].presence_at_ms &&
                     now - peers[i].presence_at_ms < 10000;
        json_object_object_add(peer, "senderId",
            json_object_new_string(peers[i].sender_id));
        json_object_object_add(peer, "displayName",
            json_object_new_string(peers[i].display_name));
        json_object_object_add(peer, "role",
            json_object_new_string(peers[i].role));
        json_object_object_add(peer, "docId",
            json_object_new_string(fresh ? peers[i].presence_doc : ""));
        json_object_object_add(peer, "cursor",
            json_object_new_int64(fresh ? (int64_t)peers[i].cursor : 0));
        json_object_object_add(peer, "selectionStart",
            json_object_new_int64(fresh ?
                (int64_t)peers[i].selection_start : 0));
        json_object_object_add(peer, "selectionEnd",
            json_object_new_int64(fresh ?
                (int64_t)peers[i].selection_end : 0));
        json_object_object_add(peer, "typing",
            json_object_new_boolean(fresh && peers[i].typing));
        json_object_array_add(array, peer);
    }
    json_object_object_add(params, "peers", array);
    ipc_notify("collab/peers", params);
}

static void upsert_peer(json_object *obj)
{
    const char *sender, *name, *peer_role;
    size_t i;
    if (!get_string(obj, "senderId", &sender) ||
        !get_string(obj, "displayName", &name) ||
        !get_string(obj, "role", &peer_role))
        return;
    for (i = 0; i < peer_count; i++) {
        if (!strcmp(peers[i].sender_id, sender)) break;
    }
    if (i == peer_count) {
        if (peer_count >= MAX_PEERS) return;
        memset(&peers[i], 0, sizeof peers[i]);
        peer_count++;
    }
    snprintf(peers[i].sender_id, sizeof peers[i].sender_id, "%s", sender);
    snprintf(peers[i].display_name, sizeof peers[i].display_name,
             "%s", name);
    snprintf(peers[i].role, sizeof peers[i].role, "%s", peer_role);
}

static void random_hex(char *out, size_t out_cap, size_t bytes)
{
    unsigned char *buffer = malloc(bytes);
    if (!buffer) { out[0] = 0; return; }
    randombytes_buf(buffer, bytes);
    sodium_bin2hex(out, out_cap, buffer, bytes);
    free(buffer);
}

static int queue_update_batch(HostDoc *doc, const FolioCollabBatch *batch)
{
    size_t offset = 0;
    if (!batch->count) return 0;
    while (offset < batch->count) {
        FolioCollabBatch chunk;
        char *plaintext, *payload, update_id[33];
        json_object *msg;
        size_t i, n = 0, estimated = 0;
        /* Bound chunks by encoded size as well as operation count: a
         * chunk of large insert runs must stay well under the relay's
         * encrypted-payload cap (700,000 bytes) after base64. Estimate
         * each op at its base64 text size plus JSON overhead; always
         * include at least one operation. */
        while (offset + n < batch->count && n < 512) {
            const FolioCollabOp *op = &batch->ops[offset + n];
            size_t op_bytes = 256 + (op->text_len * 4) / 3 + 4;
            if (n && estimated + op_bytes > 256 * 1024) break;
            estimated += op_bytes;
            n++;
        }
        folio_collab_batch_init(&chunk);
        for (i = 0; i < n; i++) {
            if (folio_collab_batch_append(&chunk,
                                          &batch->ops[offset + i])) {
                folio_collab_batch_free(&chunk);
                return -1;
            }
        }
        plaintext = folio_collab_batch_to_json(doc->doc_id, &chunk);
        folio_collab_batch_free(&chunk);
        if (!plaintext) return -1;
        random_hex(update_id, sizeof update_id, 16);
        payload = encrypt_payload(doc->doc_id, update_id, plaintext);
        free(plaintext);
        if (!payload) return -1;
        msg = json_object_new_object();
        json_object_object_add(msg, "type", json_object_new_string("update"));
        json_object_object_add(msg, "roomId",
                               json_object_new_string(room_id));
        json_object_object_add(msg, "docId",
                               json_object_new_string(doc->doc_id));
        json_object_object_add(msg, "epoch",
                               json_object_new_int64(room_epoch));
        json_object_object_add(msg, "senderId",
                               json_object_new_string(sender_id));
        json_object_object_add(msg, "sequence",
            json_object_new_int64((int64_t)++sequence_number));
        json_object_object_add(msg, "updateId",
                               json_object_new_string(update_id));
        json_object_object_add(msg, "payload",
                               json_object_new_string(payload));
        free(payload);
        if (queue_relay_object(msg, true)) return -1;
        offset += n;
    }
    notify_status(joined ? "connected" :
                  manual_disconnect ? "offline" : "reconnecting");
    return 0;
}

static int queue_share(HostDoc *doc)
{
    json_object *msg = json_object_new_object();
    json_object_object_add(msg, "type", json_object_new_string("share"));
    json_object_object_add(msg, "roomId", json_object_new_string(room_id));
    json_object_object_add(msg, "docId",
                           json_object_new_string(doc->doc_id));
    json_object_object_add(msg, "displayPath",
                           json_object_new_string(doc->display_path));
    return queue_relay_object(msg, true);
}

static void queue_sync_requests(void)
{
    size_t i;
    for (i = 0; i < doc_count; i++) {
        FolioCollabVersion *versions = NULL;
        size_t count = 0, j;
        json_object *msg, *array;
        if (folio_collab_doc_versions(docs[i].crdt, &versions, &count))
            continue;
        msg = json_object_new_object();
        array = json_object_new_array();
        json_object_object_add(msg, "type",
                               json_object_new_string("sync-request"));
        json_object_object_add(msg, "roomId",
                               json_object_new_string(room_id));
        json_object_object_add(msg, "docId",
                               json_object_new_string(docs[i].doc_id));
        json_object_object_add(msg, "senderId",
                               json_object_new_string(sender_id));
        for (j = 0; j < count; j++) {
            json_object *item = json_object_new_object();
            json_object_object_add(item, "actor",
                json_object_new_string(versions[j].actor));
            json_object_object_add(item, "counter",
                json_object_new_int64((int64_t)versions[j].counter));
            json_object_array_add(array, item);
        }
        free(versions);
        json_object_object_add(msg, "versions", array);
        queue_relay_object(msg, false);
    }
}


static void notify_key_rotated(void)
{
    json_object *params = json_object_new_object();
    char *encoded = folio_collab_base64_encode(room_key, sizeof room_key);
    json_object_object_add(params, "epoch",
                           json_object_new_int64(room_epoch));
    json_object_object_add(params, "roomKey",
                           json_object_new_string(encoded ? encoded : ""));
    free(encoded);
    ipc_notify("collab/key-rotated", params);
    notify_status(joined ? "connected" : "reconnecting");
}

static int resend_all_docs(void)
{
    size_t i;
    for (i = 0; i < doc_count; i++) {
        FolioCollabBatch batch;
        int rc;
        folio_collab_batch_init(&batch);
        rc = folio_collab_doc_ops_after(docs[i].crdt, NULL, 0, &batch);
        if (!rc && batch.count) rc = queue_update_batch(&docs[i], &batch);
        folio_collab_batch_free(&batch);
        if (rc) return rc;
    }
    return 0;
}

static void close_ws(void)
{
    if (!ws_wsi) return;
    ws_closing = true;
    lws_close_reason(ws_wsi, LWS_CLOSE_STATUS_GOINGAWAY, NULL, 0);
    lws_set_timeout(ws_wsi, PENDING_TIMEOUT_CLOSE_SEND, 1);
    lws_callback_on_writable(ws_wsi);
}

static void handle_relay_message(const char *raw)
{
    json_object *msg = json_tokener_parse(raw);
    const char *type;
    if (!msg || !json_object_is_type(msg, json_type_object) ||
        !get_string(msg, "type", &type)) {
        json_object_put(msg);
        return;
    }
    if (!strcmp(type, "joined")) {
        json_object *array, *epoch_value;
        size_t i, count;
        if (json_object_object_get_ex(msg, "epoch", &epoch_value) &&
            json_object_get_int64(epoch_value) != room_epoch) {
            fatal_error = true;
            notify_error("forbidden",
                "room key was rotated; request a new invite code");
            notify_status("error");
            close_ws();
            json_object_put(msg);
            return;
        }
        joined = true;
        status_error[0] = 0;
        peer_count = 0;
        if (json_object_object_get_ex(msg, "peers", &array) &&
            json_object_is_type(array, json_type_array)) {
            count = json_object_array_length(array);
            for (i = 0; i < count; i++)
                upsert_peer(json_object_array_get_idx(array, i));
        }
        if (json_object_object_get_ex(msg, "documents", &array) &&
            json_object_is_type(array, json_type_array)) {
            count = json_object_array_length(array);
            for (i = 0; i < count; i++) {
                json_object *item = json_object_array_get_idx(array, i);
                const char *doc_id, *path;
                HostDoc *doc;
                if (!get_string(item, "docId", &doc_id) ||
                    !folio_collab_id_valid(doc_id) ||
                    !get_string(item, "displayPath", &path))
                    continue;
                doc = find_doc(doc_id, true);
                if (!doc) continue;
                snprintf(doc->display_path, sizeof doc->display_path,
                         "%s", path);
                doc->known = true;
                notify_document(doc);
            }
        }
        notify_peers();
        notify_status("connected");
        if (ws_wsi) lws_callback_on_writable(ws_wsi);
        queue_sync_requests();
    } else if (!strcmp(type, "peer-joined")) {
        json_object *peer;
        if (json_object_object_get_ex(msg, "peer", &peer))
            upsert_peer(peer);
        notify_peers();
    } else if (!strcmp(type, "peer-left")) {
        const char *sender;
        size_t i;
        if (get_string(msg, "senderId", &sender)) {
            for (i = 0; i < peer_count; i++) {
                if (!strcmp(peers[i].sender_id, sender)) {
                    memmove(&peers[i], &peers[i + 1],
                            (peer_count - i - 1) * sizeof *peers);
                    peer_count--;
                    break;
                }
            }
        }
        notify_peers();
    } else if (!strcmp(type, "document")) {
        const char *doc_id, *path;
        HostDoc *doc;
        if (get_string(msg, "docId", &doc_id) &&
            folio_collab_id_valid(doc_id) &&
            get_string(msg, "displayPath", &path) &&
            (doc = find_doc(doc_id, true))) {
            snprintf(doc->display_path, sizeof doc->display_path,
                     "%s", path);
            doc->known = true;
            notify_document(doc);
            if (doc->mapped) notify_remote_text(doc);
        }
    } else if (!strcmp(type, "update")) {
        const char *doc_id, *sender, *update_id, *payload;
        json_object *epoch_value;
        if (json_object_object_get_ex(msg, "epoch", &epoch_value) &&
            json_object_get_int64(epoch_value) != room_epoch) {
            json_object_put(msg);
            return;
        }
        HostDoc *doc;
        char *plaintext;
        if (get_string(msg, "docId", &doc_id) &&
            folio_collab_id_valid(doc_id) &&
            get_string(msg, "senderId", &sender) &&
            get_string(msg, "updateId", &update_id) &&
            get_string(msg, "payload", &payload) &&
            (doc = find_doc(doc_id, true))) {
            plaintext = decrypt_payload(doc_id, sender, update_id, payload);
            if (plaintext) {
                FolioCollabBatch batch;
                char parsed_doc[FOLIO_COLLAB_ID_CAP];
                bool changed = false;
                folio_collab_batch_init(&batch);
                if (!folio_collab_batch_from_json(
                        plaintext, strlen(plaintext), parsed_doc,
                        sizeof parsed_doc, &batch) &&
                    !strcmp(parsed_doc, doc_id) &&
                    !folio_collab_doc_apply_batch(doc->crdt, &batch,
                                                  &changed)) {
                    doc->known = true;
                    if (doc->mapped && changed) notify_remote_text(doc);
                } else {
                    notify_error("invalid",
                                 "rejected malformed collaboration update");
                }
                folio_collab_batch_free(&batch);
                free(plaintext);
            } else {
                notify_error("invalid",
                             "could not decrypt collaboration update");
            }
        }
    } else if (!strcmp(type, "presence")) {
        const char *doc_id, *sender, *payload;
        char *plaintext;
        if (get_string(msg, "docId", &doc_id) &&
            get_string(msg, "senderId", &sender) &&
            get_string(msg, "payload", &payload) &&
            (plaintext = decrypt_payload(doc_id, sender, "presence",
                                         payload))) {
            FolioCollabPresence presence;
            size_t i;
            if (!folio_collab_presence_from_json(
                    plaintext, strlen(plaintext), &presence) &&
                !strcmp(presence.doc_id, doc_id)) {
                for (i = 0; i < peer_count; i++) {
                    if (!strcmp(peers[i].sender_id, sender)) {
                        strcpy(peers[i].presence_doc, presence.doc_id);
                        peers[i].cursor = presence.cursor;
                        peers[i].selection_start =
                            presence.selection_start;
                        peers[i].selection_end = presence.selection_end;
                        peers[i].typing = presence.typing;
                        peers[i].presence_at_ms = now_ms();
                        break;
                    }
                }
                notify_peers();
            }
            free(plaintext);
        }
    } else if (!strcmp(type, "sync-request")) {
        const char *doc_id;
        json_object *array;
        HostDoc *doc;
        if (get_string(msg, "docId", &doc_id) &&
            (doc = find_doc(doc_id, false)) &&
            json_object_object_get_ex(msg, "versions", &array) &&
            json_object_is_type(array, json_type_array)) {
            FolioCollabVersion versions[64];
            size_t i, count = json_object_array_length(array);
            FolioCollabBatch batch;
            if (count > 64) count = 64;
            memset(versions, 0, sizeof versions);
            for (i = 0; i < count; i++) {
                json_object *item = json_object_array_get_idx(array, i);
                const char *actor;
                json_object *counter;
                if (!get_string(item, "actor", &actor) ||
                    !folio_collab_actor_valid(actor) ||
                    !json_object_object_get_ex(item, "counter", &counter))
                    continue;
                strcpy(versions[i].actor, actor);
                versions[i].counter =
                    (uint64_t)json_object_get_int64(counter);
            }
            folio_collab_batch_init(&batch);
            if (!folio_collab_doc_ops_after(doc->crdt, versions, count,
                                            &batch) &&
                batch.count)
                queue_update_batch(doc, &batch);
            folio_collab_batch_free(&batch);
        }
    } else if (!strcmp(type, "ack")) {
        notify_status("connected");
    } else if (!strcmp(type, "invite-registered")) {
        const char *invite_role;
        json_object *params = json_object_new_object();
        if (!get_string(msg, "role", &invite_role)) invite_role = "";
        json_object_object_add(params, "role",
                               json_object_new_string(invite_role));
        ipc_notify("collab/invite-registered", params);
        notify_status("connected");
    } else if (!strcmp(type, "key-rotation")) {
        const char *sender, *update_id, *payload;
        json_object *epoch_value;
        char *plaintext;
        if (get_string(msg, "senderId", &sender) &&
            get_string(msg, "updateId", &update_id) &&
            get_string(msg, "payload", &payload) &&
            json_object_object_get_ex(msg, "epoch", &epoch_value) &&
            json_object_get_int64(epoch_value) == room_epoch + 1 &&
            (plaintext = decrypt_payload("key-rotation", sender,
                                         update_id, payload))) {
            json_object *rotation = json_tokener_parse(plaintext);
            const char *encoded;
            unsigned char *decoded = NULL;
            size_t decoded_len = 0;
            if (rotation && get_string(rotation, "roomKey", &encoded) &&
                !folio_collab_base64_decode(encoded, &decoded,
                                            &decoded_len) &&
                decoded_len == sizeof room_key) {
                memcpy(room_key, decoded, sizeof room_key);
                room_epoch++;
                notify_key_rotated();
            } else {
                notify_error("invalid", "invalid room key rotation");
            }
            free(decoded);
            json_object_put(rotation);
            free(plaintext);
        } else {
            notify_error("invalid", "could not decrypt room key rotation");
        }
    } else if (!strcmp(type, "epoch-rotated") ||
               !strcmp(type, "peer-revoked") ||
               !strcmp(type, "invite-revoked")) {
        notify_status("connected");
    } else if (!strcmp(type, "room-deleted")) {
        json_object *params = json_object_new_object();
        fatal_error = true;
        joined = false;
        ipc_notify("collab/room-deleted", params);
        notify_error("not_joined", "room was deleted by the owner");
        notify_status("error");
        close_ws();
    } else if (!strcmp(type, "error")) {
        const char *code, *message;
        if (!get_string(msg, "code", &code)) code = "invalid";
        if (!get_string(msg, "message", &message))
            message = "collaboration relay error";
        notify_error(code, message);
        {
            json_object *fatal_value;
            bool fatal = json_object_object_get_ex(msg, "fatal",
                                                   &fatal_value) &&
                         json_object_get_boolean(fatal_value);
            if (fatal) {
                fatal_error = true;
                joined = false;
                notify_status("error");
                close_ws();
                json_object_put(msg);
                return;
            }
        }
        if (!joined && (!strcmp(code, "forbidden") ||
                        !strcmp(code, "not_joined"))) {
            fatal_error = true;
            notify_status("error");
            close_ws();
        }
    }
    json_object_put(msg);
}

static int ws_callback(struct lws *wsi, enum lws_callback_reasons reason,
                       void *user, void *in, size_t len)
{
    (void)user;
    switch (reason) {
    case LWS_CALLBACK_CLIENT_ESTABLISHED: {
        json_object *msg = json_object_new_object();
        const char *json;
        connected = true;
        json_object_object_add(msg, "type", json_object_new_string("join"));
        json_object_object_add(msg, "roomId",
                               json_object_new_string(room_id));
        json_object_object_add(msg, "displayName",
                               json_object_new_string(display_name));
        json_object_object_add(msg, "role", json_object_new_string(role));
        json_object_object_add(msg, "authToken",
                               json_object_new_string(auth_token));
        json_object_object_add(msg, "senderId",
                               json_object_new_string(sender_id));
        json = json_object_to_json_string_ext(msg, JSON_C_TO_STRING_PLAIN);
        if (json) {
            unsigned char *buffer = malloc(LWS_PRE + strlen(json));
            if (buffer) {
                memcpy(buffer + LWS_PRE, json, strlen(json));
                lws_write(wsi, buffer + LWS_PRE, strlen(json),
                          LWS_WRITE_TEXT);
                free(buffer);
            }
        }
        json_object_put(msg);
        notify_status("joining");
        return 0;
    }
    case LWS_CALLBACK_CLIENT_RECEIVE:
        if (lws_frame_is_binary(wsi) ||
            fragment_len + len > MAX_WS_MESSAGE)
            return -1;
        if (fragment_len + len + 1 > fragment_cap) {
            size_t next = fragment_cap ? fragment_cap * 2 : 4096;
            char *tmp;
            while (next < fragment_len + len + 1) next *= 2;
            tmp = realloc(fragment, next);
            if (!tmp) return -1;
            fragment = tmp;
            fragment_cap = next;
        }
        memcpy(fragment + fragment_len, in, len);
        fragment_len += len;
        fragment[fragment_len] = 0;
        if (lws_is_final_fragment(wsi)) {
            handle_relay_message(fragment);
            fragment_len = 0;
            fragment[0] = 0;
        }
        return 0;
    case LWS_CALLBACK_CLIENT_WRITEABLE:
        if (ws_closing) return -1;
        if (!joined) return 0;
        if (out_head < out_count) {
            /* libwebsockets allows one lws_write per writable callback. */
            char *json = out_queue[out_head];
            size_t json_len = strlen(json);
            unsigned char *buffer = malloc(LWS_PRE + json_len);
            int written;
            if (!buffer) return -1;
            memcpy(buffer + LWS_PRE, json, json_len);
            written = lws_write(wsi, buffer + LWS_PRE, json_len,
                                LWS_WRITE_TEXT);
            free(buffer);
            if (written < 0) return -1;
            out_bytes -= json_len;
            free(json);
            out_queue[out_head++] = NULL;
        }
        if (out_head == out_count) {
            out_head = 0;
            out_count = 0;
            out_bytes = 0;
            notify_status("connected");
        } else {
            lws_callback_on_writable(wsi);
        }
        return 0;
    case LWS_CALLBACK_CLIENT_CONNECTION_ERROR:
    case LWS_CALLBACK_CLOSED:
        connected = false;
        joined = false;
        ws_closing = false;
        ws_wsi = NULL;
        fragment_len = 0;
        if (started && !manual_disconnect && !fatal_error &&
            !shutting_down) {
            reconnect_at_ms = now_ms() + 1000;
            notify_status("reconnecting");
        } else if (started) {
            notify_status(manual_disconnect ? "offline" : "error");
        }
        return 0;
    default:
        return 0;
    }
}

static const struct lws_protocols ws_protocols[] = {
    {"folio-collab", ws_callback, 0, MAX_WS_MESSAGE, 0, NULL, 0},
    {NULL, NULL, 0, 0, 0, NULL, 0}
};

static int connect_relay(void)
{
    struct lws_client_connect_info info;
    if (!started || ws_wsi || manual_disconnect || fatal_error) return -1;
    if (!ws_context) {
        struct lws_context_creation_info creation;
        memset(&creation, 0, sizeof creation);
        creation.port = CONTEXT_PORT_NO_LISTEN;
        creation.protocols = ws_protocols;
        creation.gid = -1;
        creation.uid = -1;
        creation.options = LWS_SERVER_OPTION_DO_SSL_GLOBAL_INIT;
        creation.client_ssl_ca_filepath = getenv("FOLIO_COLLAB_CA_FILE");
        lws_set_log_level(LLL_ERR | LLL_WARN, NULL);
        ws_context = lws_create_context(&creation);
        if (!ws_context) return -1;
    }
    memset(&info, 0, sizeof info);
    info.context = ws_context;
    info.address = relay_host;
    info.port = relay_port;
    info.path = relay_path;
    info.host = relay_host;
    info.origin = relay_host;
    if (relay_tls) info.ssl_connection = LCCSCF_USE_SSL;
    info.protocol = "folio-collab";
    info.local_protocol_name = "folio-collab";
    ws_wsi = lws_client_connect_via_info(&info);
    if (!ws_wsi) {
        reconnect_at_ms = now_ms() + 1000;
        notify_status("reconnecting");
        return -1;
    }
    notify_status("connecting");
    return 0;
}

static bool loopback_host(const char *host)
{
    return !strcmp(host, "localhost") || !strcmp(host, "::1") ||
           !strncmp(host, "127.", 4);
}

static bool relay_host_valid(const char *host)
{
    size_t i, len = strlen(host);
    if (!len || len >= 256) return false;
    for (i = 0; i < len; i++) {
        unsigned char c = (unsigned char)host[i];
        if (!(c >= 'a' && c <= 'z') && !(c >= 'A' && c <= 'Z') &&
            !(c >= '0' && c <= '9') && c != '-' && c != '.' && c != ':' &&
            c != '_')
            return false;
    }
    return true;
}

static int parse_relay_url(const char *url)
{
    const char *host_start, *colon, *slash, *host_end;
    size_t host_len, port_len;
    char port_text[16];
    if (!strncmp(url, "wss://", 6)) {
        relay_tls = true;
        host_start = url + 6;
    } else if (!strncmp(url, "ws://", 5)) {
        relay_tls = false;
        host_start = url + 5;
    } else return -1;
    slash = strchr(host_start, '/');
    if (host_start[0] == '[') {
        const char *close = strchr(host_start, ']');
        if (!close || close[1] != ':') return -1;
        host_len = (size_t)(close - host_start - 1);
        colon = close + 1;
        host_end = close;
    } else {
        colon = strchr(host_start, ':');
        if (!colon || (slash && colon > slash)) return -1;
        host_len = (size_t)(colon - host_start);
        host_end = colon;
    }
    (void)host_end;
    if (!host_len || host_len >= sizeof relay_host) return -1;
    memcpy(relay_host, host_start[0] == '[' ? host_start + 1 : host_start,
           host_len);
    relay_host[host_len] = 0;
    if (!relay_host_valid(relay_host)) return -1;
    if (!relay_tls && !loopback_host(relay_host)) return -1;
    port_len = slash ? (size_t)(slash - colon - 1) : strlen(colon + 1);
    if (!port_len || port_len >= sizeof port_text) return -1;
    memcpy(port_text, colon + 1, port_len);
    port_text[port_len] = 0;
    {
        size_t i;
        for (i = 0; i < port_len; i++) {
            if (port_text[i] < '0' || port_text[i] > '9') return -1;
        }
    }
    relay_port = atoi(port_text);
    if (relay_port < 1 || relay_port > 65535) return -1;
    snprintf(relay_path, sizeof relay_path, "%s", slash ? slash : "/");
    if (strchr(relay_path, ' ') || strchr(relay_path, '#')) return -1;
    return 0;
}

static bool boundary(const char *text, size_t len, size_t offset)
{
    return offset == 0 || offset == len ||
           ((unsigned char)text[offset] & 0xc0) != 0x80;
}

static int local_edit(HostDoc *doc, const char *new_text)
{
    char *old_text;
    size_t old_len = 0, new_len = strlen(new_text);
    size_t prefix = 0, suffix = 0;
    FolioCollabBatch batch;
    int rc = 0;
    if (!folio_collab_text_valid(new_text, new_len)) return -1;
    old_text = folio_collab_doc_text(doc->crdt, &old_len);
    if (!old_text) return -1;
    while (prefix < old_len && prefix < new_len &&
           old_text[prefix] == new_text[prefix])
        prefix++;
    while (suffix < old_len - prefix && suffix < new_len - prefix &&
           old_text[old_len - suffix - 1] ==
               new_text[new_len - suffix - 1])
        suffix++;
    while (prefix && (!boundary(old_text, old_len, prefix) ||
                      !boundary(new_text, new_len, prefix)))
        prefix--;
    while (suffix &&
           (!boundary(old_text, old_len, old_len - suffix) ||
            !boundary(new_text, new_len, new_len - suffix)))
        suffix--;
    folio_collab_batch_init(&batch);
    if (old_len - suffix > prefix &&
        folio_collab_doc_local_delete(doc->crdt, prefix,
                                      old_len - suffix, &batch))
        rc = -1;
    if (!rc && new_len - suffix > prefix &&
        folio_collab_doc_local_insert(doc->crdt, prefix,
                                      new_text + prefix,
                                      new_len - suffix - prefix, &batch))
        rc = -1;
    free(old_text);
    if (!rc && batch.count) rc = queue_update_batch(doc, &batch);
    folio_collab_batch_free(&batch);
    return rc;
}

static void handle_ipc(const char *raw)
{
    FolioHelperEnvelope envelope;
    json_object *msg, *params;
    long long id;
    if (folio_helper_validate_envelope(raw, strlen(raw), &envelope)) return;
    msg = json_tokener_parse(raw);
    if (!msg) return;
    id = envelope.id;
    params = NULL;
    json_object_object_get_ex(msg, "params", &params);
    if (!strcmp(envelope.method, "initialize")) {
        json_object *result = json_object_new_object();
        json_object *caps = json_object_new_object();
        json_object_object_add(caps, "collaboration",
                               json_object_new_boolean(1));
        json_object_object_add(caps, "hardenedRelay",
                               json_object_new_boolean(1));
        json_object_object_add(caps, "tlsRelay",
                               json_object_new_boolean(1));
        json_object_object_add(caps, "encryptedPayloads",
                               json_object_new_boolean(1));
        json_object_object_add(result, "protocolVersion",
                               json_object_new_int(1));
        json_object_object_add(result, "capabilities", caps);
        ipc_result(id, result);
    } else if (!strcmp(envelope.method, "collab/start")) {
        const char *url, *room, *name, *requested_role, *token, *key;
        unsigned char *decoded = NULL;
        size_t decoded_len = 0;
        if (started) {
            ipc_error(id, "collaboration already started");
        } else if (!params || !get_string(params, "relayUrl", &url) ||
                   parse_relay_url(url) ||
                   !get_string(params, "roomId", &room) ||
                   !folio_collab_id_valid(room) ||
                   !get_string(params, "displayName", &name) ||
                   !name[0] || strlen(name) > 64 ||
                   !get_string(params, "role", &requested_role) ||
                   (strcmp(requested_role, "owner") &&
                    strcmp(requested_role, "editor") &&
                    strcmp(requested_role, "viewer")) ||
                   !get_string(params, "authToken", &token) ||
                   strlen(token) < 16 || strlen(token) > 128 ||
                   !get_string(params, "roomKey", &key) ||
                   folio_collab_base64_decode(key, &decoded,
                                              &decoded_len) ||
                   decoded_len != sizeof room_key) {
            free(decoded);
            ipc_error(id, "invalid collaboration configuration");
        } else {
            {
                json_object *epoch_value;
                room_epoch = 1;
                if (json_object_object_get_ex(params, "epoch",
                                              &epoch_value))
                    room_epoch = json_object_get_int64(epoch_value);
                if (room_epoch < 1) room_epoch = 1;
            }
            strcpy(room_id, room);
            snprintf(display_name, sizeof display_name, "%s", name);
            strcpy(role, requested_role);
            strcpy(auth_token, token);
            memcpy(room_key, decoded, sizeof room_key);
            free(decoded);
            random_hex(actor_id, sizeof actor_id, 16);
            random_hex(sender_id, sizeof sender_id, 16);
            started = true;
            manual_disconnect = false;
            fatal_error = false;
            status_error[0] = 0;
            ipc_result(id, json_object_new_object());
            connect_relay();
        }
    } else if (!started && strcmp(envelope.method, "shutdown")) {
        ipc_error(id, "collaboration is not started");
    } else if (!strcmp(envelope.method, "collab/share")) {
        const char *doc_id, *path, *text;
        HostDoc *doc;
        if (!strcmp(role, "viewer")) {
            ipc_error(id, "viewers cannot share documents");
        } else if (!params || !get_string(params, "docId", &doc_id) ||
                   !folio_collab_id_valid(doc_id) ||
                   !get_string(params, "displayPath", &path) ||
                   !path[0] || strlen(path) >= 512 ||
                   !get_string(params, "text", &text) ||
                   !folio_collab_text_valid(text, strlen(text)) ||
                   !(doc = find_doc(doc_id, true))) {
            ipc_error(id, "invalid shared document");
        } else {
            FolioCollabBatch batch;
            snprintf(doc->display_path, sizeof doc->display_path,
                     "%s", path);
            doc->mapped = true;
            doc->known = true;
            folio_collab_batch_init(&batch);
            if (text[0] &&
                folio_collab_doc_visible_len(doc->crdt) == 0 &&
                folio_collab_doc_local_insert(doc->crdt, 0, text,
                                              strlen(text), &batch)) {
                folio_collab_batch_free(&batch);
                ipc_error(id, "could not initialize shared document");
            } else if (queue_share(doc) ||
                       (batch.count && queue_update_batch(doc, &batch))) {
                folio_collab_batch_free(&batch);
                ipc_error(id, "collaboration offline queue is full");
            } else {
                folio_collab_batch_free(&batch);
                ipc_result(id, json_object_new_object());
                notify_document(doc);
            }
        }
    } else if (!strcmp(envelope.method, "collab/map")) {
        const char *doc_id;
        HostDoc *doc;
        if (!params || !get_string(params, "docId", &doc_id) ||
            !folio_collab_id_valid(doc_id) ||
            !(doc = find_doc(doc_id, true))) {
            ipc_error(id, "invalid document mapping");
        } else {
            json_object *result = json_object_new_object();
            char *text = folio_collab_doc_text(doc->crdt, NULL);
            doc->mapped = true;
            json_object_object_add(result, "known",
                                   json_object_new_boolean(doc->known));
            json_object_object_add(result, "text",
                                   json_object_new_string(text ? text : ""));
            free(text);
            ipc_result(id, result);
            if (doc->known) notify_remote_text(doc);
        }
    } else if (!strcmp(envelope.method, "collab/local-edit")) {
        const char *doc_id, *text;
        HostDoc *doc;
        if (!strcmp(role, "viewer")) {
            ipc_error(id, "viewers cannot submit updates");
        } else if (!params || !get_string(params, "docId", &doc_id) ||
                   !get_string(params, "text", &text) ||
                   !(doc = find_doc(doc_id, false)) ||
                   local_edit(doc, text)) {
            ipc_error(id, "invalid local collaboration edit");
        } else {
            json_object *result = json_object_new_object();
            json_object_object_add(result, "queued",
                json_object_new_int64((int64_t)queued_count()));
            ipc_result(id, result);
        }
    } else if (!strcmp(envelope.method, "collab/presence")) {
        const char *doc_id;
        FolioCollabPresence presence;
        char *plaintext, *payload;
        json_object *msg_out;
        memset(&presence, 0, sizeof presence);
        if (!params || !get_string(params, "docId", &doc_id) ||
            !folio_collab_id_valid(doc_id) ||
            !get_size(params, "cursor", &presence.cursor) ||
            !get_size(params, "selectionStart",
                      &presence.selection_start) ||
            !get_size(params, "selectionEnd", &presence.selection_end)) {
            ipc_error(id, "invalid presence");
        } else {
            json_object *typing;
            strcpy(presence.doc_id, doc_id);
            if (json_object_object_get_ex(params, "typing", &typing))
                presence.typing = json_object_get_boolean(typing);
            plaintext = folio_collab_presence_to_json(&presence);
            payload = plaintext ? encrypt_payload(doc_id, "presence",
                                                  plaintext) : NULL;
            free(plaintext);
            if (!payload) {
                ipc_error(id, "could not encrypt presence");
            } else {
                msg_out = json_object_new_object();
                json_object_object_add(msg_out, "type",
                                       json_object_new_string("presence"));
                json_object_object_add(msg_out, "roomId",
                                       json_object_new_string(room_id));
                json_object_object_add(msg_out, "docId",
                                       json_object_new_string(doc_id));
                json_object_object_add(msg_out, "epoch",
                    json_object_new_int64(room_epoch));
                json_object_object_add(msg_out, "senderId",
                                       json_object_new_string(sender_id));
                json_object_object_add(msg_out, "payload",
                                       json_object_new_string(payload));
                free(payload);
                queue_relay_object(msg_out, false);
                ipc_result(id, json_object_new_object());
            }
        }
    } else if (!strcmp(envelope.method, "collab/register-invite")) {
        const char *invite_role, *token;
        json_object *msg_out, *value;
        long long expires_in = 0, max_uses = 0;
        if (params && json_object_object_get_ex(params,
                "expiresInSeconds", &value))
            expires_in = json_object_get_int64(value);
        if (params && json_object_object_get_ex(params, "maxUses", &value))
            max_uses = json_object_get_int64(value);
        if (strcmp(role, "owner") || !params ||
            !get_string(params, "role", &invite_role) ||
            (strcmp(invite_role, "editor") &&
             strcmp(invite_role, "viewer")) ||
            !get_string(params, "authToken", &token) ||
            strlen(token) < 16 || strlen(token) > 128 ||
            expires_in < 0 || expires_in > 365LL * 86400 ||
            max_uses < 0 || max_uses > 8) {
            ipc_error(id, "invalid invite registration");
        } else {
            msg_out = json_object_new_object();
            json_object_object_add(msg_out, "type",
                json_object_new_string("register-invite"));
            json_object_object_add(msg_out, "role",
                                   json_object_new_string(invite_role));
            json_object_object_add(msg_out, "authToken",
                                   json_object_new_string(token));
            json_object_object_add(msg_out, "expiresInSeconds",
                                   json_object_new_int64(expires_in));
            json_object_object_add(msg_out, "maxUses",
                                   json_object_new_int64(max_uses));
            if (queue_relay_object(msg_out, true))
                ipc_error(id, "collaboration offline queue is full");
            else
                ipc_result(id, json_object_new_object());
        }
    } else if (!strcmp(envelope.method, "collab/revoke-invite")) {
        const char *token;
        json_object *msg_out;
        if (strcmp(role, "owner") || !params ||
            !get_string(params, "authToken", &token) ||
            strlen(token) < 16 || strlen(token) > 128) {
            ipc_error(id, "invalid invite revocation");
        } else {
            msg_out = json_object_new_object();
            json_object_object_add(msg_out, "type",
                json_object_new_string("revoke-invite"));
            json_object_object_add(msg_out, "authToken",
                                   json_object_new_string(token));
            if (queue_relay_object(msg_out, false))
                ipc_error(id, "revocation requires a connected relay");
            else ipc_result(id, json_object_new_object());
        }
    } else if (!strcmp(envelope.method, "collab/revoke-peer")) {
        const char *sender;
        json_object *msg_out;
        if (strcmp(role, "owner") || !params ||
            !get_string(params, "senderId", &sender) ||
            strlen(sender) != 32 || !folio_collab_actor_valid(sender)) {
            ipc_error(id, "invalid peer revocation");
        } else {
            msg_out = json_object_new_object();
            json_object_object_add(msg_out, "type",
                json_object_new_string("revoke-peer"));
            json_object_object_add(msg_out, "senderId",
                                   json_object_new_string(sender));
            if (queue_relay_object(msg_out, false))
                ipc_error(id, "revocation requires a connected relay");
            else ipc_result(id, json_object_new_object());
        }
    } else if (!strcmp(envelope.method, "collab/rotate-key")) {
        unsigned char new_key[sizeof room_key];
        char *encoded, *plaintext, *payload, update_id[33];
        json_object *rotation, *msg_out;
        if (strcmp(role, "owner") || !joined) {
            ipc_error(id, "key rotation requires the connected owner");
        } else {
            randombytes_buf(new_key, sizeof new_key);
            encoded = folio_collab_base64_encode(new_key, sizeof new_key);
            rotation = json_object_new_object();
            json_object_object_add(rotation, "roomKey",
                json_object_new_string(encoded ? encoded : ""));
            plaintext = strdup(json_object_to_json_string_ext(
                rotation, JSON_C_TO_STRING_PLAIN));
            json_object_put(rotation);
            free(encoded);
            random_hex(update_id, sizeof update_id, 16);
            payload = plaintext ? encrypt_payload("key-rotation", update_id,
                                                  plaintext) : NULL;
            free(plaintext);
            if (!payload) {
                sodium_memzero(new_key, sizeof new_key);
                ipc_error(id, "could not encrypt room key rotation");
            } else {
                msg_out = json_object_new_object();
                json_object_object_add(msg_out, "type",
                    json_object_new_string("rotate-epoch"));
                json_object_object_add(msg_out, "epoch",
                    json_object_new_int64(room_epoch + 1));
                json_object_object_add(msg_out, "updateId",
                    json_object_new_string(update_id));
                json_object_object_add(msg_out, "payload",
                    json_object_new_string(payload));
                free(payload);
                if (queue_relay_object(msg_out, false)) {
                    sodium_memzero(new_key, sizeof new_key);
                    ipc_error(id, "collaboration offline queue is full");
                } else {
                    memcpy(room_key, new_key, sizeof room_key);
                    sodium_memzero(new_key, sizeof new_key);
                    room_epoch++;
                    if (resend_all_docs())
                        notify_error("rate_limited",
                            "key rotated but document resend queue is full");
                    ipc_result(id, json_object_new_object());
                    notify_key_rotated();
                }
            }
        }
    } else if (!strcmp(envelope.method, "collab/delete-room")) {
        json_object *msg_out;
        if (strcmp(role, "owner") || !joined) {
            ipc_error(id, "room deletion requires the connected owner");
        } else {
            msg_out = json_object_new_object();
            json_object_object_add(msg_out, "type",
                json_object_new_string("delete-room"));
            if (queue_relay_object(msg_out, false))
                ipc_error(id, "room deletion requires a connected relay");
            else ipc_result(id, json_object_new_object());
        }
    } else if (!strcmp(envelope.method, "collab/disconnect")) {
        manual_disconnect = true;
        joined = false;
        connected = false;
        if (ws_context) {
            struct lws_context *context = ws_context;
            ws_context = NULL;
            ws_wsi = NULL;
            ws_closing = false;
            lws_context_destroy(context);
        }
        ipc_result(id, json_object_new_object());
        notify_status("offline");
    } else if (!strcmp(envelope.method, "collab/reconnect")) {
        manual_disconnect = false;
        fatal_error = false;
        ipc_result(id, json_object_new_object());
        if (!ws_wsi) connect_relay();
        else reconnect_at_ms = now_ms() + 100;
    } else if (!strcmp(envelope.method, "collab/stop") ||
               !strcmp(envelope.method, "shutdown")) {
        ipc_result(id, json_object_new_object());
        shutting_down = true;
    } else {
        ipc_error(id, "unknown collaboration method");
    }
    json_object_put(msg);
}

int main(void)
{
    FolioHelperParser parser;
    struct rlimit limit;
    int flags;
    signal(SIGPIPE, SIG_IGN);
    umask(0077);
    limit.rlim_cur = 0;
    limit.rlim_max = 0;
    setrlimit(RLIMIT_CORE, &limit);
    limit.rlim_cur = 256;
    limit.rlim_max = 256;
    setrlimit(RLIMIT_NOFILE, &limit);
    /* Phase 5.3 is loopback-only; never route it through a proxy. */
    unsetenv("http_proxy"); unsetenv("https_proxy");
    unsetenv("HTTP_PROXY"); unsetenv("HTTPS_PROXY");
    unsetenv("all_proxy"); unsetenv("ALL_PROXY");
    if (sodium_init() < 0) return 1;
    flags = fcntl(STDIN_FILENO, F_GETFL, 0);
    if (flags >= 0) fcntl(STDIN_FILENO, F_SETFL, flags | O_NONBLOCK);
    folio_helper_parser_init(&parser);
    while (!shutting_down) {
        struct pollfd pfd;
        char buffer[16384];
        ssize_t n;
        pfd.fd = STDIN_FILENO;
        pfd.events = POLLIN;
        pfd.revents = 0;
        poll(&pfd, 1, 10);
        if (pfd.revents & (POLLIN | POLLHUP)) {
            n = read(STDIN_FILENO, buffer, sizeof buffer);
            if (n == 0) break;
            if (n > 0) {
                char *frame;
                size_t frame_len;
                int rc;
                if (folio_helper_parser_feed(&parser, buffer, (size_t)n))
                    break;
                while ((rc = folio_helper_parser_next(
                            &parser, &frame, &frame_len)) == 1) {
                    handle_ipc(frame);
                    free(frame);
                    if (shutting_down) break;
                }
                if (rc < 0) break;
            }
        }
        /* -1 services pending events without blocking in poll(); a
         * nonnegative timeout is ignored by libwebsockets and would
         * starve stdin IPC while the relay connection is idle. */
        if (ws_context) lws_service_tsi(ws_context, -1, 0);
        if (started && !ws_wsi && !manual_disconnect && !fatal_error &&
            reconnect_at_ms && now_ms() >= reconnect_at_ms) {
            reconnect_at_ms = 0;
            connect_relay();
        }
    }
    if (ws_context) lws_context_destroy(ws_context);
    folio_helper_parser_free(&parser);
    sodium_memzero(room_key, sizeof room_key);
    sodium_memzero(auth_token, sizeof auth_token);
    return 0;
}

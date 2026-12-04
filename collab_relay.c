#define _POSIX_C_SOURCE 200809L
#include "collab_wire.h"

#include <json-c/json.h>
#include <libwebsockets.h>
#include <sodium.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* Phase 5.3 local collaboration relay.
 *
 * Loopback-only, in-memory, and deliberately not the hardened self-hostable
 * relay from Phase 5.4. Document and presence payloads are opaque encrypted
 * strings produced by folio-collab-host; the relay enforces room membership
 * and viewer write rejection, deduplicates updates, and replays its bounded
 * in-memory update log to reconnecting clients.
 */
#define MAX_ROOMS 32
#define MAX_PEERS_PER_ROOM 8
#define MAX_DOCS_PER_ROOM 10
#define MAX_INVITES_PER_ROOM 32
#define MAX_UPDATES_PER_DOC 10000
#define MAX_UPDATE_LOG_BYTES (4 * 1024 * 1024)
#define MAX_MESSAGE (1024 * 1024)
#define MAX_PAYLOAD 700000

typedef struct Peer Peer;
typedef struct Room Room;

typedef struct {
    char *json;
    char update_id[FOLIO_COLLAB_ID_CAP];
    size_t bytes;
} StoredUpdate;

typedef struct {
    char doc_id[FOLIO_COLLAB_ID_CAP];
    char display_path[512];
    StoredUpdate *updates;
    size_t update_count;
    size_t update_cap;
    size_t update_bytes;
} RelayDoc;

typedef struct {
    char role[16];
    unsigned char hash[crypto_generichash_BYTES];
} Invite;

struct Room {
    char room_id[FOLIO_COLLAB_ID_CAP];
    unsigned char owner_hash[crypto_generichash_BYTES];
    Invite invites[MAX_INVITES_PER_ROOM];
    size_t invite_count;
    RelayDoc docs[MAX_DOCS_PER_ROOM];
    size_t doc_count;
    Peer *peers[MAX_PEERS_PER_ROOM];
    size_t peer_count;
};

struct Peer {
    struct lws *wsi;
    Room *room;
    char sender_id[33];
    char display_name[65];
    char role[16];
    char **queue;
    size_t queue_count;
    size_t queue_cap;
    size_t queue_head;
    long long window_start_ms;
    int window_messages;
    long long last_presence_ms;
    char *fragment;
    size_t fragment_len;
    size_t fragment_cap;
};

typedef struct {
    Peer *peer;
} Session;

static Room rooms[MAX_ROOMS];
static size_t room_count;
static volatile sig_atomic_t stop_requested;

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void hash_token(const char *token,
                       unsigned char hash[crypto_generichash_BYTES])
{
    crypto_generichash(hash, crypto_generichash_BYTES,
                       (const unsigned char *)token, strlen(token),
                       NULL, 0);
}

static bool token_matches(const char *token,
                          const unsigned char hash[crypto_generichash_BYTES])
{
    unsigned char actual[crypto_generichash_BYTES];
    hash_token(token, actual);
    return sodium_memcmp(actual, hash, sizeof actual) == 0;
}

static bool role_valid(const char *role)
{
    return role && (!strcmp(role, "owner") || !strcmp(role, "editor") ||
                    !strcmp(role, "viewer"));
}

static bool display_name_valid(const char *name)
{
    size_t i, len;
    if (!name) return false;
    len = strlen(name);
    if (!len || len > 64) return false;
    for (i = 0; i < len; i++) {
        unsigned char c = (unsigned char)name[i];
        if (c < 0x20 || c == 0x7f) return false;
    }
    return true;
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

static int peer_send(Peer *peer, const char *json)
{
    char *copy;
    if (!peer || !json || peer->queue_count - peer->queue_head > 4096)
        return -1;
    if (peer->queue_count == peer->queue_cap) {
        size_t next = peer->queue_cap ? peer->queue_cap * 2 : 16;
        char **tmp = realloc(peer->queue, next * sizeof *tmp);
        if (!tmp) return -1;
        peer->queue = tmp;
        peer->queue_cap = next;
    }
    copy = strdup(json);
    if (!copy) return -1;
    peer->queue[peer->queue_count++] = copy;
    if (peer->wsi) lws_callback_on_writable(peer->wsi);
    return 0;
}

static int peer_send_object(Peer *peer, json_object *obj)
{
    const char *json = json_object_to_json_string_ext(
        obj, JSON_C_TO_STRING_PLAIN);
    int rc = json ? peer_send(peer, json) : -1;
    json_object_put(obj);
    return rc;
}

static void peer_error(Peer *peer, const char *code, const char *message)
{
    json_object *obj = json_object_new_object();
    if (!obj) return;
    json_object_object_add(obj, "type", json_object_new_string("error"));
    json_object_object_add(obj, "code", json_object_new_string(code));
    json_object_object_add(obj, "message", json_object_new_string(message));
    peer_send_object(peer, obj);
}

static void broadcast(Room *room, Peer *except, const char *json)
{
    size_t i;
    for (i = 0; i < room->peer_count; i++) {
        if (room->peers[i] != except) peer_send(room->peers[i], json);
    }
}

static Room *find_room(const char *room_id)
{
    size_t i;
    for (i = 0; i < room_count; i++) {
        if (!strcmp(rooms[i].room_id, room_id)) return &rooms[i];
    }
    return NULL;
}

static RelayDoc *find_doc(Room *room, const char *doc_id)
{
    size_t i;
    for (i = 0; i < room->doc_count; i++) {
        if (!strcmp(room->docs[i].doc_id, doc_id)) return &room->docs[i];
    }
    return NULL;
}

static json_object *peer_json(Peer *peer)
{
    json_object *obj = json_object_new_object();
    json_object_object_add(obj, "senderId",
                           json_object_new_string(peer->sender_id));
    json_object_object_add(obj, "displayName",
                           json_object_new_string(peer->display_name));
    json_object_object_add(obj, "role", json_object_new_string(peer->role));
    return obj;
}

static void send_joined(Peer *peer)
{
    Room *room = peer->room;
    json_object *obj = json_object_new_object();
    json_object *peers = json_object_new_array();
    json_object *docs = json_object_new_array();
    size_t i;
    json_object_object_add(obj, "type", json_object_new_string("joined"));
    json_object_object_add(obj, "roomId",
                           json_object_new_string(room->room_id));
    json_object_object_add(obj, "senderId",
                           json_object_new_string(peer->sender_id));
    json_object_object_add(obj, "role", json_object_new_string(peer->role));
    for (i = 0; i < room->peer_count; i++)
        json_object_array_add(peers, peer_json(room->peers[i]));
    for (i = 0; i < room->doc_count; i++) {
        json_object *doc = json_object_new_object();
        json_object_object_add(doc, "docId",
            json_object_new_string(room->docs[i].doc_id));
        json_object_object_add(doc, "displayPath",
            json_object_new_string(room->docs[i].display_path));
        json_object_array_add(docs, doc);
    }
    json_object_object_add(obj, "peers", peers);
    json_object_object_add(obj, "documents", docs);
    peer_send_object(peer, obj);
    for (i = 0; i < room->doc_count; i++) {
        size_t j;
        for (j = 0; j < room->docs[i].update_count; j++)
            peer_send(peer, room->docs[i].updates[j].json);
    }
}

static void handle_join(Peer *peer, json_object *msg)
{
    const char *room_id, *name, *role, *token, *requested_sender;
    Room *room;
    unsigned char random[16];
    json_object *event;
    const char *event_json;
    if (peer->room) {
        peer_error(peer, "invalid", "already joined");
        return;
    }
    if (!get_string(msg, "roomId", &room_id) ||
        !folio_collab_id_valid(room_id) ||
        !get_string(msg, "displayName", &name) ||
        !display_name_valid(name) ||
        !get_string(msg, "role", &role) || !role_valid(role) ||
        !get_string(msg, "authToken", &token) ||
        strlen(token) < 16 || strlen(token) > 128 ||
        !get_string(msg, "senderId", &requested_sender) ||
        strlen(requested_sender) != 32 ||
        !folio_collab_actor_valid(requested_sender)) {
        peer_error(peer, "invalid", "invalid join");
        return;
    }
    room = find_room(room_id);
    if (!room) {
        if (strcmp(role, "owner")) {
            peer_error(peer, "not_joined", "room does not exist");
            return;
        }
        if (room_count >= MAX_ROOMS) {
            peer_error(peer, "rate_limited", "room limit reached");
            return;
        }
        room = &rooms[room_count++];
        memset(room, 0, sizeof *room);
        strcpy(room->room_id, room_id);
        hash_token(token, room->owner_hash);
    } else if (!strcmp(role, "owner")) {
        if (!token_matches(token, room->owner_hash)) {
            peer_error(peer, "forbidden", "owner token rejected");
            return;
        }
    } else {
        size_t i;
        bool allowed = false;
        for (i = 0; i < room->invite_count; i++) {
            if (!strcmp(room->invites[i].role, role) &&
                token_matches(token, room->invites[i].hash))
                allowed = true;
        }
        if (!allowed) {
            peer_error(peer, "forbidden", "invite token rejected");
            return;
        }
    }
    if (room->peer_count >= MAX_PEERS_PER_ROOM) {
        peer_error(peer, "rate_limited", "room participant limit reached");
        return;
    }
    {
        size_t i;
        for (i = 0; i < room->peer_count; i++) {
            if (!strcmp(room->peers[i]->sender_id, requested_sender)) {
                peer_error(peer, "invalid", "sender ID already in room");
                return;
            }
        }
    }
    (void)random;
    snprintf(peer->sender_id, sizeof peer->sender_id, "%s",
             requested_sender);
    snprintf(peer->display_name, sizeof peer->display_name, "%s", name);
    snprintf(peer->role, sizeof peer->role, "%s", role);
    peer->room = room;
    room->peers[room->peer_count++] = peer;
    send_joined(peer);
    event = json_object_new_object();
    json_object_object_add(event, "type",
                           json_object_new_string("peer-joined"));
    json_object_object_add(event, "peer", peer_json(peer));
    event_json = json_object_to_json_string_ext(event,
                                                JSON_C_TO_STRING_PLAIN);
    if (event_json) broadcast(room, peer, event_json);
    json_object_put(event);
}

static void handle_register_invite(Peer *peer, json_object *msg)
{
    const char *role, *token;
    Room *room = peer->room;
    size_t i;
    json_object *ack;
    if (strcmp(peer->role, "owner")) {
        peer_error(peer, "forbidden", "only the owner can invite");
        return;
    }
    if (!get_string(msg, "role", &role) ||
        (strcmp(role, "editor") && strcmp(role, "viewer")) ||
        !get_string(msg, "authToken", &token) ||
        strlen(token) < 16 || strlen(token) > 128) {
        peer_error(peer, "invalid", "invalid invite");
        return;
    }
    for (i = 0; i < room->invite_count; i++) {
        if (!strcmp(room->invites[i].role, role) &&
            token_matches(token, room->invites[i].hash))
            break;
    }
    if (i == room->invite_count) {
        if (room->invite_count >= MAX_INVITES_PER_ROOM) {
            peer_error(peer, "rate_limited", "invite limit reached");
            return;
        }
        i = room->invite_count++;
        strcpy(room->invites[i].role, role);
        hash_token(token, room->invites[i].hash);
    }
    ack = json_object_new_object();
    json_object_object_add(ack, "type",
                           json_object_new_string("invite-registered"));
    json_object_object_add(ack, "role", json_object_new_string(role));
    peer_send_object(peer, ack);
}

static void handle_share(Peer *peer, json_object *msg)
{
    const char *doc_id, *path;
    Room *room = peer->room;
    RelayDoc *doc;
    json_object *event;
    const char *event_json;
    if (!strcmp(peer->role, "viewer")) {
        peer_error(peer, "forbidden", "viewers cannot share documents");
        return;
    }
    if (!get_string(msg, "docId", &doc_id) ||
        !folio_collab_id_valid(doc_id) ||
        !get_string(msg, "displayPath", &path) ||
        !path[0] || strlen(path) >= 512) {
        peer_error(peer, "invalid", "invalid document");
        return;
    }
    doc = find_doc(room, doc_id);
    if (!doc) {
        if (room->doc_count >= MAX_DOCS_PER_ROOM) {
            peer_error(peer, "rate_limited", "document limit reached");
            return;
        }
        doc = &room->docs[room->doc_count++];
        memset(doc, 0, sizeof *doc);
        strcpy(doc->doc_id, doc_id);
        snprintf(doc->display_path, sizeof doc->display_path, "%s", path);
    }
    event = json_object_new_object();
    json_object_object_add(event, "type",
                           json_object_new_string("document"));
    json_object_object_add(event, "docId",
                           json_object_new_string(doc->doc_id));
    json_object_object_add(event, "displayPath",
                           json_object_new_string(doc->display_path));
    event_json = json_object_to_json_string_ext(event,
                                                JSON_C_TO_STRING_PLAIN);
    if (event_json) broadcast(room, NULL, event_json);
    json_object_put(event);
}

static void handle_update(Peer *peer, json_object *msg, const char *raw)
{
    const char *doc_id, *update_id, *payload, *sender_id;
    Room *room = peer->room;
    RelayDoc *doc;
    size_t i;
    bool duplicate = false;
    json_object *ack;
    if (!strcmp(peer->role, "viewer")) {
        peer_error(peer, "forbidden", "viewers cannot submit updates");
        return;
    }
    if (!get_string(msg, "docId", &doc_id) ||
        !get_string(msg, "updateId", &update_id) ||
        !folio_collab_id_valid(update_id) ||
        !get_string(msg, "senderId", &sender_id) ||
        strcmp(sender_id, peer->sender_id) ||
        !get_string(msg, "payload", &payload) ||
        !payload[0] || strlen(payload) > MAX_PAYLOAD) {
        peer_error(peer, "invalid", "invalid update");
        return;
    }
    doc = find_doc(room, doc_id);
    if (!doc) {
        peer_error(peer, "invalid", "document is not shared");
        return;
    }
    for (i = 0; i < doc->update_count; i++) {
        if (!strcmp(doc->updates[i].update_id, update_id))
            duplicate = true;
    }
    if (!duplicate) {
        StoredUpdate *stored;
        if (doc->update_count >= MAX_UPDATES_PER_DOC ||
            doc->update_bytes + strlen(raw) > MAX_UPDATE_LOG_BYTES) {
            peer_error(peer, "rate_limited", "update log limit reached");
            return;
        }
        if (doc->update_count == doc->update_cap) {
            size_t next = doc->update_cap ? doc->update_cap * 2 : 16;
            StoredUpdate *tmp = realloc(doc->updates,
                                        next * sizeof *tmp);
            if (!tmp) {
                peer_error(peer, "rate_limited", "relay out of memory");
                return;
            }
            doc->updates = tmp;
            doc->update_cap = next;
        }
        stored = &doc->updates[doc->update_count];
        stored->json = strdup(raw);
        if (!stored->json) {
            peer_error(peer, "rate_limited", "relay out of memory");
            return;
        }
        strcpy(stored->update_id, update_id);
        stored->bytes = strlen(raw);
        doc->update_count++;
        doc->update_bytes += stored->bytes;
        broadcast(room, peer, raw);
    }
    ack = json_object_new_object();
    json_object_object_add(ack, "type", json_object_new_string("ack"));
    json_object_object_add(ack, "updateId",
                           json_object_new_string(update_id));
    json_object_object_add(ack, "duplicate",
                           json_object_new_boolean(duplicate));
    peer_send_object(peer, ack);
}

static void handle_presence(Peer *peer, json_object *msg, const char *raw)
{
    const char *doc_id, *payload, *sender_id;
    long long now = now_ms();
    if (now - peer->last_presence_ms < 250) return;
    if (!get_string(msg, "docId", &doc_id) ||
        !find_doc(peer->room, doc_id) ||
        !get_string(msg, "senderId", &sender_id) ||
        strcmp(sender_id, peer->sender_id) ||
        !get_string(msg, "payload", &payload) ||
        !payload[0] || strlen(payload) > 65536) {
        peer_error(peer, "invalid", "invalid presence");
        return;
    }
    peer->last_presence_ms = now;
    broadcast(peer->room, peer, raw);
}

static void handle_message(Peer *peer, const char *raw, size_t len)
{
    json_object *msg;
    const char *type;
    long long now = now_ms();
    if (now - peer->window_start_ms >= 1000) {
        peer->window_start_ms = now;
        peer->window_messages = 0;
    }
    if (++peer->window_messages > 300) {
        peer_error(peer, "rate_limited", "message rate limit reached");
        return;
    }
    msg = json_tokener_parse(raw);
    (void)len;
    if (!msg || !json_object_is_type(msg, json_type_object) ||
        !get_string(msg, "type", &type)) {
        peer_error(peer, "invalid", "invalid message");
        json_object_put(msg);
        return;
    }
    if (!strcmp(type, "join")) {
        handle_join(peer, msg);
    } else if (!peer->room) {
        peer_error(peer, "not_joined", "join a room first");
    } else if (!strcmp(type, "register-invite")) {
        handle_register_invite(peer, msg);
    } else if (!strcmp(type, "share")) {
        handle_share(peer, msg);
    } else if (!strcmp(type, "update")) {
        handle_update(peer, msg, raw);
    } else if (!strcmp(type, "presence")) {
        handle_presence(peer, msg, raw);
    } else if (!strcmp(type, "sync-request")) {
        const char *doc_id;
        if (get_string(msg, "docId", &doc_id) &&
            find_doc(peer->room, doc_id))
            broadcast(peer->room, peer, raw);
        else
            peer_error(peer, "invalid", "invalid sync request");
    } else {
        peer_error(peer, "invalid", "unknown message");
    }
    json_object_put(msg);
}

static void peer_remove(Peer *peer)
{
    Room *room = peer->room;
    size_t i;
    if (room) {
        json_object *event = json_object_new_object();
        const char *event_json;
        json_object_object_add(event, "type",
                               json_object_new_string("peer-left"));
        json_object_object_add(event, "senderId",
                               json_object_new_string(peer->sender_id));
        event_json = json_object_to_json_string_ext(
            event, JSON_C_TO_STRING_PLAIN);
        for (i = 0; i < room->peer_count; i++) {
            if (room->peers[i] == peer) {
                memmove(&room->peers[i], &room->peers[i + 1],
                        (room->peer_count - i - 1) *
                            sizeof *room->peers);
                room->peer_count--;
                break;
            }
        }
        if (event_json) broadcast(room, NULL, event_json);
        json_object_put(event);
    }
    for (i = peer->queue_head; i < peer->queue_count; i++)
        free(peer->queue[i]);
    free(peer->queue);
    free(peer->fragment);
    free(peer);
}

static int relay_callback(struct lws *wsi, enum lws_callback_reasons reason,
                          void *user, void *in, size_t len)
{
    Session *session = user;
    switch (reason) {
    case LWS_CALLBACK_ESTABLISHED:
        session->peer = calloc(1, sizeof *session->peer);
        if (!session->peer) return -1;
        session->peer->wsi = wsi;
        return 0;
    case LWS_CALLBACK_RECEIVE: {
        Peer *peer = session->peer;
        if (!peer || lws_frame_is_binary(wsi) ||
            peer->fragment_len + len > MAX_MESSAGE)
            return -1;
        if (peer->fragment_len + len + 1 > peer->fragment_cap) {
            size_t next = peer->fragment_cap ? peer->fragment_cap * 2 : 4096;
            char *tmp;
            while (next < peer->fragment_len + len + 1) next *= 2;
            tmp = realloc(peer->fragment, next);
            if (!tmp) return -1;
            peer->fragment = tmp;
            peer->fragment_cap = next;
        }
        memcpy(peer->fragment + peer->fragment_len, in, len);
        peer->fragment_len += len;
        peer->fragment[peer->fragment_len] = 0;
        if (lws_is_final_fragment(wsi)) {
            handle_message(peer, peer->fragment, peer->fragment_len);
            peer->fragment_len = 0;
            if (peer->fragment) peer->fragment[0] = 0;
        }
        return 0;
    }
    case LWS_CALLBACK_SERVER_WRITEABLE: {
        Peer *peer = session->peer;
        if (!peer) return 0;
        while (peer->queue_head < peer->queue_count) {
            char *json = peer->queue[peer->queue_head];
            size_t json_len = strlen(json);
            unsigned char *buffer = malloc(LWS_PRE + json_len);
            int written;
            if (!buffer) return -1;
            memcpy(buffer + LWS_PRE, json, json_len);
            written = lws_write(wsi, buffer + LWS_PRE, json_len,
                                LWS_WRITE_TEXT);
            free(buffer);
            if (written < 0) return -1;
            free(json);
            peer->queue[peer->queue_head++] = NULL;
            if ((size_t)written < json_len) break;
        }
        if (peer->queue_head == peer->queue_count) {
            peer->queue_head = 0;
            peer->queue_count = 0;
        } else {
            lws_callback_on_writable(wsi);
        }
        return 0;
    }
    case LWS_CALLBACK_CLOSED:
        if (session->peer) {
            session->peer->wsi = NULL;
            peer_remove(session->peer);
            session->peer = NULL;
        }
        return 0;
    default:
        return 0;
    }
}

static const struct lws_protocols protocols[] = {
    {"folio-collab", relay_callback, sizeof(Session), MAX_MESSAGE, 0,
     NULL, 0},
    {NULL, NULL, 0, 0, 0, NULL, 0}
};

static void on_signal(int signal_number)
{
    (void)signal_number;
    stop_requested = 1;
}

int main(int argc, char **argv)
{
    const char *bind_address = "127.0.0.1";
    int port = 8765;
    int i;
    struct lws_context_creation_info info;
    struct lws_context *context;
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--bind") && i + 1 < argc) {
            bind_address = argv[++i];
        } else if (!strcmp(argv[i], "--port") && i + 1 < argc) {
            port = atoi(argv[++i]);
        } else {
            fprintf(stderr,
                    "usage: %s [--bind 127.0.0.1] [--port 8765]\n",
                    argv[0]);
            return 2;
        }
    }
    if (strcmp(bind_address, "127.0.0.1") &&
        strcmp(bind_address, "::1") &&
        strcmp(bind_address, "localhost")) {
        fprintf(stderr,
                "Phase 5.3 relay is loopback-only; refusing %s\n",
                bind_address);
        return 2;
    }
    /* Phase 5.3 is loopback-only; never route it through a proxy. */
    unsetenv("http_proxy"); unsetenv("https_proxy");
    unsetenv("HTTP_PROXY"); unsetenv("HTTPS_PROXY");
    unsetenv("all_proxy"); unsetenv("ALL_PROXY");
    if (port < 0 || port > 65535 || sodium_init() < 0) return 2;
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGPIPE, SIG_IGN);
    memset(&info, 0, sizeof info);
    info.port = port;
    info.iface = bind_address;
    info.protocols = protocols;
    info.gid = -1;
    info.uid = -1;
    info.options = LWS_SERVER_OPTION_DO_SSL_GLOBAL_INIT;
    lws_set_log_level(LLL_ERR | LLL_WARN, NULL);
    context = lws_create_context(&info);
    if (!context) {
        fprintf(stderr, "could not start collaboration relay\n");
        return 1;
    }
    printf("folio-collab-relay listening on ws://%s:%d\n",
           bind_address, lws_get_vhost_port(lws_get_vhost_by_name(
               context, "default")));
    fflush(stdout);
    while (!stop_requested && lws_service(context, 100) >= 0) {
    }
    lws_context_destroy(context);
    return 0;
}

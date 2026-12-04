#define _POSIX_C_SOURCE 200809L
#include "collab_wire.h"

#include <json-c/json.h>
#include <libwebsockets.h>
#include <sodium.h>
#include <sqlite3.h>
#include <sys/stat.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* Phase 5.4 self-hostable collaboration relay.
 *
 * Document and presence payloads are opaque encrypted strings produced by
 * folio-collab-host. The relay enforces room membership, invite lifecycle,
 * epoch, and viewer write rejection; deduplicates updates; and replays its
 * bounded update log to reconnecting clients. Plain ws:// is loopback-only
 * unless the operator explicitly overrides it; non-loopback service should
 * use wss:// with --tls-cert/--tls-key. With --data-dir, rooms, invite
 * hashes, documents, encrypted updates, and audit metadata persist in
 * SQLite. Tokens and payload plaintext are never stored or audited.
 */
#define MAX_ROOMS 32
#define MAX_PEERS_PER_ROOM 8
#define MAX_DOCS_PER_ROOM 10
#define MAX_INVITES_PER_ROOM 32
#define MAX_UPDATES_PER_DOC 10000
#define MAX_UPDATE_LOG_BYTES (4 * 1024 * 1024)
#define MAX_MESSAGE (1024 * 1024)
#define MAX_PAYLOAD 700000
#define MAX_QUEUE_BYTES (8 * 1024 * 1024)
#define MAX_WINDOW_BYTES (4 * 1024 * 1024)
#define MAX_AUTH_BUCKETS 128

typedef struct Peer Peer;
typedef struct Room Room;

typedef struct {
    char *json;
    char update_id[FOLIO_COLLAB_ID_CAP];
    size_t bytes;
    long long epoch;
    long long created_at;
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
    long long created_at;
    long long expires_at;
    int max_uses;
    bool revoked;
    char used_senders[8][33];
    size_t used_count;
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
    long long epoch;
    long long created_at;
    long long last_activity_at;
    bool deleted;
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
    size_t window_bytes;
    size_t queue_bytes;
    int invite_index;
    int failed_joins;
    bool close_after_flush;
    char peer_address[128];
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
static sqlite3 *relay_db;
static char data_dir[512];
static char audit_log_path[512];
static long long retention_days = 90;
static long long update_retention_days;
static int max_connections = 128;
static int connection_count;
static long long last_prune_at;
typedef struct {
    char address[128];
    long long window_start;
    int failures;
} AuthBucket;
static AuthBucket auth_buckets[MAX_AUTH_BUCKETS];

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static long long now_seconds(void)
{
    return (long long)time(NULL);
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


static int db_prepare(const char *sql, sqlite3_stmt **stmt)
{
    if (!relay_db) return 0;
    return sqlite3_prepare_v2(relay_db, sql, -1, stmt, NULL) == SQLITE_OK
               ? 0 : -1;
}

static void db_done(sqlite3_stmt *stmt)
{
    if (!stmt) return;
    sqlite3_step(stmt);
    sqlite3_finalize(stmt);
}

static void audit_event(const char *event, Room *room, Peer *peer,
                        const char *detail)
{
    long long ts = now_seconds();
    if (relay_db) {
        sqlite3_stmt *stmt = NULL;
        if (!db_prepare("INSERT INTO audit(ts,event,room_id,role,sender_id,"
                        "peer_address,detail) VALUES(?,?,?,?,?,?,?)",
                        &stmt)) {
            sqlite3_bind_int64(stmt, 1, ts);
            sqlite3_bind_text(stmt, 2, event, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt, 3, room ? room->room_id : "", -1,
                              SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt, 4, peer ? peer->role : "", -1,
                              SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt, 5, peer ? peer->sender_id : "", -1,
                              SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt, 6, peer ? peer->peer_address : "", -1,
                              SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt, 7, detail ? detail : "", -1,
                              SQLITE_TRANSIENT);
            db_done(stmt);
        }
    }
    if (audit_log_path[0]) {
        json_object *obj = json_object_new_object();
        const char *json;
        int fd;
        json_object_object_add(obj, "ts", json_object_new_int64(ts));
        json_object_object_add(obj, "event", json_object_new_string(event));
        json_object_object_add(obj, "roomId",
            json_object_new_string(room ? room->room_id : ""));
        json_object_object_add(obj, "role",
            json_object_new_string(peer ? peer->role : ""));
        json_object_object_add(obj, "senderId",
            json_object_new_string(peer ? peer->sender_id : ""));
        json_object_object_add(obj, "peerAddress",
            json_object_new_string(peer ? peer->peer_address : ""));
        json_object_object_add(obj, "detail",
            json_object_new_string(detail ? detail : ""));
        json = json_object_to_json_string_ext(obj, JSON_C_TO_STRING_PLAIN);
        fd = open(audit_log_path, O_WRONLY | O_CREAT | O_APPEND, 0600);
        if (fd >= 0 && json) {
            ssize_t ignored = write(fd, json, strlen(json));
            ignored = write(fd, "\n", 1);
            (void)ignored;
            close(fd);
        }
        json_object_put(obj);
    }
}

static void db_save_room(Room *room)
{
    sqlite3_stmt *stmt = NULL;
    if (db_prepare("INSERT INTO rooms(room_id,owner_hash,epoch,created_at,"
                   "last_activity_at) VALUES(?,?,?,?,?) "
                   "ON CONFLICT(room_id) DO UPDATE SET "
                   "owner_hash=excluded.owner_hash,epoch=excluded.epoch,"
                   "last_activity_at=excluded.last_activity_at", &stmt))
        return;
    sqlite3_bind_text(stmt, 1, room->room_id, -1, SQLITE_TRANSIENT);
    sqlite3_bind_blob(stmt, 2, room->owner_hash,
                      crypto_generichash_BYTES, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 3, room->epoch);
    sqlite3_bind_int64(stmt, 4, room->created_at);
    sqlite3_bind_int64(stmt, 5, room->last_activity_at);
    db_done(stmt);
}

static void db_save_invite(Room *room, Invite *invite)
{
    sqlite3_stmt *stmt = NULL;
    size_t i;
    if (db_prepare("INSERT INTO invites(room_id,token_hash,role,created_at,"
                   "expires_at,max_uses,revoked) VALUES(?,?,?,?,?,?,?) "
                   "ON CONFLICT(room_id,token_hash) DO UPDATE SET "
                   "role=excluded.role,expires_at=excluded.expires_at,"
                   "max_uses=excluded.max_uses,revoked=excluded.revoked",
                   &stmt))
        return;
    sqlite3_bind_text(stmt, 1, room->room_id, -1, SQLITE_TRANSIENT);
    sqlite3_bind_blob(stmt, 2, invite->hash, crypto_generichash_BYTES,
                      SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, invite->role, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 4, invite->created_at);
    sqlite3_bind_int64(stmt, 5, invite->expires_at);
    sqlite3_bind_int(stmt, 6, invite->max_uses);
    sqlite3_bind_int(stmt, 7, invite->revoked ? 1 : 0);
    db_done(stmt);
    for (i = 0; i < invite->used_count; i++) {
        stmt = NULL;
        if (!db_prepare("INSERT OR IGNORE INTO invite_uses"
                        "(room_id,token_hash,sender_id) VALUES(?,?,?)",
                        &stmt)) {
            sqlite3_bind_text(stmt, 1, room->room_id, -1,
                              SQLITE_TRANSIENT);
            sqlite3_bind_blob(stmt, 2, invite->hash,
                              crypto_generichash_BYTES, SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt, 3, invite->used_senders[i], -1,
                              SQLITE_TRANSIENT);
            db_done(stmt);
        }
    }
}

static void db_save_doc(Room *room, RelayDoc *doc)
{
    sqlite3_stmt *stmt = NULL;
    if (db_prepare("INSERT INTO docs(room_id,doc_id,display_path) "
                   "VALUES(?,?,?) ON CONFLICT(room_id,doc_id) DO UPDATE "
                   "SET display_path=excluded.display_path", &stmt))
        return;
    sqlite3_bind_text(stmt, 1, room->room_id, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, doc->doc_id, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, doc->display_path, -1, SQLITE_TRANSIENT);
    db_done(stmt);
}

static void db_save_update(Room *room, RelayDoc *doc, StoredUpdate *update)
{
    sqlite3_stmt *stmt = NULL;
    if (db_prepare("INSERT OR IGNORE INTO updates"
                   "(room_id,doc_id,update_id,epoch,created_at,json) "
                   "VALUES(?,?,?,?,?,?)", &stmt))
        return;
    sqlite3_bind_text(stmt, 1, room->room_id, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, doc->doc_id, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, update->update_id, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 4, update->epoch);
    sqlite3_bind_int64(stmt, 5, update->created_at);
    sqlite3_bind_text(stmt, 6, update->json, -1, SQLITE_TRANSIENT);
    db_done(stmt);
}

static void db_delete_room(const char *room_id)
{
    const char *tables[] = {"updates", "docs", "invite_uses", "invites",
                            "rooms"};
    size_t i;
    for (i = 0; i < sizeof tables / sizeof tables[0]; i++) {
        char sql[128];
        sqlite3_stmt *stmt = NULL;
        snprintf(sql, sizeof sql, "DELETE FROM %s WHERE room_id=?",
                 tables[i]);
        if (!db_prepare(sql, &stmt)) {
            sqlite3_bind_text(stmt, 1, room_id, -1, SQLITE_TRANSIENT);
            db_done(stmt);
        }
    }
}

static void free_room_contents(Room *room)
{
    size_t i, j;
    for (i = 0; i < room->doc_count; i++) {
        for (j = 0; j < room->docs[i].update_count; j++)
            free(room->docs[i].updates[j].json);
        free(room->docs[i].updates);
    }
    memset(room, 0, sizeof *room);
}

static void remove_room_at(size_t index)
{
    free_room_contents(&rooms[index]);
    if (index + 1 < room_count)
        memmove(&rooms[index], &rooms[index + 1],
                (room_count - index - 1) * sizeof *rooms);
    room_count--;
}

static void prune_retention(void)
{
    long long now = now_seconds();
    size_t i = 0;
    last_prune_at = now;
    if (relay_db && retention_days > 0) {
        sqlite3_stmt *stmt = NULL;
        if (!db_prepare("DELETE FROM audit WHERE ts<?", &stmt)) {
            sqlite3_bind_int64(stmt, 1, now - retention_days * 86400);
            db_done(stmt);
        }
    }
    while (i < room_count) {
        Room *room = &rooms[i];
        size_t d;
        bool removed = false;
        /* Expired/revoked invites are removed after the retention window;
         * expiry itself is enforced at join time immediately. */
        if (retention_days > 0) {
            size_t k = 0;
            while (k < room->invite_count) {
                Invite *invite = &room->invites[k];
                long long since = invite->expires_at ?
                    invite->expires_at : invite->created_at;
                if ((invite->revoked || (invite->expires_at &&
                     invite->expires_at <= now)) &&
                    since < now - retention_days * 86400) {
                    sqlite3_stmt *stmt = NULL;
                    if (!db_prepare("DELETE FROM invites WHERE room_id=? "
                                    "AND token_hash=?", &stmt)) {
                        sqlite3_bind_text(stmt, 1, room->room_id, -1,
                                          SQLITE_TRANSIENT);
                        sqlite3_bind_blob(stmt, 2, invite->hash,
                            crypto_generichash_BYTES, SQLITE_TRANSIENT);
                        db_done(stmt);
                    }
                    memmove(&room->invites[k], &room->invites[k + 1],
                            (room->invite_count - k - 1) *
                                sizeof *room->invites);
                    room->invite_count--;
                    {
                        size_t peer_i;
                        for (peer_i = 0; peer_i < room->peer_count;
                             peer_i++) {
                            int *index = &room->peers[peer_i]->invite_index;
                            if (*index == (int)k) *index = -1;
                            else if (*index > (int)k) (*index)--;
                        }
                    }
                } else k++;
            }
        }
        if (update_retention_days > 0) {
            long long cutoff = now - update_retention_days * 86400;
            sqlite3_stmt *stmt = NULL;
            if (!db_prepare("DELETE FROM updates WHERE room_id=? "
                            "AND created_at<?", &stmt)) {
                sqlite3_bind_text(stmt, 1, room->room_id, -1,
                                  SQLITE_TRANSIENT);
                sqlite3_bind_int64(stmt, 2, cutoff);
                db_done(stmt);
            }
            for (d = 0; d < room->doc_count; d++) {
                RelayDoc *doc = &room->docs[d];
                size_t u = 0;
                while (u < doc->update_count) {
                    if (doc->updates[u].created_at < cutoff) {
                        doc->update_bytes -= doc->updates[u].bytes;
                        free(doc->updates[u].json);
                        memmove(&doc->updates[u], &doc->updates[u + 1],
                                (doc->update_count - u - 1) *
                                    sizeof *doc->updates);
                        doc->update_count--;
                    } else u++;
                }
            }
        }
        if (retention_days > 0 && !room->peer_count &&
            room->last_activity_at < now - retention_days * 86400) {
            audit_event("room_retention_deleted", room, NULL, "");
            db_delete_room(room->room_id);
            remove_room_at(i);
            removed = true;
        }
        if (!removed) i++;
    }
}

static bool auth_rate_limited(const char *address)
{
    size_t i;
    long long now = now_seconds();
    for (i = 0; i < MAX_AUTH_BUCKETS; i++) {
        if (!strcmp(auth_buckets[i].address, address))
            return now - auth_buckets[i].window_start < 60 &&
                   auth_buckets[i].failures >= 20;
    }
    return false;
}

static void auth_failure(const char *address)
{
    size_t i, slot = 0;
    long long now = now_seconds();
    for (i = 0; i < MAX_AUTH_BUCKETS; i++) {
        if (!strcmp(auth_buckets[i].address, address)) { slot = i; break; }
        if (!auth_buckets[i].address[0]) { slot = i; break; }
        if (now - auth_buckets[i].window_start >= 60) slot = i;
    }
    if (strcmp(auth_buckets[slot].address, address) ||
        now - auth_buckets[slot].window_start >= 60) {
        snprintf(auth_buckets[slot].address,
                 sizeof auth_buckets[slot].address, "%s", address);
        auth_buckets[slot].window_start = now;
        auth_buckets[slot].failures = 0;
    }
    auth_buckets[slot].failures++;
}

static int peer_send(Peer *peer, const char *json)
{
    char *copy;
    if (!peer || !json || peer->queue_count - peer->queue_head > 4096 ||
        peer->queue_bytes + strlen(json) > MAX_QUEUE_BYTES)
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
    peer->queue_bytes += strlen(json);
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

static void peer_error_fatal(Peer *peer, const char *code,
                             const char *message)
{
    json_object *obj = json_object_new_object();
    if (!obj) return;
    json_object_object_add(obj, "type", json_object_new_string("error"));
    json_object_object_add(obj, "code", json_object_new_string(code));
    json_object_object_add(obj, "message", json_object_new_string(message));
    json_object_object_add(obj, "fatal", json_object_new_boolean(true));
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
    json_object_object_add(obj, "epoch",
                           json_object_new_int64(room->epoch));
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

static void join_rejected(Peer *peer, Room *room, const char *code,
                          const char *message)
{
    peer->failed_joins++;
    auth_failure(peer->peer_address);
    audit_event("join_rejected", room, peer, code);
    peer_error_fatal(peer, code, message);
    if (peer->failed_joins >= 5) peer->close_after_flush = true;
}

static void handle_join(Peer *peer, json_object *msg)
{
    const char *room_id, *name, *role, *token, *requested_sender;
    Room *room;
    json_object *event;
    const char *event_json;
    int invite_index = -1;
    if (peer->room) {
        peer_error(peer, "invalid", "already joined");
        return;
    }
    if (auth_rate_limited(peer->peer_address)) {
        peer_error(peer, "rate_limited", "too many failed joins");
        peer->close_after_flush = true;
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
        join_rejected(peer, NULL, "invalid", "invalid join");
        return;
    }
    snprintf(peer->sender_id, sizeof peer->sender_id, "%s",
             requested_sender);
    snprintf(peer->display_name, sizeof peer->display_name, "%s", name);
    snprintf(peer->role, sizeof peer->role, "%s", role);
    room = find_room(room_id);
    if (!room) {
        if (strcmp(role, "owner")) {
            join_rejected(peer, NULL, "not_joined", "room does not exist");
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
        room->epoch = 1;
        room->created_at = now_seconds();
        room->last_activity_at = room->created_at;
        db_save_room(room);
        audit_event("room_created", room, peer, "");
    } else if (room->deleted) {
        join_rejected(peer, room, "not_joined", "room was deleted");
        return;
    } else if (!strcmp(role, "owner")) {
        if (!token_matches(token, room->owner_hash)) {
            join_rejected(peer, room, "forbidden", "owner token rejected");
            return;
        }
    } else {
        size_t i;
        long long now = now_seconds();
        for (i = 0; i < room->invite_count; i++) {
            Invite *invite = &room->invites[i];
            size_t u;
            bool known_sender = false;
            if (strcmp(invite->role, role) ||
                !token_matches(token, invite->hash) || invite->revoked ||
                (invite->expires_at && invite->expires_at <= now))
                continue;
            for (u = 0; u < invite->used_count; u++) {
                if (!strcmp(invite->used_senders[u], requested_sender))
                    known_sender = true;
            }
            if (invite->max_uses && !known_sender &&
                (int)invite->used_count >= invite->max_uses)
                continue;
            invite_index = (int)i;
            if (!known_sender && invite->used_count < 8) {
                strcpy(invite->used_senders[invite->used_count++],
                       requested_sender);
                db_save_invite(room, invite);
            }
            break;
        }
        if (invite_index < 0) {
            join_rejected(peer, room, "forbidden",
                          "invite token rejected, expired, revoked, or exhausted");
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
    peer->invite_index = invite_index;
    peer->room = room;
    room->last_activity_at = now_seconds();
    db_save_room(room);
    room->peers[room->peer_count++] = peer;
    audit_event("join_ok", room, peer, "");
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

static bool get_optional_int(json_object *obj, const char *key,
                             long long fallback, long long *out)
{
    json_object *value;
    if (!json_object_object_get_ex(obj, key, &value)) {
        *out = fallback;
        return true;
    }
    if (!json_object_is_type(value, json_type_int)) return false;
    *out = json_object_get_int64(value);
    return true;
}

static void handle_register_invite(Peer *peer, json_object *msg)
{
    const char *role, *token;
    Room *room = peer->room;
    size_t i;
    json_object *ack;
    long long expires_in, max_uses;
    if (strcmp(peer->role, "owner")) {
        peer_error(peer, "forbidden", "only the owner can invite");
        return;
    }
    if (!get_string(msg, "role", &role) ||
        (strcmp(role, "editor") && strcmp(role, "viewer")) ||
        !get_string(msg, "authToken", &token) ||
        strlen(token) < 16 || strlen(token) > 128 ||
        !get_optional_int(msg, "expiresInSeconds", 0, &expires_in) ||
        expires_in < 0 || expires_in > 365LL * 86400 ||
        !get_optional_int(msg, "maxUses", 0, &max_uses) ||
        max_uses < 0 || max_uses > 8) {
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
        memset(&room->invites[i], 0, sizeof room->invites[i]);
        strcpy(room->invites[i].role, role);
        hash_token(token, room->invites[i].hash);
        room->invites[i].created_at = now_seconds();
    }
    room->invites[i].expires_at = expires_in ?
        now_seconds() + expires_in : 0;
    room->invites[i].max_uses = (int)max_uses;
    room->invites[i].revoked = false;
    db_save_invite(room, &room->invites[i]);
    audit_event("invite_registered", room, peer, role);
    ack = json_object_new_object();
    json_object_object_add(ack, "type",
                           json_object_new_string("invite-registered"));
    json_object_object_add(ack, "role", json_object_new_string(role));
    json_object_object_add(ack, "expiresAt",
        json_object_new_int64(room->invites[i].expires_at));
    json_object_object_add(ack, "maxUses",
                           json_object_new_int((int)max_uses));
    peer_send_object(peer, ack);
}

static void kick_peer(Peer *target, const char *code, const char *message)
{
    peer_error_fatal(target, code, message);
    target->close_after_flush = true;
    if (target->wsi) lws_callback_on_writable(target->wsi);
}

static void handle_revoke_invite(Peer *peer, json_object *msg)
{
    const char *token;
    Room *room = peer->room;
    size_t i;
    bool found = false;
    json_object *ack;
    if (strcmp(peer->role, "owner")) {
        peer_error(peer, "forbidden", "only the owner can revoke invites");
        return;
    }
    if (!get_string(msg, "authToken", &token) ||
        strlen(token) < 16 || strlen(token) > 128) {
        peer_error(peer, "invalid", "invalid invite revocation");
        return;
    }
    for (i = 0; i < room->invite_count; i++) {
        if (token_matches(token, room->invites[i].hash)) {
            room->invites[i].revoked = true;
            db_save_invite(room, &room->invites[i]);
            found = true;
        }
    }
    for (i = 0; i < room->peer_count; i++) {
        Peer *target = room->peers[i];
        if (target->invite_index >= 0 &&
            token_matches(token,
                          room->invites[target->invite_index].hash))
            kick_peer(target, "forbidden", "invite revoked");
    }
    audit_event("invite_revoked", room, peer, found ? "found" : "missing");
    ack = json_object_new_object();
    json_object_object_add(ack, "type",
                           json_object_new_string("invite-revoked"));
    json_object_object_add(ack, "found", json_object_new_boolean(found));
    peer_send_object(peer, ack);
}

static void handle_revoke_peer(Peer *peer, json_object *msg)
{
    const char *sender;
    Room *room = peer->room;
    size_t i;
    bool found = false;
    json_object *ack;
    if (strcmp(peer->role, "owner")) {
        peer_error(peer, "forbidden", "only the owner can revoke peers");
        return;
    }
    if (!get_string(msg, "senderId", &sender) ||
        strlen(sender) != 32 || !folio_collab_actor_valid(sender)) {
        peer_error(peer, "invalid", "invalid peer revocation");
        return;
    }
    for (i = 0; i < room->peer_count; i++) {
        Peer *target = room->peers[i];
        if (!strcmp(target->sender_id, sender) &&
            strcmp(target->role, "owner")) {
            if (target->invite_index >= 0) {
                room->invites[target->invite_index].revoked = true;
                db_save_invite(room,
                               &room->invites[target->invite_index]);
            }
            kick_peer(target, "forbidden", "access revoked by owner");
            found = true;
        }
    }
    audit_event("peer_revoked", room, peer, found ? "found" : "missing");
    ack = json_object_new_object();
    json_object_object_add(ack, "type",
                           json_object_new_string("peer-revoked"));
    json_object_object_add(ack, "senderId", json_object_new_string(sender));
    json_object_object_add(ack, "found", json_object_new_boolean(found));
    peer_send_object(peer, ack);
}

static void handle_rotate_epoch(Peer *peer, json_object *msg)
{
    Room *room = peer->room;
    long long epoch;
    const char *payload, *update_id;
    json_object *event, *ack;
    const char *event_json;
    size_t d;
    if (strcmp(peer->role, "owner")) {
        peer_error(peer, "forbidden", "only the owner can rotate the epoch");
        return;
    }
    if (!get_optional_int(msg, "epoch", 0, &epoch) ||
        epoch != room->epoch + 1 ||
        !get_string(msg, "payload", &payload) || !payload[0] ||
        strlen(payload) > 65536 ||
        !get_string(msg, "updateId", &update_id) ||
        !folio_collab_id_valid(update_id)) {
        peer_error(peer, "invalid", "invalid epoch rotation");
        return;
    }
    room->epoch = epoch;
    room->last_activity_at = now_seconds();
    db_save_room(room);
    if (relay_db) {
        sqlite3_stmt *stmt = NULL;
        if (!db_prepare("DELETE FROM updates WHERE room_id=?", &stmt)) {
            sqlite3_bind_text(stmt, 1, room->room_id, -1,
                              SQLITE_TRANSIENT);
            db_done(stmt);
        }
    }
    for (d = 0; d < room->doc_count; d++) {
        RelayDoc *doc = &room->docs[d];
        size_t u;
        for (u = 0; u < doc->update_count; u++)
            free(doc->updates[u].json);
        doc->update_count = 0;
        doc->update_bytes = 0;
    }
    event = json_object_new_object();
    json_object_object_add(event, "type",
                           json_object_new_string("key-rotation"));
    json_object_object_add(event, "roomId",
                           json_object_new_string(room->room_id));
    json_object_object_add(event, "epoch", json_object_new_int64(epoch));
    json_object_object_add(event, "senderId",
                           json_object_new_string(peer->sender_id));
    json_object_object_add(event, "updateId",
                           json_object_new_string(update_id));
    json_object_object_add(event, "payload",
                           json_object_new_string(payload));
    event_json = json_object_to_json_string_ext(event,
                                                JSON_C_TO_STRING_PLAIN);
    if (event_json) broadcast(room, peer, event_json);
    json_object_put(event);
    audit_event("epoch_rotated", room, peer, "");
    ack = json_object_new_object();
    json_object_object_add(ack, "type",
                           json_object_new_string("epoch-rotated"));
    json_object_object_add(ack, "epoch", json_object_new_int64(epoch));
    peer_send_object(peer, ack);
}

static void handle_delete_room(Peer *peer)
{
    Room *room = peer->room;
    json_object *event;
    const char *event_json;
    size_t i;
    if (strcmp(peer->role, "owner")) {
        peer_error(peer, "forbidden", "only the owner can delete the room");
        return;
    }
    room->deleted = true;
    audit_event("room_deleted", room, peer, "");
    db_delete_room(room->room_id);
    event = json_object_new_object();
    json_object_object_add(event, "type",
                           json_object_new_string("room-deleted"));
    json_object_object_add(event, "roomId",
                           json_object_new_string(room->room_id));
    event_json = json_object_to_json_string_ext(event,
                                                JSON_C_TO_STRING_PLAIN);
    if (event_json) broadcast(room, NULL, event_json);
    json_object_put(event);
    for (i = 0; i < room->peer_count; i++) {
        room->peers[i]->close_after_flush = true;
        if (room->peers[i]->wsi)
            lws_callback_on_writable(room->peers[i]->wsi);
    }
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
        !path[0] || strlen(path) >= 512 || strchr(path, '\n') || strchr(path, '\r')) {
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
    db_save_doc(room, doc);
    room->last_activity_at = now_seconds();
    db_save_room(room);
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
    long long epoch;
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
        !payload[0] || strlen(payload) > MAX_PAYLOAD ||
        !get_optional_int(msg, "epoch", room->epoch, &epoch) ||
        epoch != room->epoch || room->deleted) {
        peer_error(peer, "invalid", "invalid update or stale epoch");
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
        stored->epoch = epoch;
        stored->created_at = now_seconds();
        db_save_update(room, doc, stored);
        room->last_activity_at = stored->created_at;
        db_save_room(room);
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
    long long epoch;
    long long now = now_ms();
    if (now - peer->last_presence_ms < 250) return;
    if (!get_string(msg, "docId", &doc_id) ||
        !find_doc(peer->room, doc_id) ||
        !get_string(msg, "senderId", &sender_id) ||
        strcmp(sender_id, peer->sender_id) ||
        !get_string(msg, "payload", &payload) ||
        !payload[0] || strlen(payload) > 65536 ||
        !get_optional_int(msg, "epoch", peer->room->epoch, &epoch) ||
        epoch != peer->room->epoch || peer->room->deleted) {
        peer_error(peer, "invalid", "invalid presence or stale epoch");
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
        peer->window_bytes = 0;
    }
    peer->window_bytes += len;
    if (++peer->window_messages > 300 ||
        peer->window_bytes > MAX_WINDOW_BYTES) {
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
    } else if (!strcmp(type, "revoke-invite")) {
        handle_revoke_invite(peer, msg);
    } else if (!strcmp(type, "revoke-peer")) {
        handle_revoke_peer(peer, msg);
    } else if (!strcmp(type, "rotate-epoch")) {
        handle_rotate_epoch(peer, msg);
    } else if (!strcmp(type, "delete-room")) {
        handle_delete_room(peer);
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
        if (event_json && !room->deleted)
            broadcast(room, NULL, event_json);
        json_object_put(event);
        if (room->deleted && room->peer_count == 0) {
            size_t index = (size_t)(room - rooms);
            remove_room_at(index);
        }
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
        if (connection_count >= max_connections) return -1;
        session->peer = calloc(1, sizeof *session->peer);
        if (!session->peer) return -1;
        connection_count++;
        session->peer->wsi = wsi;
        session->peer->invite_index = -1;
        lws_get_peer_simple(wsi, session->peer->peer_address,
                            sizeof session->peer->peer_address);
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
        if (peer->queue_head < peer->queue_count) {
            /* libwebsockets allows one lws_write per writable callback. */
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
            peer->queue_bytes -= json_len;
            free(json);
            peer->queue[peer->queue_head++] = NULL;
        }
        if (peer->queue_head == peer->queue_count) {
            peer->queue_head = 0;
            peer->queue_count = 0;
            peer->queue_bytes = 0;
            if (peer->close_after_flush) return -1;
        } else {
            lws_callback_on_writable(wsi);
        }
        return 0;
    }
    case LWS_CALLBACK_CLOSED:
        if (session->peer) {
            if (connection_count > 0) connection_count--;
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


static int db_exec(const char *sql)
{
    char *error = NULL;
    int rc = sqlite3_exec(relay_db, sql, NULL, NULL, &error);
    if (error) sqlite3_free(error);
    return rc == SQLITE_OK ? 0 : -1;
}

static int open_database(void)
{
    char path[1024];
    sqlite3_stmt *stmt = NULL;
    if (!data_dir[0]) return 0;
    if (mkdir(data_dir, 0700) && errno != EEXIST) return -1;
    chmod(data_dir, 0700);
    snprintf(path, sizeof path, "%s/relay.sqlite3", data_dir);
    if (sqlite3_open(path, &relay_db) != SQLITE_OK) return -1;
    chmod(path, 0600);
    if (db_exec("PRAGMA journal_mode=WAL; PRAGMA synchronous=FULL; "
                "PRAGMA foreign_keys=ON; PRAGMA busy_timeout=5000; "
                "CREATE TABLE IF NOT EXISTS rooms(room_id TEXT PRIMARY KEY,"
                "owner_hash BLOB NOT NULL,epoch INTEGER NOT NULL,"
                "created_at INTEGER NOT NULL,last_activity_at INTEGER NOT NULL);"
                "CREATE TABLE IF NOT EXISTS invites(room_id TEXT NOT NULL,"
                "token_hash BLOB NOT NULL,role TEXT NOT NULL,"
                "created_at INTEGER NOT NULL,expires_at INTEGER NOT NULL,"
                "max_uses INTEGER NOT NULL,revoked INTEGER NOT NULL,"
                "PRIMARY KEY(room_id,token_hash));"
                "CREATE TABLE IF NOT EXISTS invite_uses(room_id TEXT NOT NULL,"
                "token_hash BLOB NOT NULL,sender_id TEXT NOT NULL,"
                "PRIMARY KEY(room_id,token_hash,sender_id));"
                "CREATE TABLE IF NOT EXISTS docs(room_id TEXT NOT NULL,"
                "doc_id TEXT NOT NULL,display_path TEXT NOT NULL,"
                "PRIMARY KEY(room_id,doc_id));"
                "CREATE TABLE IF NOT EXISTS updates(room_id TEXT NOT NULL,"
                "doc_id TEXT NOT NULL,update_id TEXT NOT NULL,"
                "epoch INTEGER NOT NULL,created_at INTEGER NOT NULL,"
                "json TEXT NOT NULL,PRIMARY KEY(room_id,doc_id,update_id));"
                "CREATE INDEX IF NOT EXISTS updates_created "
                "ON updates(created_at);"
                "CREATE TABLE IF NOT EXISTS audit(id INTEGER PRIMARY KEY,"
                "ts INTEGER NOT NULL,event TEXT NOT NULL,room_id TEXT,"
                "role TEXT,sender_id TEXT,peer_address TEXT,detail TEXT);"
                "CREATE INDEX IF NOT EXISTS audit_ts ON audit(ts);"))
        return -1;
    /* Load rooms. Caps are enforced; excess persisted state is an operator
     * error rather than silently dropping rooms. */
    if (db_prepare("SELECT room_id,owner_hash,epoch,created_at,"
                   "last_activity_at FROM rooms ORDER BY created_at",
                   &stmt))
        return -1;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        Room *room;
        const unsigned char *id = sqlite3_column_text(stmt, 0);
        const void *hash = sqlite3_column_blob(stmt, 1);
        if (!id || !hash || sqlite3_column_bytes(stmt, 1) !=
                crypto_generichash_BYTES || room_count >= MAX_ROOMS) {
            sqlite3_finalize(stmt);
            return -1;
        }
        room = &rooms[room_count++];
        memset(room, 0, sizeof *room);
        snprintf(room->room_id, sizeof room->room_id, "%s", id);
        memcpy(room->owner_hash, hash, crypto_generichash_BYTES);
        room->epoch = sqlite3_column_int64(stmt, 2);
        room->created_at = sqlite3_column_int64(stmt, 3);
        room->last_activity_at = sqlite3_column_int64(stmt, 4);
        if (room->epoch < 1) room->epoch = 1;
    }
    sqlite3_finalize(stmt);
    stmt = NULL;
    if (!db_prepare("SELECT room_id,token_hash,role,created_at,expires_at,"
                    "max_uses,revoked FROM invites", &stmt)) {
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            Room *room = find_room((const char *)sqlite3_column_text(stmt, 0));
            Invite *invite;
            const void *hash = sqlite3_column_blob(stmt, 1);
            if (!room || !hash || !sqlite3_column_text(stmt, 2) ||
                room->invite_count >= MAX_INVITES_PER_ROOM)
                continue;
            invite = &room->invites[room->invite_count++];
            memset(invite, 0, sizeof *invite);
            memcpy(invite->hash, hash, crypto_generichash_BYTES);
            snprintf(invite->role, sizeof invite->role, "%s",
                     sqlite3_column_text(stmt, 2));
            invite->created_at = sqlite3_column_int64(stmt, 3);
            invite->expires_at = sqlite3_column_int64(stmt, 4);
            invite->max_uses = sqlite3_column_int(stmt, 5);
            invite->revoked = sqlite3_column_int(stmt, 6) != 0;
        }
        sqlite3_finalize(stmt);
    }
    stmt = NULL;
    if (!db_prepare("SELECT room_id,token_hash,sender_id FROM invite_uses",
                    &stmt)) {
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            Room *room = find_room((const char *)sqlite3_column_text(stmt, 0));
            const void *hash = sqlite3_column_blob(stmt, 1);
            const unsigned char *sender = sqlite3_column_text(stmt, 2);
            size_t i;
            if (!room || !hash || !sender) continue;
            for (i = 0; i < room->invite_count; i++) {
                if (!memcmp(room->invites[i].hash, hash,
                            crypto_generichash_BYTES) &&
                    room->invites[i].used_count < 8) {
                    snprintf(room->invites[i]
                                 .used_senders[room->invites[i].used_count++],
                             33, "%s", sender);
                }
            }
        }
        sqlite3_finalize(stmt);
    }
    stmt = NULL;
    if (!db_prepare("SELECT room_id,doc_id,display_path FROM docs", &stmt)) {
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            Room *room = find_room((const char *)sqlite3_column_text(stmt, 0));
            RelayDoc *doc;
            if (!room || !sqlite3_column_text(stmt, 1) ||
                !sqlite3_column_text(stmt, 2) ||
                room->doc_count >= MAX_DOCS_PER_ROOM) continue;
            doc = &room->docs[room->doc_count++];
            memset(doc, 0, sizeof *doc);
            snprintf(doc->doc_id, sizeof doc->doc_id, "%s",
                     sqlite3_column_text(stmt, 1));
            snprintf(doc->display_path, sizeof doc->display_path, "%s",
                     sqlite3_column_text(stmt, 2));
        }
        sqlite3_finalize(stmt);
    }
    stmt = NULL;
    if (!db_prepare("SELECT room_id,doc_id,update_id,epoch,created_at,json "
                    "FROM updates ORDER BY created_at,rowid", &stmt)) {
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            Room *room = find_room((const char *)sqlite3_column_text(stmt, 0));
            RelayDoc *doc;
            StoredUpdate *update;
            const unsigned char *json = sqlite3_column_text(stmt, 5);
            if (!room || !json || !sqlite3_column_text(stmt, 1) ||
                !sqlite3_column_text(stmt, 2)) continue;
            doc = find_doc(room, (const char *)sqlite3_column_text(stmt, 1));
            if (!doc || doc->update_count >= MAX_UPDATES_PER_DOC ||
                doc->update_bytes + strlen((const char *)json) >
                    MAX_UPDATE_LOG_BYTES)
                continue;
            if (doc->update_count == doc->update_cap) {
                size_t next = doc->update_cap ? doc->update_cap * 2 : 16;
                StoredUpdate *tmp = realloc(doc->updates,
                                            next * sizeof *tmp);
                if (!tmp) { sqlite3_finalize(stmt); return -1; }
                doc->updates = tmp;
                doc->update_cap = next;
            }
            update = &doc->updates[doc->update_count];
            memset(update, 0, sizeof *update);
            update->json = strdup((const char *)json);
            if (!update->json) { sqlite3_finalize(stmt); return -1; }
            snprintf(update->update_id, sizeof update->update_id, "%s",
                     sqlite3_column_text(stmt, 2));
            update->epoch = sqlite3_column_int64(stmt, 3);
            update->created_at = sqlite3_column_int64(stmt, 4);
            update->bytes = strlen(update->json);
            doc->update_count++;
            doc->update_bytes += update->bytes;
        }
        sqlite3_finalize(stmt);
    }
    prune_retention();
    return 0;
}

static bool loopback_bind(const char *address)
{
    return !strcmp(address, "127.0.0.1") || !strcmp(address, "::1") ||
           !strcmp(address, "localhost") || !strncmp(address, "127.", 4);
}

static void usage(const char *program)
{
    fprintf(stderr,
        "usage: %s [--bind 127.0.0.1] [--port 8765] [--data-dir DIR]\n"
        "  [--tls-cert FILE --tls-key FILE] [--audit-log FILE]\n"
        "  [--retention-days N] [--update-retention-days N]\n"
        "  [--max-connections N] [--allow-insecure-nonloopback]\n",
        program);
}

int main(int argc, char **argv)
{
    const char *bind_address = "127.0.0.1";
    const char *tls_cert = NULL;
    const char *tls_key = NULL;
    bool allow_insecure_nonloopback = false;
    int port = 8765;
    int i;
    struct lws_context_creation_info info;
    struct lws_context *context;
    struct stat key_stat;
    umask(0077);
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--bind") && i + 1 < argc) {
            bind_address = argv[++i];
        } else if (!strcmp(argv[i], "--port") && i + 1 < argc) {
            port = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--data-dir") && i + 1 < argc) {
            snprintf(data_dir, sizeof data_dir, "%s", argv[++i]);
        } else if (!strcmp(argv[i], "--tls-cert") && i + 1 < argc) {
            tls_cert = argv[++i];
        } else if (!strcmp(argv[i], "--tls-key") && i + 1 < argc) {
            tls_key = argv[++i];
        } else if (!strcmp(argv[i], "--audit-log") && i + 1 < argc) {
            snprintf(audit_log_path, sizeof audit_log_path, "%s",
                     argv[++i]);
        } else if (!strcmp(argv[i], "--retention-days") && i + 1 < argc) {
            retention_days = atoll(argv[++i]);
        } else if (!strcmp(argv[i], "--update-retention-days") &&
                   i + 1 < argc) {
            update_retention_days = atoll(argv[++i]);
        } else if (!strcmp(argv[i], "--max-connections") && i + 1 < argc) {
            max_connections = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--allow-insecure-nonloopback")) {
            allow_insecure_nonloopback = true;
        } else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) {
            usage(argv[0]);
            return 0;
        } else {
            usage(argv[0]);
            return 2;
        }
    }
    if ((tls_cert && !tls_key) || (!tls_cert && tls_key)) {
        fprintf(stderr, "--tls-cert and --tls-key must be used together\n");
        return 2;
    }
    if (!loopback_bind(bind_address) && !tls_cert &&
        !allow_insecure_nonloopback) {
        fprintf(stderr,
                "refusing non-loopback plain ws:// bind %s; use "
                "--tls-cert/--tls-key for wss:// or explicitly pass "
                "--allow-insecure-nonloopback\n", bind_address);
        return 2;
    }
    if (tls_key && (stat(tls_key, &key_stat) ||
                    (key_stat.st_mode & 0077))) {
        fprintf(stderr,
                "TLS private key must exist and have mode 0600 or stricter\n");
        return 2;
    }
    if (port < 0 || port > 65535 || retention_days < 0 ||
        retention_days > 3650 || update_retention_days < 0 ||
        update_retention_days > 3650 || max_connections < 1 ||
        max_connections > 4096 || sodium_init() < 0)
        return 2;
    if (open_database()) {
        fprintf(stderr, "could not open relay data directory/database\n");
        return 1;
    }
    unsetenv("http_proxy"); unsetenv("https_proxy");
    unsetenv("HTTP_PROXY"); unsetenv("HTTPS_PROXY");
    unsetenv("all_proxy"); unsetenv("ALL_PROXY");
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
    if (tls_cert) {
        info.ssl_cert_filepath = tls_cert;
        info.ssl_private_key_filepath = tls_key;
        info.options |= LWS_SERVER_OPTION_REDIRECT_HTTP_TO_HTTPS;
    }
    lws_set_log_level(LLL_ERR | LLL_WARN, NULL);
    context = lws_create_context(&info);
    if (!context) {
        fprintf(stderr, "could not start collaboration relay\n");
        if (relay_db) sqlite3_close(relay_db);
        return 1;
    }
    printf("folio-collab-relay listening on %s://%s:%d\n",
           tls_cert ? "wss" : "ws", bind_address,
           lws_get_vhost_port(lws_get_vhost_by_name(context, "default")));
    fflush(stdout);
    audit_event("relay_started", NULL, NULL, tls_cert ? "wss" : "ws");
    while (!stop_requested && lws_service(context, 100) >= 0) {
        if (now_seconds() - last_prune_at >= 3600) prune_retention();
    }
    audit_event("relay_stopped", NULL, NULL, "");
    lws_context_destroy(context);
    if (relay_db) sqlite3_close(relay_db);
    return 0;
}

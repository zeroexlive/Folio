#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#include "collab_client.h"
#include "helper_protocol.h"

#include <errno.h>
#include <fcntl.h>
#include <json-c/json.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

typedef struct {
    pid_t pid;
    int to_helper;
    int from_helper;
    long long next_id;
    FolioHelperParser parser;
} Impl;

static bool path_executable(const char *path)
{
    return path && path[0] && access(path, X_OK) == 0;
}

int folio_collab_helper_path(char *out, size_t cap)
{
    const char *env = getenv("FOLIO_COLLAB_HOST_PATH");
    char exe[PATH_MAX];
    ssize_t n;
    const char *suffixes[] = {
        "/folio-collab-host",
        "/../libexec/folio/folio-collab-host",
        "/../lib/folio/folio-collab-host",
        NULL
    };
    size_t i;
    if (!out || !cap) return -1;
    out[0] = 0;
    if (path_executable(env)) {
        if (strlen(env) >= cap) return -1;
        strcpy(out, env);
        return 0;
    }
    n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (n > 0) {
        char *slash;
        exe[n] = 0;
        slash = strrchr(exe, '/');
        if (slash) *slash = 0;
        for (i = 0; suffixes[i]; i++) {
            char candidate[PATH_MAX];
            if (snprintf(candidate, sizeof candidate, "%s%s",
                         exe, suffixes[i]) >= (int)sizeof candidate)
                continue;
            if (path_executable(candidate) && strlen(candidate) < cap) {
                strcpy(out, candidate);
                return 0;
            }
        }
    }
    {
        const char *fixed[] = {
            "/usr/libexec/folio/folio-collab-host",
            "/usr/local/libexec/folio/folio-collab-host",
            "/usr/lib/folio/folio-collab-host",
            NULL
        };
        for (i = 0; fixed[i]; i++) {
            if (path_executable(fixed[i]) && strlen(fixed[i]) < cap) {
                strcpy(out, fixed[i]);
                return 0;
            }
        }
    }
    return -1;
}

void folio_collab_client_clear_events(FolioCollabClient *client)
{
    size_t i;
    if (!client) return;
    for (i = 0; i < client->event_count; i++) free(client->events[i].text);
    memset(client->events, 0, sizeof client->events);
    client->event_count = 0;
}

void folio_collab_client_init(FolioCollabClient *client)
{
    if (!client) return;
    memset(client, 0, sizeof *client);
    strcpy(client->state, "idle");
}

void folio_collab_client_close(FolioCollabClient *client)
{
    Impl *impl;
    if (!client) return;
    folio_collab_client_clear_events(client);
    impl = client->impl;
    if (impl) {
        if (impl->to_helper >= 0) close(impl->to_helper);
        if (impl->from_helper >= 0) close(impl->from_helper);
        if (impl->pid > 0) {
            int status;
            kill(impl->pid, SIGTERM);
            waitpid(impl->pid, &status, 0);
        }
        folio_helper_parser_free(&impl->parser);
        free(impl);
    }
    folio_collab_client_init(client);
}

static int write_all(int fd, const char *data, size_t len)
{
    while (len) {
        ssize_t n = write(fd, data, len);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        data += n;
        len -= (size_t)n;
    }
    return 0;
}

static int send_request(FolioCollabClient *client, const char *method,
                        json_object *params)
{
    Impl *impl = client ? client->impl : NULL;
    json_object *obj;
    const char *json;
    char *frame = NULL;
    size_t frame_len = 0;
    int rc;
    if (!impl || impl->to_helper < 0) {
        json_object_put(params);
        return -1;
    }
    obj = json_object_new_object();
    if (!obj) { json_object_put(params); return -1; }
    json_object_object_add(obj, "jsonrpc", json_object_new_string("2.0"));
    json_object_object_add(obj, "id",
                           json_object_new_int64(impl->next_id++));
    json_object_object_add(obj, "method", json_object_new_string(method));
    json_object_object_add(obj, "params", params);
    json = json_object_to_json_string_ext(obj, JSON_C_TO_STRING_PLAIN);
    rc = json && !folio_helper_frame_encode(json, strlen(json),
                                            &frame, &frame_len)
             ? write_all(impl->to_helper, frame, frame_len)
             : -1;
    free(frame);
    json_object_put(obj);
    if (rc) snprintf(client->error, sizeof client->error,
                     "Could not send collaboration request");
    return rc;
}

static int spawn_helper(FolioCollabClient *client, const char *path)
{
    int to_pipe[2], from_pipe[2];
    pid_t pid;
    Impl *impl;
    if (!path_executable(path) || pipe(to_pipe) || pipe(from_pipe))
        return -1;
    pid = fork();
    if (pid < 0) {
        close(to_pipe[0]); close(to_pipe[1]);
        close(from_pipe[0]); close(from_pipe[1]);
        return -1;
    }
    if (pid == 0) {
        int devnull = open("/dev/null", O_WRONLY);
        dup2(to_pipe[0], STDIN_FILENO);
        dup2(from_pipe[1], STDOUT_FILENO);
        if (devnull >= 0) dup2(devnull, STDERR_FILENO);
        close(to_pipe[0]); close(to_pipe[1]);
        close(from_pipe[0]); close(from_pipe[1]);
        if (devnull > STDERR_FILENO) close(devnull);
        execl(path, path, (char *)NULL);
        _exit(127);
    }
    close(to_pipe[0]);
    close(from_pipe[1]);
    impl = calloc(1, sizeof *impl);
    if (!impl) {
        close(to_pipe[1]); close(from_pipe[0]);
        kill(pid, SIGTERM);
        waitpid(pid, NULL, 0);
        return -1;
    }
    impl->pid = pid;
    impl->to_helper = to_pipe[1];
    impl->from_helper = from_pipe[0];
    impl->next_id = 1;
    folio_helper_parser_init(&impl->parser);
    fcntl(impl->from_helper, F_SETFL,
          fcntl(impl->from_helper, F_GETFL, 0) | O_NONBLOCK);
    client->impl = impl;
    client->active = true;
    return 0;
}

int folio_collab_client_start(FolioCollabClient *client,
                              const char *helper_path,
                              const char *relay_url,
                              const char *room_id,
                              const char *display_name,
                              const char *role,
                              const char *auth_token,
                              const char *room_key_base64,
                              long long epoch)
{
    json_object *params;
    if (!client || client->active) return -1;
    folio_collab_client_init(client);
    if (spawn_helper(client, helper_path)) {
        snprintf(client->error, sizeof client->error,
                 "Collaboration helper is not installed or could not start");
        strcpy(client->state, "error");
        return -1;
    }
    if (send_request(client, "initialize", json_object_new_object())) {
        folio_collab_client_close(client);
        return -1;
    }
    params = json_object_new_object();
    json_object_object_add(params, "relayUrl",
                           json_object_new_string(relay_url));
    json_object_object_add(params, "roomId",
                           json_object_new_string(room_id));
    json_object_object_add(params, "displayName",
                           json_object_new_string(display_name));
    json_object_object_add(params, "role", json_object_new_string(role));
    json_object_object_add(params, "authToken",
                           json_object_new_string(auth_token));
    json_object_object_add(params, "roomKey",
                           json_object_new_string(room_key_base64));
    json_object_object_add(params, "epoch",
                           json_object_new_int64(epoch > 0 ? epoch : 1));
    client->epoch = epoch > 0 ? epoch : 1;
    snprintf(client->room_id, sizeof client->room_id, "%s", room_id);
    snprintf(client->role, sizeof client->role, "%s", role);
    strcpy(client->state, "connecting");
    if (send_request(client, "collab/start", params)) {
        folio_collab_client_close(client);
        return -1;
    }
    return 0;
}

int folio_collab_client_share(FolioCollabClient *client,
                              const char *doc_id,
                              const char *display_path,
                              const char *text)
{
    json_object *params = json_object_new_object();
    json_object_object_add(params, "docId", json_object_new_string(doc_id));
    json_object_object_add(params, "displayPath",
                           json_object_new_string(display_path));
    json_object_object_add(params, "text", json_object_new_string(text));
    return send_request(client, "collab/share", params);
}

int folio_collab_client_map(FolioCollabClient *client, const char *doc_id)
{
    json_object *params = json_object_new_object();
    json_object_object_add(params, "docId", json_object_new_string(doc_id));
    return send_request(client, "collab/map", params);
}

int folio_collab_client_local_edit(FolioCollabClient *client,
                                   const char *doc_id, const char *text)
{
    json_object *params = json_object_new_object();
    json_object_object_add(params, "docId", json_object_new_string(doc_id));
    json_object_object_add(params, "text", json_object_new_string(text));
    return send_request(client, "collab/local-edit", params);
}

int folio_collab_client_presence(FolioCollabClient *client,
                                 const char *doc_id, size_t cursor,
                                 size_t selection_start,
                                 size_t selection_end, bool typing)
{
    json_object *params = json_object_new_object();
    json_object_object_add(params, "docId", json_object_new_string(doc_id));
    json_object_object_add(params, "cursor",
                           json_object_new_int64((int64_t)cursor));
    json_object_object_add(params, "selectionStart",
                           json_object_new_int64((int64_t)selection_start));
    json_object_object_add(params, "selectionEnd",
                           json_object_new_int64((int64_t)selection_end));
    json_object_object_add(params, "typing",
                           json_object_new_boolean(typing));
    return send_request(client, "collab/presence", params);
}

int folio_collab_client_register_invite(FolioCollabClient *client,
                                        const char *role,
                                        const char *auth_token,
                                        long long expires_in_seconds,
                                        long long max_uses)
{
    json_object *params = json_object_new_object();
    json_object_object_add(params, "role", json_object_new_string(role));
    json_object_object_add(params, "authToken",
                           json_object_new_string(auth_token));
    json_object_object_add(params, "expiresInSeconds",
                           json_object_new_int64(expires_in_seconds));
    json_object_object_add(params, "maxUses",
                           json_object_new_int64(max_uses));
    return send_request(client, "collab/register-invite", params);
}

int folio_collab_client_revoke_peer(FolioCollabClient *client,
                                    const char *sender_id)
{
    json_object *params = json_object_new_object();
    json_object_object_add(params, "senderId",
                           json_object_new_string(sender_id));
    return send_request(client, "collab/revoke-peer", params);
}

int folio_collab_client_rotate_key(FolioCollabClient *client)
{
    return send_request(client, "collab/rotate-key",
                        json_object_new_object());
}

int folio_collab_client_delete_room(FolioCollabClient *client)
{
    return send_request(client, "collab/delete-room",
                        json_object_new_object());
}

int folio_collab_client_disconnect(FolioCollabClient *client)
{
    return send_request(client, "collab/disconnect",
                        json_object_new_object());
}

int folio_collab_client_reconnect(FolioCollabClient *client)
{
    return send_request(client, "collab/reconnect",
                        json_object_new_object());
}

static json_object *member(json_object *obj, const char *key)
{
    json_object *value = NULL;
    return obj && json_object_object_get_ex(obj, key, &value) ? value : NULL;
}

static const char *string_member(json_object *obj, const char *key)
{
    json_object *value = member(obj, key);
    return value && json_object_is_type(value, json_type_string)
               ? json_object_get_string(value)
               : NULL;
}

static void add_event(FolioCollabClient *client,
                      FolioCollabClientEventKind kind,
                      const char *doc_id, const char *path,
                      const char *text, const char *message)
{
    FolioCollabClientEvent *event;
    if (client->event_count >= FOLIO_COLLAB_CLIENT_MAX_EVENTS) {
        free(client->events[0].text);
        memmove(&client->events[0], &client->events[1],
                (client->event_count - 1) * sizeof *client->events);
        client->event_count--;
    }
    event = &client->events[client->event_count++];
    memset(event, 0, sizeof *event);
    event->kind = kind;
    if (doc_id) snprintf(event->doc_id, sizeof event->doc_id, "%s", doc_id);
    if (path) snprintf(event->display_path, sizeof event->display_path,
                       "%s", path);
    if (text) event->text = strdup(text);
    if (message) snprintf(event->message, sizeof event->message,
                          "%s", message);
}

static void handle_frame(FolioCollabClient *client, const char *json,
                         size_t len)
{
    FolioHelperEnvelope envelope;
    json_object *root, *params;
    if (folio_helper_validate_envelope(json, len, &envelope)) {
        snprintf(client->error, sizeof client->error,
                 "Collaboration helper returned malformed IPC");
        strcpy(client->state, "error");
        return;
    }
    root = json_tokener_parse(json);
    if (!root) return;
    params = member(root, "params");
    if (envelope.kind == FOLIO_HELPER_ERROR) {
        json_object *error = member(root, "error");
        const char *message = string_member(error, "message");
        snprintf(client->error, sizeof client->error, "%s",
                 message ? message : "Collaboration request failed");
        add_event(client, FOLIO_COLLAB_EVENT_ERROR, NULL, NULL, NULL,
                  client->error);
    } else if (envelope.kind == FOLIO_HELPER_NOTIFICATION && params) {
        if (!strcmp(envelope.method, "collab/status")) {
            const char *state = string_member(params, "state");
            const char *room = string_member(params, "roomId");
            const char *role = string_member(params, "role");
            const char *sender = string_member(params, "senderId");
            const char *error = string_member(params, "error");
            json_object *queued = member(params, "queued");
            json_object *epoch = member(params, "epoch");
            if (state) snprintf(client->state, sizeof client->state,
                                "%s", state);
            if (room) snprintf(client->room_id, sizeof client->room_id,
                               "%s", room);
            if (role) snprintf(client->role, sizeof client->role,
                               "%s", role);
            if (sender) snprintf(client->sender_id,
                                 sizeof client->sender_id, "%s", sender);
            if (queued) client->queued = json_object_get_int64(queued);
            if (epoch) client->epoch = json_object_get_int64(epoch);
            if (error) snprintf(client->error, sizeof client->error,
                                "%s", error);
            add_event(client, FOLIO_COLLAB_EVENT_STATUS, NULL, NULL,
                      NULL, client->state);
        } else if (!strcmp(envelope.method, "collab/peers")) {
            json_object *array = member(params, "peers");
            size_t i, count = array &&
                json_object_is_type(array, json_type_array)
                    ? json_object_array_length(array) : 0;
            client->peer_count = 0;
            for (i = 0; i < count &&
                        client->peer_count <
                            FOLIO_COLLAB_CLIENT_MAX_PEERS; i++) {
                json_object *item = json_object_array_get_idx(array, i);
                FolioCollabClientPeer *peer =
                    &client->peers[client->peer_count];
                const char *value;
                memset(peer, 0, sizeof *peer);
                value = string_member(item, "senderId");
                if (value) snprintf(peer->sender_id,
                                    sizeof peer->sender_id, "%s", value);
                value = string_member(item, "displayName");
                if (value) snprintf(peer->display_name,
                                    sizeof peer->display_name, "%s", value);
                value = string_member(item, "role");
                if (value) snprintf(peer->role, sizeof peer->role,
                                    "%s", value);
                value = string_member(item, "docId");
                if (value) snprintf(peer->doc_id, sizeof peer->doc_id,
                                    "%s", value);
                peer->cursor = (size_t)json_object_get_int64(
                    member(item, "cursor"));
                peer->selection_start = (size_t)json_object_get_int64(
                    member(item, "selectionStart"));
                peer->selection_end = (size_t)json_object_get_int64(
                    member(item, "selectionEnd"));
                peer->typing = json_object_get_boolean(
                    member(item, "typing"));
                client->peer_count++;
            }
        } else if (!strcmp(envelope.method, "collab/document")) {
            const char *doc_id = string_member(params, "docId");
            const char *path = string_member(params, "displayPath");
            size_t i;
            if (doc_id && path) {
                for (i = 0; i < client->document_count; i++) {
                    if (!strcmp(client->documents[i].doc_id, doc_id))
                        break;
                }
                if (i == client->document_count &&
                    client->document_count <
                        FOLIO_COLLAB_CLIENT_MAX_DOCS)
                    client->document_count++;
                if (i < FOLIO_COLLAB_CLIENT_MAX_DOCS) {
                    snprintf(client->documents[i].doc_id,
                             sizeof client->documents[i].doc_id,
                             "%s", doc_id);
                    snprintf(client->documents[i].display_path,
                             sizeof client->documents[i].display_path,
                             "%s", path);
                }
                add_event(client, FOLIO_COLLAB_EVENT_DOCUMENT,
                          doc_id, path, NULL, NULL);
            }
        } else if (!strcmp(envelope.method, "collab/remote-text")) {
            const char *doc_id = string_member(params, "docId");
            const char *text = string_member(params, "text");
            if (doc_id && text)
                add_event(client, FOLIO_COLLAB_EVENT_REMOTE_TEXT,
                          doc_id, NULL, text, NULL);
        } else if (!strcmp(envelope.method, "collab/key-rotated")) {
            const char *key = string_member(params, "roomKey");
            json_object *epoch = member(params, "epoch");
            if (epoch) client->epoch = json_object_get_int64(epoch);
            add_event(client, FOLIO_COLLAB_EVENT_KEY_ROTATED,
                      NULL, NULL, key, "Room key rotated");
        } else if (!strcmp(envelope.method, "collab/room-deleted")) {
            add_event(client, FOLIO_COLLAB_EVENT_ROOM_DELETED,
                      NULL, NULL, NULL, "Room deleted by owner");
        } else if (!strcmp(envelope.method, "collab/error")) {
            const char *message = string_member(params, "message");
            snprintf(client->error, sizeof client->error, "%s",
                     message ? message : "Collaboration error");
            add_event(client, FOLIO_COLLAB_EVENT_ERROR, NULL, NULL, NULL,
                      client->error);
        }
    }
    json_object_put(root);
}

void folio_collab_client_poll(FolioCollabClient *client)
{
    Impl *impl = client ? client->impl : NULL;
    char buffer[16384];
    if (!impl || impl->from_helper < 0) return;
    for (;;) {
        ssize_t n = read(impl->from_helper, buffer, sizeof buffer);
        char *frame;
        size_t frame_len;
        int rc;
        if (n == 0) {
            snprintf(client->error, sizeof client->error,
                     "Collaboration helper exited");
            strcpy(client->state, "error");
            client->active = false;
            return;
        }
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) return;
            if (errno == EINTR) continue;
            return;
        }
        if (folio_helper_parser_feed(&impl->parser, buffer, (size_t)n)) {
            snprintf(client->error, sizeof client->error,
                     "Collaboration helper returned malformed IPC");
            strcpy(client->state, "error");
            return;
        }
        while ((rc = folio_helper_parser_next(&impl->parser, &frame,
                                              &frame_len)) == 1) {
            handle_frame(client, frame, frame_len);
            free(frame);
        }
        if (rc < 0) return;
        if (n < (ssize_t)sizeof buffer) return;
    }
}

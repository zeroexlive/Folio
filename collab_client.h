#ifndef FOLIO_COLLAB_CLIENT_H
#define FOLIO_COLLAB_CLIENT_H

#include <stdbool.h>
#include <stddef.h>

#define FOLIO_COLLAB_CLIENT_MAX_PEERS 8
#define FOLIO_COLLAB_CLIENT_MAX_DOCS 10
#define FOLIO_COLLAB_CLIENT_MAX_EVENTS 32

typedef struct {
    char sender_id[33];
    char display_name[65];
    char role[16];
    char doc_id[129];
    size_t cursor;
    size_t selection_start;
    size_t selection_end;
    bool typing;
} FolioCollabClientPeer;

typedef struct {
    char doc_id[129];
    char display_path[512];
} FolioCollabClientDocument;

typedef enum {
    FOLIO_COLLAB_EVENT_STATUS = 1,
    FOLIO_COLLAB_EVENT_DOCUMENT,
    FOLIO_COLLAB_EVENT_REMOTE_TEXT,
    FOLIO_COLLAB_EVENT_ERROR,
    FOLIO_COLLAB_EVENT_KEY_ROTATED,
    FOLIO_COLLAB_EVENT_ROOM_DELETED
} FolioCollabClientEventKind;

typedef struct {
    FolioCollabClientEventKind kind;
    char doc_id[129];
    char display_path[512];
    char *text;
    char message[256];
} FolioCollabClientEvent;

typedef struct FolioCollabClient FolioCollabClient;

struct FolioCollabClient {
    void *impl;
    bool active;
    char state[32];
    char room_id[129];
    char role[16];
    char sender_id[33];
    long long queued;
    long long epoch;
    char error[256];
    FolioCollabClientPeer peers[FOLIO_COLLAB_CLIENT_MAX_PEERS];
    size_t peer_count;
    FolioCollabClientDocument documents[FOLIO_COLLAB_CLIENT_MAX_DOCS];
    size_t document_count;
    FolioCollabClientEvent events[FOLIO_COLLAB_CLIENT_MAX_EVENTS];
    size_t event_count;
};

int folio_collab_helper_path(char *out, size_t cap);
void folio_collab_client_init(FolioCollabClient *client);
void folio_collab_client_close(FolioCollabClient *client);
int folio_collab_client_start(FolioCollabClient *client,
                              const char *helper_path,
                              const char *relay_url,
                              const char *room_id,
                              const char *display_name,
                              const char *role,
                              const char *auth_token,
                              const char *room_key_base64,
                              long long epoch);
int folio_collab_client_share(FolioCollabClient *client,
                              const char *doc_id,
                              const char *display_path,
                              const char *text);
int folio_collab_client_map(FolioCollabClient *client, const char *doc_id);
int folio_collab_client_local_edit(FolioCollabClient *client,
                                   const char *doc_id, const char *text);
int folio_collab_client_presence(FolioCollabClient *client,
                                 const char *doc_id, size_t cursor,
                                 size_t selection_start,
                                 size_t selection_end, bool typing);
int folio_collab_client_register_invite(FolioCollabClient *client,
                                        const char *role,
                                        const char *auth_token,
                                        long long expires_in_seconds,
                                        long long max_uses);
int folio_collab_client_revoke_peer(FolioCollabClient *client,
                                    const char *sender_id);
int folio_collab_client_rotate_key(FolioCollabClient *client);
int folio_collab_client_delete_room(FolioCollabClient *client);
int folio_collab_client_disconnect(FolioCollabClient *client);
int folio_collab_client_reconnect(FolioCollabClient *client);
void folio_collab_client_poll(FolioCollabClient *client);
void folio_collab_client_clear_events(FolioCollabClient *client);

#endif

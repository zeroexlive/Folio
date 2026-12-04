#ifndef FOLIO_COLLAB_WIRE_H
#define FOLIO_COLLAB_WIRE_H

#include "collab_crdt.h"

#include <stdbool.h>
#include <stddef.h>

#define FOLIO_COLLAB_ID_CAP 129
#define FOLIO_COLLAB_MAX_PAYLOAD (768 * 1024)

bool folio_collab_id_valid(const char *id);
char *folio_collab_base64_encode(const unsigned char *data, size_t len);
int folio_collab_base64_decode(const char *text, unsigned char **out,
                               size_t *len_out);

char *folio_collab_batch_to_json(const char *doc_id,
                                 const FolioCollabBatch *batch);
int folio_collab_batch_from_json(const char *json, size_t len,
                                 char *doc_id, size_t doc_id_cap,
                                 FolioCollabBatch *batch);

typedef struct {
    char doc_id[FOLIO_COLLAB_ID_CAP];
    size_t cursor;
    size_t selection_start;
    size_t selection_end;
    bool typing;
} FolioCollabPresence;

char *folio_collab_presence_to_json(const FolioCollabPresence *presence);
int folio_collab_presence_from_json(const char *json, size_t len,
                                    FolioCollabPresence *presence);

#endif

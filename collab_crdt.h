#ifndef FOLIO_COLLAB_CRDT_H
#define FOLIO_COLLAB_CRDT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Bounded run-based RGA prototype for Phase 5.3.
 *
 * Each insert is a UTF-8 text run anchored after a byte offset in an earlier
 * run (or at the root). Children at the same anchor are ordered by operation
 * ID, so concurrent runs stay contiguous and every replica that has seen the
 * same operations renders the same text. Deletes tombstone byte ranges in a
 * run. Operations whose anchor/target has not arrived yet are retained as
 * pending and retried after later operations.
 *
 * This is deliberately behind a small API: Automerge remains the production
 * candidate if its Rust/CMake packaging and memory gates can be met. The
 * prototype caps below are product limits, not claims about CRDT capacity.
 */
#define FOLIO_COLLAB_ACTOR_CAP 33
#define FOLIO_COLLAB_MAX_TEXT (256 * 1024)
#define FOLIO_COLLAB_MAX_OP_TEXT (256 * 1024)
#define FOLIO_COLLAB_MAX_NODES 20000
#define FOLIO_COLLAB_MAX_OPS 100000
#define FOLIO_COLLAB_MAX_BATCH_OPS 4096

typedef enum {
    FOLIO_COLLAB_OP_INSERT = 1,
    FOLIO_COLLAB_OP_DELETE = 2
} FolioCollabOpKind;

typedef struct {
    FolioCollabOpKind kind;
    char actor[FOLIO_COLLAB_ACTOR_CAP];
    uint64_t counter;
    /* Insert anchor. parent_counter == 0 means the document root. */
    char parent_actor[FOLIO_COLLAB_ACTOR_CAP];
    uint64_t parent_counter;
    size_t parent_offset;
    /* Delete target. */
    char target_actor[FOLIO_COLLAB_ACTOR_CAP];
    uint64_t target_counter;
    size_t target_offset;
    size_t target_len;
    /* Insert text, owned by the operation. */
    char *text;
    size_t text_len;
} FolioCollabOp;

typedef struct {
    FolioCollabOp *ops;
    size_t count;
    size_t cap;
} FolioCollabBatch;

typedef struct {
    char actor[FOLIO_COLLAB_ACTOR_CAP];
    uint64_t counter;
} FolioCollabVersion;

typedef struct FolioCollabDoc FolioCollabDoc;

void folio_collab_batch_init(FolioCollabBatch *batch);
void folio_collab_batch_free(FolioCollabBatch *batch);
int folio_collab_batch_append(FolioCollabBatch *batch,
                              const FolioCollabOp *op);
bool folio_collab_actor_valid(const char *actor);
bool folio_collab_text_valid(const char *text, size_t len);

FolioCollabDoc *folio_collab_doc_new(const char *actor);
void folio_collab_doc_free(FolioCollabDoc *doc);
const char *folio_collab_doc_actor(const FolioCollabDoc *doc);
size_t folio_collab_doc_visible_len(FolioCollabDoc *doc);
size_t folio_collab_doc_node_count(const FolioCollabDoc *doc);
size_t folio_collab_doc_op_count(const FolioCollabDoc *doc);
size_t folio_collab_doc_pending_count(const FolioCollabDoc *doc);
char *folio_collab_doc_text(FolioCollabDoc *doc, size_t *len_out);

/* Generate and locally apply operations. Generated operations are appended
 * to batch (which the caller initializes) for transport. */
int folio_collab_doc_local_insert(FolioCollabDoc *doc, size_t offset,
                                  const char *text, size_t len,
                                  FolioCollabBatch *batch);
int folio_collab_doc_local_delete(FolioCollabDoc *doc, size_t start,
                                  size_t end, FolioCollabBatch *batch);

/* Apply a remote operation. Returns 0 when applied or already seen, 1 when
 * retained pending a missing anchor/target, and -1 when invalid. */
int folio_collab_doc_apply(FolioCollabDoc *doc, const FolioCollabOp *op,
                           bool *changed);
int folio_collab_doc_apply_batch(FolioCollabDoc *doc,
                                 const FolioCollabBatch *batch,
                                 bool *changed);

/* Version summary and anti-entropy source. The returned version array is
 * malloc-owned. ops_after appends retained operations whose counter is
 * greater than the supplied summary for their actor. */
int folio_collab_doc_versions(FolioCollabDoc *doc,
                              FolioCollabVersion **out, size_t *count);
int folio_collab_doc_ops_after(FolioCollabDoc *doc,
                               const FolioCollabVersion *versions,
                               size_t count, FolioCollabBatch *batch);

#endif

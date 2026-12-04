#include "collab_crdt.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char actor[FOLIO_COLLAB_ACTOR_CAP];
    uint64_t counter;
    char parent_actor[FOLIO_COLLAB_ACTOR_CAP];
    uint64_t parent_counter;
    size_t parent_offset;
    char *text;
    size_t len;
    unsigned char *deleted;
    long first_child;
    long next_sibling;
} Node;

typedef struct {
    char actor[FOLIO_COLLAB_ACTOR_CAP];
    uint64_t counter;
    long node_index; /* -1 for a seen delete operation */
    bool used;
} IdSlot;

struct FolioCollabDoc {
    char actor[FOLIO_COLLAB_ACTOR_CAP];
    uint64_t next_counter;
    Node *nodes;
    size_t node_count;
    size_t node_cap;
    long root_first_child;
    FolioCollabBatch log;
    FolioCollabBatch pending;
    IdSlot *ids;
    size_t id_cap;
    size_t id_count;
    size_t visible_len;
    bool visible_dirty;
};

static bool grow_array(void **ptr, size_t *cap, size_t need, size_t size)
{
    size_t next;
    void *tmp;
    if (*cap >= need) return true;
    next = *cap ? *cap : 16;
    while (next < need) {
        if (next > ((size_t)-1) / 2) return false;
        next *= 2;
    }
    if (size && next > ((size_t)-1) / size) return false;
    tmp = realloc(*ptr, next * size);
    if (!tmp) return false;
    *ptr = tmp;
    *cap = next;
    return true;
}

bool folio_collab_actor_valid(const char *actor)
{
    size_t i, len;
    if (!actor) return false;
    len = strlen(actor);
    if (len < 8 || len >= FOLIO_COLLAB_ACTOR_CAP) return false;
    for (i = 0; i < len; i++) {
        unsigned char c = (unsigned char)actor[i];
        if (!isxdigit(c) || (c >= 'A' && c <= 'F')) return false;
    }
    return true;
}

bool folio_collab_text_valid(const char *text, size_t len)
{
    size_t i = 0;
    if (!text && len) return false;
    if (len > FOLIO_COLLAB_MAX_TEXT) return false;
    while (i < len) {
        unsigned char c = (unsigned char)text[i];
        uint32_t cp;
        size_t extra, j;
        if (c == 0) return false;
        if (c < 0x80) { i++; continue; }
        if ((c & 0xe0) == 0xc0) { extra = 1; cp = c & 0x1f; }
        else if ((c & 0xf0) == 0xe0) { extra = 2; cp = c & 0x0f; }
        else if ((c & 0xf8) == 0xf0) { extra = 3; cp = c & 0x07; }
        else return false;
        if (i + extra >= len) return false;
        for (j = 1; j <= extra; j++) {
            unsigned char d = (unsigned char)text[i + j];
            if ((d & 0xc0) != 0x80) return false;
            cp = (cp << 6) | (d & 0x3f);
        }
        if ((extra == 1 && cp < 0x80) ||
            (extra == 2 && cp < 0x800) ||
            (extra == 3 && cp < 0x10000) ||
            cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff))
            return false;
        i += extra + 1;
    }
    return true;
}

static bool boundary_valid(const char *text, size_t len, size_t offset)
{
    if (offset > len) return false;
    if (offset == 0 || offset == len) return true;
    return ((unsigned char)text[offset] & 0xc0) != 0x80;
}

void folio_collab_batch_init(FolioCollabBatch *batch)
{
    if (batch) memset(batch, 0, sizeof *batch);
}

static void op_clear(FolioCollabOp *op)
{
    free(op->text);
    memset(op, 0, sizeof *op);
}

void folio_collab_batch_free(FolioCollabBatch *batch)
{
    size_t i;
    if (!batch) return;
    for (i = 0; i < batch->count; i++) op_clear(&batch->ops[i]);
    free(batch->ops);
    memset(batch, 0, sizeof *batch);
}

int folio_collab_batch_append(FolioCollabBatch *batch,
                              const FolioCollabOp *op)
{
    FolioCollabOp *dst;
    if (!batch || !op || batch->count >= FOLIO_COLLAB_MAX_OPS) return -1;
    if (!grow_array((void **)&batch->ops, &batch->cap, batch->count + 1,
                    sizeof *batch->ops))
        return -1;
    dst = &batch->ops[batch->count];
    *dst = *op;
    dst->text = NULL;
    if (op->text_len) {
        dst->text = malloc(op->text_len + 1);
        if (!dst->text) return -1;
        memcpy(dst->text, op->text, op->text_len);
        dst->text[op->text_len] = 0;
    }
    batch->count++;
    return 0;
}

static uint64_t id_hash(const char *actor, uint64_t counter)
{
    uint64_t h = 1469598103934665603ULL ^ counter;
    while (*actor) {
        h ^= (unsigned char)*actor++;
        h *= 1099511628211ULL;
    }
    h ^= h >> 33;
    h *= 0xff51afd7ed558ccdULL;
    h ^= h >> 33;
    return h;
}

static IdSlot *id_find(FolioCollabDoc *doc, const char *actor,
                       uint64_t counter, bool create)
{
    size_t mask, i;
    if (!doc->ids) {
        if (!create) return NULL;
        doc->id_cap = 64;
        doc->ids = calloc(doc->id_cap, sizeof *doc->ids);
        if (!doc->ids) { doc->id_cap = 0; return NULL; }
    }
    if (create && (doc->id_count + 1) * 10 >= doc->id_cap * 7) {
        IdSlot *old = doc->ids;
        size_t old_cap = doc->id_cap, j;
        doc->id_cap *= 2;
        doc->ids = calloc(doc->id_cap, sizeof *doc->ids);
        if (!doc->ids) { doc->ids = old; doc->id_cap = old_cap; return NULL; }
        doc->id_count = 0;
        for (j = 0; j < old_cap; j++) if (old[j].used) {
            IdSlot *slot = id_find(doc, old[j].actor, old[j].counter, true);
            if (slot) *slot = old[j];
        }
        free(old);
    }
    mask = doc->id_cap - 1;
    i = (size_t)id_hash(actor, counter) & mask;
    while (doc->ids[i].used) {
        if (doc->ids[i].counter == counter &&
            !strcmp(doc->ids[i].actor, actor))
            return &doc->ids[i];
        i = (i + 1) & mask;
    }
    if (!create) return NULL;
    strcpy(doc->ids[i].actor, actor);
    doc->ids[i].counter = counter;
    doc->ids[i].node_index = -1;
    doc->ids[i].used = true;
    doc->id_count++;
    return &doc->ids[i];
}

static long node_find(FolioCollabDoc *doc, const char *actor,
                      uint64_t counter)
{
    IdSlot *slot = id_find(doc, actor, counter, false);
    return slot ? slot->node_index : -1;
}

FolioCollabDoc *folio_collab_doc_new(const char *actor)
{
    FolioCollabDoc *doc;
    if (!folio_collab_actor_valid(actor)) return NULL;
    doc = calloc(1, sizeof *doc);
    if (!doc) return NULL;
    strcpy(doc->actor, actor);
    doc->next_counter = 1;
    doc->root_first_child = -1;
    doc->visible_dirty = true;
    folio_collab_batch_init(&doc->log);
    folio_collab_batch_init(&doc->pending);
    return doc;
}

void folio_collab_doc_free(FolioCollabDoc *doc)
{
    size_t i;
    if (!doc) return;
    for (i = 0; i < doc->node_count; i++) {
        free(doc->nodes[i].text);
        free(doc->nodes[i].deleted);
    }
    free(doc->nodes);
    free(doc->ids);
    folio_collab_batch_free(&doc->log);
    folio_collab_batch_free(&doc->pending);
    free(doc);
}

const char *folio_collab_doc_actor(const FolioCollabDoc *doc)
{
    return doc ? doc->actor : "";
}
size_t folio_collab_doc_node_count(const FolioCollabDoc *doc)
{
    return doc ? doc->node_count : 0;
}
size_t folio_collab_doc_op_count(const FolioCollabDoc *doc)
{
    return doc ? doc->log.count : 0;
}
size_t folio_collab_doc_pending_count(const FolioCollabDoc *doc)
{
    return doc ? doc->pending.count : 0;
}

typedef struct {
    long node;
    size_t start;
    size_t len;
    size_t visible_start;
} Segment;

typedef struct {
    long node;       /* -1 root */
    long child;
    size_t pos;
} Frame;

static int collect_segments(FolioCollabDoc *doc, Segment **out,
                            size_t *count_out, size_t *visible_out)
{
    Segment *segments = NULL;
    size_t count = 0, cap = 0, visible = 0;
    Frame *stack = NULL;
    size_t stack_count = 0, stack_cap = 0;
    *out = NULL;
    *count_out = 0;
    if (!grow_array((void **)&stack, &stack_cap, 1, sizeof *stack))
        return -1;
    stack[stack_count++] = (Frame){-1, doc->root_first_child, 0};
    while (stack_count) {
        Frame *frame = &stack[stack_count - 1];
        Node *node = frame->node >= 0 ? &doc->nodes[frame->node] : NULL;
        size_t node_len = node ? node->len : 0;
        if (frame->child >= 0) {
            Node *child = &doc->nodes[frame->child];
            if (child->parent_offset > frame->pos) {
                size_t end = child->parent_offset;
                size_t i = frame->pos;
                frame->pos = end;
                while (i < end) {
                    size_t j;
                    if (node->deleted[i]) { i++; continue; }
                    j = i;
                    while (j < end && !node->deleted[j]) j++;
                    if (!grow_array((void **)&segments, &cap, count + 1,
                                    sizeof *segments)) {
                        free(segments); free(stack); return -1;
                    }
                    segments[count++] = (Segment){frame->node, i, j - i,
                                                  visible};
                    visible += j - i;
                    i = j;
                }
                continue;
            }
            if (child->parent_offset == frame->pos) {
                long child_index = frame->child;
                frame->child = child->next_sibling;
                if (!grow_array((void **)&stack, &stack_cap,
                                stack_count + 1, sizeof *stack)) {
                    free(segments); free(stack); return -1;
                }
                stack[stack_count++] = (Frame){
                    child_index, doc->nodes[child_index].first_child, 0};
                continue;
            }
            /* Children are sorted by anchor offset; this is defensive. */
            frame->child = child->next_sibling;
            continue;
        }
        if (frame->pos < node_len) {
            size_t i = frame->pos;
            frame->pos = node_len;
            while (i < node_len) {
                size_t j;
                if (node->deleted[i]) { i++; continue; }
                j = i;
                while (j < node_len && !node->deleted[j]) j++;
                if (!grow_array((void **)&segments, &cap, count + 1,
                                sizeof *segments)) {
                    free(segments); free(stack); return -1;
                }
                segments[count++] = (Segment){frame->node, i, j - i,
                                              visible};
                visible += j - i;
                i = j;
            }
            continue;
        }
        stack_count--;
    }
    free(stack);
    *out = segments;
    *count_out = count;
    if (visible_out) *visible_out = visible;
    return 0;
}

size_t folio_collab_doc_visible_len(FolioCollabDoc *doc)
{
    Segment *segments;
    size_t count, visible;
    if (!doc) return 0;
    if (!doc->visible_dirty) return doc->visible_len;
    if (collect_segments(doc, &segments, &count, &visible)) return 0;
    free(segments);
    doc->visible_len = visible;
    doc->visible_dirty = false;
    return visible;
}

char *folio_collab_doc_text(FolioCollabDoc *doc, size_t *len_out)
{
    Segment *segments;
    size_t count, visible, i, pos = 0;
    char *text;
    if (!doc) return NULL;
    if (collect_segments(doc, &segments, &count, &visible)) return NULL;
    text = malloc(visible + 1);
    if (!text) { free(segments); return NULL; }
    for (i = 0; i < count; i++) {
        Node *node = &doc->nodes[segments[i].node];
        memcpy(text + pos, node->text + segments[i].start, segments[i].len);
        pos += segments[i].len;
    }
    text[visible] = 0;
    free(segments);
    doc->visible_len = visible;
    doc->visible_dirty = false;
    if (len_out) *len_out = visible;
    return text;
}

static int id_order(const char *a_actor, uint64_t a_counter,
                    const char *b_actor, uint64_t b_counter)
{
    int cmp = strcmp(a_actor, b_actor);
    if (cmp) return cmp;
    if (a_counter < b_counter) return -1;
    if (a_counter > b_counter) return 1;
    return 0;
}

static void link_child(FolioCollabDoc *doc, long parent, long child_index)
{
    Node *child = &doc->nodes[child_index];
    long *head = parent >= 0 ? &doc->nodes[parent].first_child
                             : &doc->root_first_child;
    long *link = head;
    while (*link >= 0) {
        Node *other = &doc->nodes[*link];
        if (other->parent_offset > child->parent_offset) break;
        if (other->parent_offset == child->parent_offset &&
            id_order(other->actor, other->counter,
                     child->actor, child->counter) < 0)
            break;
        link = &other->next_sibling;
    }
    child->next_sibling = *link;
    *link = child_index;
}

static bool op_valid_shape(const FolioCollabOp *op)
{
    if (!op || !folio_collab_actor_valid(op->actor) || !op->counter)
        return false;
    if (op->kind == FOLIO_COLLAB_OP_INSERT) {
        if (!op->text || !op->text_len ||
            op->text_len > FOLIO_COLLAB_MAX_OP_TEXT ||
            !folio_collab_text_valid(op->text, op->text_len))
            return false;
        if (op->parent_counter) {
            if (!folio_collab_actor_valid(op->parent_actor) ||
                op->parent_offset > FOLIO_COLLAB_MAX_TEXT)
                return false;
        } else if (op->parent_offset != 0) return false;
        return true;
    }
    if (op->kind == FOLIO_COLLAB_OP_DELETE) {
        return folio_collab_actor_valid(op->target_actor) &&
               op->target_counter && op->target_len &&
               op->target_offset <= FOLIO_COLLAB_MAX_TEXT &&
               op->target_len <= FOLIO_COLLAB_MAX_TEXT &&
               op->target_offset + op->target_len <=
                   FOLIO_COLLAB_MAX_TEXT;
    }
    return false;
}

static int apply_now(FolioCollabDoc *doc, const FolioCollabOp *op,
                     bool *changed)
{
    IdSlot *slot;
    if (changed) *changed = false;
    if (id_find(doc, op->actor, op->counter, false)) return 0;
    if (doc->log.count >= FOLIO_COLLAB_MAX_OPS) return -1;
    if (op->kind == FOLIO_COLLAB_OP_INSERT) {
        long parent = -1;
        Node *node;
        size_t index;
        if (doc->node_count >= FOLIO_COLLAB_MAX_NODES) return -1;
        if (folio_collab_doc_visible_len(doc) + op->text_len >
            FOLIO_COLLAB_MAX_TEXT)
            return -1;
        if (op->parent_counter) {
            parent = node_find(doc, op->parent_actor, op->parent_counter);
            if (parent < 0) return 1;
            if (op->parent_offset > doc->nodes[parent].len ||
                !boundary_valid(doc->nodes[parent].text,
                                doc->nodes[parent].len,
                                op->parent_offset))
                return -1;
        }
        if (!grow_array((void **)&doc->nodes, &doc->node_cap,
                        doc->node_count + 1, sizeof *doc->nodes))
            return -1;
        index = doc->node_count;
        node = &doc->nodes[index];
        memset(node, 0, sizeof *node);
        strcpy(node->actor, op->actor);
        node->counter = op->counter;
        strcpy(node->parent_actor, op->parent_actor);
        node->parent_counter = op->parent_counter;
        node->parent_offset = op->parent_offset;
        node->len = op->text_len;
        node->text = malloc(op->text_len + 1);
        node->deleted = calloc(op->text_len, 1);
        node->first_child = -1;
        node->next_sibling = -1;
        if (!node->text || !node->deleted) {
            free(node->text); free(node->deleted);
            memset(node, 0, sizeof *node);
            return -1;
        }
        memcpy(node->text, op->text, op->text_len);
        node->text[op->text_len] = 0;
        doc->node_count++;
        slot = id_find(doc, op->actor, op->counter, true);
        if (!slot) return -1;
        slot->node_index = (long)index;
        link_child(doc, parent, (long)index);
    } else {
        long target = node_find(doc, op->target_actor, op->target_counter);
        Node *node;
        size_t i;
        if (target < 0) return 1;
        node = &doc->nodes[target];
        if (op->target_offset + op->target_len > node->len ||
            !boundary_valid(node->text, node->len, op->target_offset) ||
            !boundary_valid(node->text, node->len,
                            op->target_offset + op->target_len))
            return -1;
        slot = id_find(doc, op->actor, op->counter, true);
        if (!slot) return -1;
        slot->node_index = -1;
        for (i = 0; i < op->target_len; i++) {
            size_t at = op->target_offset + i;
            if (!node->deleted[at]) {
                node->deleted[at] = 1;
                if (changed) *changed = true;
            }
        }
        if (op->kind == FOLIO_COLLAB_OP_DELETE && changed && !*changed) {
            /* A duplicate-range delete is still a new operation, but does
             * not change visible text. */
        }
    }
    if (folio_collab_batch_append(&doc->log, op)) return -1;
    if (op->kind == FOLIO_COLLAB_OP_INSERT && changed) *changed = true;
    doc->visible_dirty = true;
    if (!strcmp(op->actor, doc->actor) &&
        op->counter >= doc->next_counter)
        doc->next_counter = op->counter + 1;
    return 0;
}

static int retry_pending(FolioCollabDoc *doc, bool *changed)
{
    bool progress = true;
    while (progress && doc->pending.count) {
        size_t i = 0;
        progress = false;
        while (i < doc->pending.count) {
            bool op_changed = false;
            int rc = apply_now(doc, &doc->pending.ops[i], &op_changed);
            if (rc == 1) { i++; continue; }
            if (rc < 0) return -1;
            if (op_changed && changed) *changed = true;
            op_clear(&doc->pending.ops[i]);
            memmove(&doc->pending.ops[i], &doc->pending.ops[i + 1],
                    (doc->pending.count - i - 1) *
                        sizeof *doc->pending.ops);
            doc->pending.count--;
            progress = true;
        }
    }
    return 0;
}

int folio_collab_doc_apply(FolioCollabDoc *doc, const FolioCollabOp *op,
                           bool *changed)
{
    int rc;
    if (changed) *changed = false;
    if (!doc || !op_valid_shape(op)) return -1;
    if (id_find(doc, op->actor, op->counter, false)) return 0;
    rc = apply_now(doc, op, changed);
    if (rc == 1) {
        size_t i;
        for (i = 0; i < doc->pending.count; i++) {
            if (doc->pending.ops[i].counter == op->counter &&
                !strcmp(doc->pending.ops[i].actor, op->actor))
                return 1;
        }
        if (doc->pending.count >= FOLIO_COLLAB_MAX_OPS ||
            folio_collab_batch_append(&doc->pending, op))
            return -1;
        return 1;
    }
    if (rc == 0 && retry_pending(doc, changed)) return -1;
    return rc;
}

int folio_collab_doc_apply_batch(FolioCollabDoc *doc,
                                 const FolioCollabBatch *batch,
                                 bool *changed)
{
    size_t i;
    if (changed) *changed = false;
    if (!doc || !batch || batch->count > FOLIO_COLLAB_MAX_BATCH_OPS)
        return -1;
    for (i = 0; i < batch->count; i++) {
        bool op_changed = false;
        int rc = folio_collab_doc_apply(doc, &batch->ops[i], &op_changed);
        if (rc < 0) return -1;
        if (op_changed && changed) *changed = true;
    }
    return 0;
}

int folio_collab_doc_local_insert(FolioCollabDoc *doc, size_t offset,
                                  const char *text, size_t len,
                                  FolioCollabBatch *batch)
{
    Segment *segments;
    size_t count, visible, i;
    FolioCollabOp op;
    char *current;
    int rc;
    if (!doc || !batch || !len || len > FOLIO_COLLAB_MAX_OP_TEXT ||
        !folio_collab_text_valid(text, len))
        return -1;
    current = folio_collab_doc_text(doc, &visible);
    if (!current || offset > visible ||
        !boundary_valid(current, visible, offset) ||
        visible + len > FOLIO_COLLAB_MAX_TEXT) {
        free(current);
        return -1;
    }
    free(current);
    if (collect_segments(doc, &segments, &count, &visible)) return -1;
    memset(&op, 0, sizeof op);
    op.kind = FOLIO_COLLAB_OP_INSERT;
    strcpy(op.actor, doc->actor);
    op.counter = doc->next_counter;
    op.text = (char *)text;
    op.text_len = len;
    if (offset) {
        bool found = false;
        for (i = 0; i < count; i++) {
            size_t seg_end = segments[i].visible_start + segments[i].len;
            if (offset > segments[i].visible_start && offset <= seg_end) {
                Node *node = &doc->nodes[segments[i].node];
                strcpy(op.parent_actor, node->actor);
                op.parent_counter = node->counter;
                op.parent_offset = segments[i].start +
                    (offset - segments[i].visible_start);
                found = true;
                break;
            }
        }
        if (!found) { free(segments); return -1; }
    }
    free(segments);
    rc = folio_collab_doc_apply(doc, &op, NULL);
    if (rc) return -1;
    return folio_collab_batch_append(batch, &op);
}

int folio_collab_doc_local_delete(FolioCollabDoc *doc, size_t start,
                                  size_t end, FolioCollabBatch *batch)
{
    Segment *segments;
    size_t count, visible, i;
    char *current;
    if (!doc || !batch || start >= end) return -1;
    current = folio_collab_doc_text(doc, &visible);
    if (!current || end > visible ||
        !boundary_valid(current, visible, start) ||
        !boundary_valid(current, visible, end)) {
        free(current);
        return -1;
    }
    free(current);
    if (collect_segments(doc, &segments, &count, &visible)) return -1;
    for (i = 0; i < count; i++) {
        size_t seg_start = segments[i].visible_start;
        size_t seg_end = seg_start + segments[i].len;
        size_t lo = start > seg_start ? start : seg_start;
        size_t hi = end < seg_end ? end : seg_end;
        FolioCollabOp op;
        Node *node;
        if (lo >= hi) continue;
        node = &doc->nodes[segments[i].node];
        memset(&op, 0, sizeof op);
        op.kind = FOLIO_COLLAB_OP_DELETE;
        strcpy(op.actor, doc->actor);
        op.counter = doc->next_counter;
        strcpy(op.target_actor, node->actor);
        op.target_counter = node->counter;
        op.target_offset = segments[i].start + (lo - seg_start);
        op.target_len = hi - lo;
        if (folio_collab_doc_apply(doc, &op, NULL) ||
            folio_collab_batch_append(batch, &op)) {
            free(segments);
            return -1;
        }
    }
    free(segments);
    return 0;
}

int folio_collab_doc_versions(FolioCollabDoc *doc,
                              FolioCollabVersion **out, size_t *count)
{
    FolioCollabVersion *versions = NULL;
    size_t n = 0, cap = 0, i;
    if (!doc || !out || !count) return -1;
    *out = NULL;
    *count = 0;
    for (i = 0; i < doc->log.count; i++) {
        FolioCollabOp *op = &doc->log.ops[i];
        size_t j;
        for (j = 0; j < n; j++) {
            if (!strcmp(versions[j].actor, op->actor)) {
                if (op->counter > versions[j].counter)
                    versions[j].counter = op->counter;
                break;
            }
        }
        if (j == n) {
            if (!grow_array((void **)&versions, &cap, n + 1,
                            sizeof *versions)) {
                free(versions);
                return -1;
            }
            strcpy(versions[n].actor, op->actor);
            versions[n].counter = op->counter;
            n++;
        }
    }
    *out = versions;
    *count = n;
    return 0;
}

int folio_collab_doc_ops_after(FolioCollabDoc *doc,
                               const FolioCollabVersion *versions,
                               size_t count, FolioCollabBatch *batch)
{
    size_t i;
    if (!doc || !batch || (count && !versions) || count > 64) return -1;
    for (i = 0; i < count; i++) {
        if (!folio_collab_actor_valid(versions[i].actor)) return -1;
    }
    for (i = 0; i < doc->log.count; i++) {
        FolioCollabOp *op = &doc->log.ops[i];
        uint64_t known = 0;
        size_t j;
        for (j = 0; j < count; j++) {
            if (!strcmp(versions[j].actor, op->actor)) {
                known = versions[j].counter;
                break;
            }
        }
        if (op->counter > known &&
            folio_collab_batch_append(batch, op))
            return -1;
    }
    return 0;
}

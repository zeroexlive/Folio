#ifndef FOLIO_EXPLORER_FS_H
#define FOLIO_EXPLORER_FS_H

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    FOLIO_FS_CREATE_FILE = 0,
    FOLIO_FS_CREATE_FOLDER = 1,
    FOLIO_FS_RENAME = 2,
    FOLIO_FS_DUPLICATE = 3,
    FOLIO_FS_DELETE = 4
} FolioFsAction;

/*
 * Resolve target to a canonical path and reject a final-component symlink.
 * Returns 0 on success and -1 with errno set on failure.
 */
int folio_fs_canonical_target(const char *target, char *out, size_t cap);

/* True when path is dir itself or is lexically below dir. */
bool folio_fs_path_is_within(const char *path, const char *dir);

/*
 * Execute one Explorer filesystem operation.
 *
 * Create operations use target itself when it is a folder and its parent
 * when it is a file. Rename and duplicate always use the target's parent.
 * Existing destinations are never overwritten. After canonicalization the
 * parent directory is opened component-by-component with O_NOFOLLOW and all
 * operations are dirfd-relative, so swapping a parent component for a
 * symlink cannot redirect the operation. On success, destination (when
 * non-NULL) receives the created/renamed/duplicated path; for delete it
 * receives the deleted canonical path.
 */
int folio_fs_execute(FolioFsAction action, const char *target, const char *name,
                     char *destination, size_t destination_cap);

#endif

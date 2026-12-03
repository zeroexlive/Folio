#ifndef FOLIO_SESSION_STORE_H
#define FOLIO_SESSION_STORE_H

#include <stdbool.h>
#include <stddef.h>

#define FOLIO_SESSION_MAX_DOCS 16
#define FOLIO_SESSION_PATH_CAP 1024
#define FOLIO_SESSION_NAME_CAP 128
#define FOLIO_SESSION_TEXT_CAP (1024 * 1024)

typedef struct {
    int id;
    int mode;
    int cursor;
    bool dirty;
    bool untitled;
    bool has_stamp;
    long long stamp_dev;
    long long stamp_ino;
    long long stamp_size;
    long long stamp_mtime_sec;
    long long stamp_mtime_nsec;
    char path[FOLIO_SESSION_PATH_CAP];
    char name[FOLIO_SESSION_NAME_CAP];
    /* Owned by the session after load. During save, borrowed from caller.
     * Required for dirty and untitled documents; may be empty. */
    char *text;
} FolioSessionDoc;

typedef struct {
    char root[FOLIO_SESSION_PATH_CAP];
    int active_id;
    int count;
    FolioSessionDoc docs[FOLIO_SESSION_MAX_DOCS];
} FolioSession;

/*
 * Save a versioned FOLIO2 session. Dirty and untitled document text is
 * written first to content-addressed files in recovery_dir, then the session
 * file is atomically replaced, then unreferenced recovery files are removed.
 * The recovery directory is created/chmodded 0700 and session/recovery files
 * are written 0600.
 */
int folio_session_save(const char *session_path, const char *recovery_dir,
                       const FolioSession *session);

/*
 * Load a FOLIO2 session, or a legacy FOLIO1 session for migration.
 * On success, out owns each doc.text and must be released with
 * folio_session_free(). On failure, out is zeroed.
 */
int folio_session_load(const char *session_path, const char *recovery_dir,
                       FolioSession *out);

void folio_session_free(FolioSession *session);

#endif

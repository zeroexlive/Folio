#define _POSIX_C_SOURCE 200809L

#include "../session_store.h"
#include "../core.h"

#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void join(char *out, size_t cap, const char *dir, const char *name)
{
    int written = snprintf(out, cap, "%s/%s", dir, name);
    assert(written >= 0 && (size_t)written < cap);
}

static int recovery_file_count(const char *dir)
{
    DIR *handle = opendir(dir);
    struct dirent *entry;
    int count = 0;
    assert(handle != NULL);
    while ((entry = readdir(handle)) != NULL) {
        if (strncmp(entry->d_name, "recovery-", 9) == 0)
            count++;
    }
    closedir(handle);
    return count;
}

int main(void)
{
    char dir_template[] = "/tmp/folio-session-test-XXXXXX";
    char *dir = mkdtemp(dir_template);
    char session_path[FOLIO_SESSION_PATH_CAP];
    char recovery_dir[FOLIO_SESSION_PATH_CAP];
    char file_path[FOLIO_SESSION_PATH_CAP];
    char clean_path[FOLIO_SESSION_PATH_CAP];
    FolioSession session;
    FolioSession loaded;
    struct stat st;

    assert(dir != NULL);
    join(session_path, sizeof session_path, dir, "data/folio/session");
    join(recovery_dir, sizeof recovery_dir, dir, "data/folio/recovery");
    join(file_path, sizeof file_path, dir, "dirty.c");
    join(clean_path, sizeof clean_path, dir, "clean.c");
    assert(atomic_save(file_path, "saved\n") == 0);
    assert(atomic_save(clean_path, "clean\n") == 0);
    assert(stat(file_path, &st) == 0);

    memset(&session, 0, sizeof session);
    snprintf(session.root, sizeof session.root, "%s", dir);
    session.active_id = 30;
    session.count = 3;

    session.docs[0].id = 10;
    session.docs[0].mode = 1;
    session.docs[0].cursor = 5;
    session.docs[0].dirty = true;
    session.docs[0].untitled = true;
    snprintf(session.docs[0].name, sizeof session.docs[0].name,
             "Untitled-10.c");
    session.docs[0].text = "untitled\ntext with é\n";

    session.docs[1].id = 20;
    session.docs[1].mode = 1;
    session.docs[1].cursor = 2;
    snprintf(session.docs[1].path, sizeof session.docs[1].path, "%s",
             clean_path);
    snprintf(session.docs[1].name, sizeof session.docs[1].name, "clean.c");

    session.docs[2].id = 30;
    session.docs[2].mode = 3;
    session.docs[2].cursor = 7;
    session.docs[2].dirty = true;
    session.docs[2].has_stamp = true;
    session.docs[2].stamp_dev = (long long)st.st_dev;
    session.docs[2].stamp_ino = (long long)st.st_ino;
    session.docs[2].stamp_size = (long long)st.st_size;
    session.docs[2].stamp_mtime_sec = (long long)st.st_mtim.tv_sec;
    session.docs[2].stamp_mtime_nsec = (long long)st.st_mtim.tv_nsec;
    snprintf(session.docs[2].path, sizeof session.docs[2].path, "%s",
             file_path);
    snprintf(session.docs[2].name, sizeof session.docs[2].name, "dirty.c");
    session.docs[2].text = "dirty buffer\nnot saved\n";

    assert(folio_session_save(session_path, recovery_dir, &session) == 0);
    assert(stat(recovery_dir, &st) == 0);
    assert((st.st_mode & 0777) == 0700);
    assert(stat(session_path, &st) == 0);
    assert((st.st_mode & 0777) == 0600);
    assert(recovery_file_count(recovery_dir) == 2);

    assert(folio_session_load(session_path, recovery_dir, &loaded) == 0);
    assert(strcmp(loaded.root, dir) == 0);
    assert(loaded.active_id == 30);
    assert(loaded.count == 3);
    assert(loaded.docs[0].untitled && loaded.docs[0].dirty);
    assert(loaded.docs[0].cursor == 5);
    assert(strcmp(loaded.docs[0].text, "untitled\ntext with é\n") == 0);
    assert(!loaded.docs[1].dirty && loaded.docs[1].text == NULL);
    assert(loaded.docs[2].dirty && loaded.docs[2].mode == 3);
    assert(loaded.docs[2].cursor == 7);
    assert(strcmp(loaded.docs[2].text, "dirty buffer\nnot saved\n") == 0);
    folio_session_free(&loaded);

    /* Saving a clean session removes stale recovery files. */
    session.count = 1;
    session.active_id = 20;
    session.docs[0] = session.docs[1];
    assert(folio_session_save(session_path, recovery_dir, &session) == 0);
    assert(recovery_file_count(recovery_dir) == 0);
    assert(folio_session_load(session_path, recovery_dir, &loaded) == 0);
    assert(loaded.count == 1 && loaded.active_id == 20);
    folio_session_free(&loaded);

    /* Legacy FOLIO1 sessions migrate with stable IDs and active tab. */
    {
        char legacy[PATH_MAX * 3];
        snprintf(legacy, sizeof legacy, "FOLIO1\n%s\n1\n%s\n%s\n", dir,
                 clean_path, file_path);
        assert(atomic_save(session_path, legacy) == 0);
        assert(folio_session_load(session_path, recovery_dir, &loaded) == 0);
        assert(loaded.count == 2);
        assert(loaded.active_id == 2);
        assert(strcmp(loaded.docs[1].path, file_path) == 0);
        folio_session_free(&loaded);
    }

    /* Corrupt recovery references must not escape the recovery directory. */
    {
        char corrupt[PATH_MAX * 2];
        snprintf(corrupt, sizeof corrupt,
                 "FOLIO2\nroot %zu\n%s\nactive 1\ncount 1\n"
                 "doc 1 1 0 1 1 0 0 0 0 0 0 0 12 17\n"
                 "\nUntitled-1.c\n../recovery-x.txt\n",
                 strlen(dir), dir);
        assert(atomic_save(session_path, corrupt) == 0);
        errno = 0;
        assert(folio_session_load(session_path, recovery_dir, &loaded) != 0);
        assert(errno == EINVAL);
        assert(loaded.count == 0);
    }

    /* Missing recovery text is an error, not a silently empty buffer. */
    memset(&session, 0, sizeof session);
    snprintf(session.root, sizeof session.root, "%s", dir);
    session.active_id = 1;
    session.count = 1;
    session.docs[0].id = 1;
    session.docs[0].dirty = true;
    session.docs[0].untitled = true;
    snprintf(session.docs[0].name, sizeof session.docs[0].name,
             "Untitled-1.c");
    session.docs[0].text = "recover me";
    assert(folio_session_save(session_path, recovery_dir, &session) == 0);
    assert(recovery_file_count(recovery_dir) == 1);
    {
        DIR *handle = opendir(recovery_dir);
        struct dirent *entry;
        char path[PATH_MAX];
        assert(handle != NULL);
        while ((entry = readdir(handle)) != NULL) {
            if (strncmp(entry->d_name, "recovery-", 9) == 0) {
                join(path, sizeof path, recovery_dir, entry->d_name);
                assert(unlink(path) == 0);
            }
        }
        closedir(handle);
    }
    errno = 0;
    assert(folio_session_load(session_path, recovery_dir, &loaded) != 0);
    assert(errno == ENOENT);

    unlink(session_path);
    rmdir(recovery_dir);
    {
        char path[PATH_MAX];
        join(path, sizeof path, dir, "data/folio");
        rmdir(path);
        join(path, sizeof path, dir, "data");
        rmdir(path);
    }
    unlink(file_path);
    unlink(clean_path);
    rmdir(dir);
    puts("Session store tests passed");
    return 0;
}

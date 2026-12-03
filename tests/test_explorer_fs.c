#define _POSIX_C_SOURCE 200809L

#include "../explorer_fs.h"

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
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

static void write_file(const char *path, const char *text, mode_t mode)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, mode);
    assert(fd >= 0);
    assert(write(fd, text, strlen(text)) == (ssize_t)strlen(text));
    assert(fchmod(fd, mode) == 0);
    assert(close(fd) == 0);
}

static void assert_contents(const char *path, const char *expected)
{
    char buffer[128] = {0};
    int fd = open(path, O_RDONLY);
    ssize_t count;
    assert(fd >= 0);
    count = read(fd, buffer, sizeof buffer - 1);
    assert(count == (ssize_t)strlen(expected));
    assert(strcmp(buffer, expected) == 0);
    assert(close(fd) == 0);
}

int main(void)
{
    char dir_template[] = "/tmp/folio-explorer-fs-XXXXXX";
    char *dir = mkdtemp(dir_template);
    char a[PATH_MAX], b[PATH_MAX], c[PATH_MAX], sub[PATH_MAX], link_path[PATH_MAX];
    char destination[PATH_MAX];
    struct stat st;

    assert(dir != NULL);
    join(a, sizeof a, dir, "a.c");
    join(b, sizeof b, dir, "b.c");
    join(c, sizeof c, dir, "c.c");
    join(sub, sizeof sub, dir, "sub");
    join(link_path, sizeof link_path, dir, "link.c");

    assert(folio_fs_path_is_within(a, dir));
    assert(folio_fs_path_is_within(dir, dir));
    assert(!folio_fs_path_is_within("/tmp/folio-explorer-fs-other/a.c", dir));
    assert(folio_fs_path_is_within("/tmp/a.c", "/"));

    assert(folio_fs_execute(FOLIO_FS_CREATE_FILE, dir, "a.c",
                            destination, sizeof destination) == 0);
    assert(strcmp(destination, a) == 0);
    write_file(a, "hello", 0640);

    errno = 0;
    assert(folio_fs_execute(FOLIO_FS_CREATE_FILE, dir, "a.c", NULL, 0) != 0);
    assert(errno == EEXIST);

    assert(folio_fs_execute(FOLIO_FS_DUPLICATE, a, "b.c",
                            destination, sizeof destination) == 0);
    assert(strcmp(destination, b) == 0);
    assert_contents(b, "hello");
    assert(stat(b, &st) == 0);
    assert((st.st_mode & 0777) == 0640);

    errno = 0;
    assert(folio_fs_execute(FOLIO_FS_RENAME, b, "a.c", NULL, 0) != 0);
    assert(errno == EEXIST);
    assert(access(a, F_OK) == 0);
    assert(access(b, F_OK) == 0);

    assert(folio_fs_execute(FOLIO_FS_RENAME, b, "c.c",
                            destination, sizeof destination) == 0);
    assert(strcmp(destination, c) == 0);
    assert(access(c, F_OK) == 0);
    assert(access(b, F_OK) != 0);

    assert(folio_fs_execute(FOLIO_FS_CREATE_FOLDER, dir, "sub",
                            destination, sizeof destination) == 0);
    assert(strcmp(destination, sub) == 0);

    errno = 0;
    assert(folio_fs_execute(FOLIO_FS_CREATE_FILE, dir, "../bad", NULL, 0) != 0);
    assert(errno == EINVAL);
    errno = 0;
    assert(folio_fs_execute(FOLIO_FS_CREATE_FILE, dir, "bad\nname", NULL, 0) != 0);
    assert(errno == EINVAL);

    assert(symlink(a, link_path) == 0);
    errno = 0;
    assert(folio_fs_execute(FOLIO_FS_DELETE, link_path, NULL, NULL, 0) != 0);
    assert(errno == EINVAL);
    assert(lstat(link_path, &st) == 0);
    assert(unlink(link_path) == 0);

    errno = 0;
    assert(folio_fs_execute(FOLIO_FS_DUPLICATE, sub, "sub-copy", NULL, 0) != 0);
    assert(errno == EISDIR);

    /* A symlinked parent that exists before selection is canonicalized;
     * operations then anchor to the real directory with a dirfd. */
    join(b, sizeof b, dir, "linkdir");
    assert(symlink(dir, b) == 0);
    join(c, sizeof c, b, "sub");
    assert(folio_fs_execute(FOLIO_FS_CREATE_FILE, c, "via-link.c",
                            destination, sizeof destination) == 0);
    join(b, sizeof b, sub, "via-link.c");
    assert(strcmp(destination, b) == 0);
    assert(access(b, F_OK) == 0);
    assert(folio_fs_execute(FOLIO_FS_RENAME, b, "renamed.c",
                            destination, sizeof destination) == 0);
    join(b, sizeof b, sub, "renamed.c");
    assert(strcmp(destination, b) == 0);
    assert(folio_fs_execute(FOLIO_FS_DELETE, b, NULL, NULL, 0) == 0);
    join(b, sizeof b, dir, "linkdir");
    assert(unlink(b) == 0);
    join(c, sizeof c, dir, "c.c");

    join(b, sizeof b, sub, "child.c");
    write_file(b, "child", 0600);
    errno = 0;
    assert(folio_fs_execute(FOLIO_FS_DELETE, sub, NULL, NULL, 0) != 0);
    assert(errno == ENOTEMPTY || errno == EEXIST);
    assert(folio_fs_execute(FOLIO_FS_DELETE, b, NULL, NULL, 0) == 0);
    assert(folio_fs_execute(FOLIO_FS_DELETE, sub, NULL, NULL, 0) == 0);
    assert(folio_fs_execute(FOLIO_FS_DELETE, c, NULL, NULL, 0) == 0);
    assert(folio_fs_execute(FOLIO_FS_DELETE, a, NULL, NULL, 0) == 0);
    assert(rmdir(dir) == 0);

    puts("Explorer filesystem tests passed");
    return 0;
}

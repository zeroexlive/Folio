#define _POSIX_C_SOURCE 200809L
#define _GNU_SOURCE 1

#include "explorer_fs.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#ifndef RENAME_NOREPLACE
#define RENAME_NOREPLACE (1U << 0)
#endif

static int copy_path(char *out, size_t cap, const char *path)
{
    size_t length = strlen(path);
    if (!out || cap == 0 || length >= cap) {
        errno = ENAMETOOLONG;
        return -1;
    }
    memcpy(out, path, length + 1);
    return 0;
}

int folio_fs_canonical_target(const char *target, char *out, size_t cap)
{
    struct stat st;
    char *resolved;

    if (!target || !*target || lstat(target, &st) != 0)
        return -1;
    if (S_ISLNK(st.st_mode) || (!S_ISREG(st.st_mode) && !S_ISDIR(st.st_mode))) {
        errno = EINVAL;
        return -1;
    }
    resolved = realpath(target, NULL);
    if (!resolved)
        return -1;
    if (copy_path(out, cap, resolved) != 0) {
        int saved = errno;
        free(resolved);
        errno = saved;
        return -1;
    }
    free(resolved);
    return 0;
}

bool folio_fs_path_is_within(const char *path, const char *dir)
{
    size_t length;

    if (!path || !dir || !*dir)
        return false;
    length = strlen(dir);
    if (strcmp(path, dir) == 0)
        return true;
    if (length == 1 && dir[0] == '/')
        return path[0] == '/';
    return strncmp(path, dir, length) == 0 && path[length] == '/';
}

static int valid_name(const char *name)
{
    const unsigned char *p;

    if (!name || !*name || strcmp(name, ".") == 0 || strcmp(name, "..") == 0) {
        errno = EINVAL;
        return -1;
    }
    for (p = (const unsigned char *)name; *p; p++) {
        if (*p == '/' || *p == '\n' || *p == '\r') {
            errno = EINVAL;
            return -1;
        }
    }
    return 0;
}

static int parent_path(const char *path, char *out, size_t cap)
{
    const char *slash = strrchr(path, '/');
    size_t length;

    if (!slash) {
        errno = EINVAL;
        return -1;
    }
    length = slash == path ? 1 : (size_t)(slash - path);
    if (length >= cap) {
        errno = ENAMETOOLONG;
        return -1;
    }
    memcpy(out, path, length);
    out[length] = '\0';
    return 0;
}

static int join_path(const char *parent, const char *name, char *out, size_t cap)
{
    int written;

    if (strcmp(parent, "/") == 0)
        written = snprintf(out, cap, "/%s", name);
    else
        written = snprintf(out, cap, "%s/%s", parent, name);
    if (written < 0 || (size_t)written >= cap) {
        errno = ENAMETOOLONG;
        return -1;
    }
    return 0;
}

static int rename_no_replace_at(int dir_fd, const char *source,
                                const char *destination)
{
#ifdef SYS_renameat2
    if (syscall(SYS_renameat2, dir_fd, source, dir_fd, destination,
                RENAME_NOREPLACE) == 0)
        return 0;
    if (errno != ENOSYS && errno != EINVAL)
        return -1;
#endif
    /* Fallback for kernels/filesystems without renameat2. This preserves the
     * no-overwrite behavior in normal operation, although it is not atomic
     * against a concurrent creator. It remains anchored to dir_fd. */
    {
        struct stat st;
        if (fstatat(dir_fd, destination, &st, AT_SYMLINK_NOFOLLOW) == 0) {
            errno = EEXIST;
            return -1;
        }
        if (errno != ENOENT)
            return -1;
    }
    return renameat(dir_fd, source, dir_fd, destination);
}

/*
 * Open a canonical absolute directory one component at a time with
 * O_NOFOLLOW. Canonicalization has already resolved any symlinks that
 * existed when the user selected the target; if a component is swapped for
 * a symlink afterwards, this fails instead of redirecting the operation.
 * The returned dirfd anchors all subsequent relative operations, so later
 * pathname swaps cannot redirect them either.
 */
static int open_canonical_dir(const char *path)
{
    char copy[PATH_MAX];
    char *save = NULL;
    char *component;
    int fd;

    if (copy_path(copy, sizeof copy, path) != 0)
        return -1;
    fd = open("/", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0)
        return -1;
    for (component = strtok_r(copy, "/", &save); component;
         component = strtok_r(NULL, "/", &save)) {
        int next;
        if (strcmp(component, ".") == 0 || strcmp(component, "..") == 0) {
            close(fd);
            errno = EINVAL;
            return -1;
        }
        next = openat(fd, component,
                      O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (next < 0) {
            int saved = errno;
            close(fd);
            errno = saved;
            return -1;
        }
        close(fd);
        fd = next;
    }
    return fd;
}

static int duplicate_file_at(int dir_fd, const char *source,
                             const char *destination)
{
    struct stat st;
    char buffer[8192];
    int in = -1;
    int out = -1;
    int saved = 0;

    in = openat(dir_fd, source, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (in < 0)
        return -1;
    if (fstat(in, &st) != 0 || !S_ISREG(st.st_mode)) {
        saved = errno ? errno : EINVAL;
        close(in);
        errno = saved;
        return -1;
    }

    out = openat(dir_fd, destination,
                 O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0666);
    if (out < 0) {
        saved = errno;
        close(in);
        errno = saved;
        return -1;
    }

    if (fchmod(out, st.st_mode & 0777) != 0)
        saved = errno;

    while (!saved) {
        ssize_t count = read(in, buffer, sizeof buffer);
        ssize_t offset = 0;
        if (count == 0)
            break;
        if (count < 0) {
            if (errno == EINTR)
                continue;
            saved = errno;
            break;
        }
        while (offset < count) {
            ssize_t written = write(out, buffer + offset, (size_t)(count - offset));
            if (written < 0 && errno == EINTR)
                continue;
            if (written <= 0) {
                saved = errno ? errno : EIO;
                break;
            }
            offset += written;
        }
    }

    if (!saved) {
        struct timespec times[2];
        times[0] = st.st_atim;
        times[1] = st.st_mtim;
        (void)futimens(out, times);
    }
    if (!saved && fsync(out) != 0)
        saved = errno;
    if (close(in) != 0 && !saved)
        saved = errno;
    if (close(out) != 0 && !saved)
        saved = errno;

    if (saved) {
        unlinkat(dir_fd, destination, 0);
        errno = saved;
        return -1;
    }
    return 0;
}

int folio_fs_execute(FolioFsAction action, const char *target, const char *name,
                     char *destination, size_t destination_cap)
{
    char source[PATH_MAX];
    char parent[PATH_MAX];
    char dest[PATH_MAX];
    char basename[PATH_MAX];
    struct stat st;
    bool folder;
    bool is_root;
    int parent_fd = -1;
    int operation_fd = -1;
    int result = -1;
    int saved = 0;

    if (action < FOLIO_FS_CREATE_FILE || action > FOLIO_FS_DELETE) {
        errno = EINVAL;
        return -1;
    }
    if (folio_fs_canonical_target(target, source, sizeof source) != 0)
        return -1;
    is_root = strcmp(source, "/") == 0;
    if (is_root) {
        if (action != FOLIO_FS_CREATE_FILE &&
            action != FOLIO_FS_CREATE_FOLDER) {
            errno = EINVAL;
            return -1;
        }
        if (copy_path(parent, sizeof parent, "/") != 0)
            return -1;
        basename[0] = '\0';
        folder = true;
    } else {
        const char *slash = strrchr(source, '/');
        if (!slash || copy_path(basename, sizeof basename, slash + 1) != 0 ||
            parent_path(source, parent, sizeof parent) != 0)
            return -1;
    }

    parent_fd = open_canonical_dir(parent);
    if (parent_fd < 0)
        return -1;

    if (!is_root) {
        if (fstatat(parent_fd, basename, &st, AT_SYMLINK_NOFOLLOW) != 0)
            goto done;
        if (S_ISLNK(st.st_mode) ||
            (!S_ISREG(st.st_mode) && !S_ISDIR(st.st_mode))) {
            errno = EINVAL;
            goto done;
        }
        folder = S_ISDIR(st.st_mode);
    }

    if (action == FOLIO_FS_DELETE) {
        if (destination && strlen(source) >= destination_cap) {
            errno = ENAMETOOLONG;
            goto done;
        }
        result = unlinkat(parent_fd, basename, folder ? AT_REMOVEDIR : 0);
        if (result == 0 && destination)
            result = copy_path(destination, destination_cap, source);
        goto done;
    }

    if (valid_name(name) != 0)
        goto done;

    if ((action == FOLIO_FS_CREATE_FILE ||
         action == FOLIO_FS_CREATE_FOLDER) && folder) {
        if (is_root) {
            operation_fd = dup(parent_fd);
        } else {
            operation_fd = openat(parent_fd, basename,
                                  O_RDONLY | O_DIRECTORY | O_NOFOLLOW |
                                      O_CLOEXEC);
        }
        if (operation_fd < 0)
            goto done;
        if (join_path(source, name, dest, sizeof dest) != 0)
            goto done;
    } else {
        operation_fd = dup(parent_fd);
        if (operation_fd < 0)
            goto done;
        if (join_path(parent, name, dest, sizeof dest) != 0)
            goto done;
    }
    if (destination && strlen(dest) >= destination_cap) {
        errno = ENAMETOOLONG;
        goto done;
    }

    switch (action) {
    case FOLIO_FS_CREATE_FILE: {
        int fd = openat(operation_fd, name,
                        O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC,
                        0666);
        if (fd < 0)
            goto done;
        if (close(fd) != 0) {
            saved = errno;
            unlinkat(operation_fd, name, 0);
            errno = saved;
            goto done;
        }
        result = 0;
        break;
    }
    case FOLIO_FS_CREATE_FOLDER:
        result = mkdirat(operation_fd, name, 0755);
        break;
    case FOLIO_FS_RENAME:
        result = rename_no_replace_at(operation_fd, basename, name);
        break;
    case FOLIO_FS_DUPLICATE:
        if (folder) {
            errno = EISDIR;
            goto done;
        }
        result = duplicate_file_at(operation_fd, basename, name);
        break;
    case FOLIO_FS_DELETE:
        errno = EINVAL;
        goto done;
    }

    if (result == 0 && destination)
        result = copy_path(destination, destination_cap, dest);

done:
    saved = errno;
    if (operation_fd >= 0)
        close(operation_fd);
    if (parent_fd >= 0)
        close(parent_fd);
    if (result != 0)
        errno = saved ? saved : EIO;
    return result;
}

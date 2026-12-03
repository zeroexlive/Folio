#define _POSIX_C_SOURCE 200809L
#include "core.h"
#include <sys/stat.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int read_text_stamp(const char *path, char *buf, size_t cap,
                    struct stat *stamp)
{
    struct stat st;
    size_t length = 0;
    int fd;

    if (!path || !buf || cap == 0) {
        errno = EINVAL;
        return -1;
    }
    fd = open(path, O_RDONLY | O_NONBLOCK);
    if (fd < 0)
        return -1;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        int saved = errno ? errno : EINVAL;
        close(fd);
        errno = saved;
        return -1;
    }
    while (length < cap) {
        ssize_t count = read(fd, buf + length, cap - length);
        if (count < 0 && errno == EINTR)
            continue;
        if (count < 0) {
            int saved = errno;
            close(fd);
            errno = saved;
            return -1;
        }
        if (count == 0)
            break;
        length += (size_t)count;
    }
    if (close(fd) != 0)
        return -1;
    if (length == cap || memchr(buf, '\0', length)) {
        errno = EFBIG;
        return -1;
    }
    buf[length] = '\0';
    if (stamp)
        *stamp = st;
    return 0;
}

int read_text(const char *path, char *buf, size_t cap)
{
    return read_text_stamp(path, buf, cap, NULL);
}

static void fsync_parent(const char *path)
{
    const char *slash = strrchr(path, '/');
    char *parent;
    size_t length;
    int fd;

    if (!slash)
        parent = strdup(".");
    else if (slash == path)
        parent = strdup("/");
    else {
        length = (size_t)(slash - path);
        parent = malloc(length + 1);
        if (parent) {
            memcpy(parent, path, length);
            parent[length] = '\0';
        }
    }
    if (!parent)
        return;
    fd = open(parent, O_RDONLY);
    if (fd >= 0) {
        (void)fsync(fd);
        close(fd);
    }
    free(parent);
}

static int atomic_save_internal(const char *path, const char *text,
                                mode_t mode_override, bool use_mode_override,
                                struct stat *stamp)
{
    struct stat existing;
    struct stat replacement;
    size_t path_length;
    size_t left;
    char *tmp;
    int exists;
    int fd;
    int saved = 0;

    if (!path || !text) {
        errno = EINVAL;
        return -1;
    }
    exists = lstat(path, &existing) == 0;
    if (exists && !S_ISREG(existing.st_mode)) {
        errno = EINVAL;
        return -1;
    }
    if (!exists && errno != ENOENT)
        return -1;

    path_length = strlen(path);
    tmp = malloc(path_length + 20);
    if (!tmp)
        return -1;
    sprintf(tmp, "%s.folio.XXXXXX", path);
    fd = mkstemp(tmp);
    if (fd < 0) {
        saved = errno;
        free(tmp);
        errno = saved;
        return -1;
    }

    if ((use_mode_override || exists) &&
        fchmod(fd, use_mode_override ? mode_override
                                     : (existing.st_mode & 07777)) != 0)
        saved = errno;
    left = strlen(text);
    while (!saved && left > 0) {
        ssize_t written = write(fd, text, left);
        if (written < 0 && errno == EINTR)
            continue;
        if (written <= 0) {
            saved = errno ? errno : EIO;
            break;
        }
        text += written;
        left -= (size_t)written;
    }
    if (!saved && fsync(fd) != 0)
        saved = errno;
    if (!saved && fstat(fd, &replacement) != 0)
        saved = errno;
    if (close(fd) != 0 && !saved)
        saved = errno;
    if (!saved && rename(tmp, path) != 0)
        saved = errno;
    if (saved) {
        unlink(tmp);
    } else {
        fsync_parent(path);
        if (stamp)
            *stamp = replacement;
    }
    free(tmp);
    if (saved) {
        errno = saved;
        return -1;
    }
    return 0;
}

int atomic_save_stamp(const char *path, const char *text, struct stat *stamp)
{
    return atomic_save_internal(path, text, 0, false, stamp);
}

int atomic_save_mode(const char *path, const char *text, mode_t mode,
                     struct stat *stamp)
{
    return atomic_save_internal(path, text, mode, true, stamp);
}

int atomic_save(const char *path, const char *text)
{
    return atomic_save_stamp(path, text, NULL);
}

int job_start(Job*j,const char*cwd,char*const argv[]){if(j->pid>0){errno=EBUSY;return -1;}int p[2];if(pipe(p))return -1;int flags=fcntl(p[0],F_GETFL);if(flags<0||fcntl(p[0],F_SETFL,flags|O_NONBLOCK)<0){close(p[0]);close(p[1]);return -1;}pid_t pid=fork();if(pid<0){close(p[0]);close(p[1]);return -1;}if(!pid){setpgid(0,0);close(p[0]);dup2(p[1],1);dup2(p[1],2);close(p[1]);int null=open("/dev/null",O_RDONLY);if(null>=0){dup2(null,0);close(null);}if(chdir(cwd)){perror("chdir");_exit(126);}execvp(argv[0],argv);perror(argv[0]);_exit(127);}setpgid(pid,pid);close(p[1]);j->pid=pid;j->fd=p[0];j->len=0;j->output[0]=0;j->exit_code=-1;return 0;}
static void job_drain(Job *j)
{
    char buffer[4096];
    for (;;) {
        ssize_t count = read(j->fd, buffer, sizeof buffer);
        size_t available;
        size_t copy;
        if (count < 0 && errno == EINTR)
            continue;
        if (count <= 0)
            break;
        available = OUTPUT_CAP - 1 - j->len;
        copy = (size_t)count < available ? (size_t)count : available;
        for (size_t i = 0; i < copy; i++)
            j->output[j->len + i] = buffer[i] ? buffer[i] : '?';
        j->len += copy;
        j->output[j->len] = '\0';
        if ((size_t)count > copy)
            break;
    }
}

void job_poll(Job *j)
{
    int status;
    pid_t result;

    if (!j || j->pid <= 0)
        return;
    job_drain(j);
    result = waitpid(j->pid, &status, WNOHANG);
    if (result == j->pid) {
        job_drain(j);
        j->exit_code = WIFEXITED(status) ? WEXITSTATUS(status)
                                          : 128 + WTERMSIG(status);
        close(j->fd);
        j->pid = 0;
        j->fd = -1;
    }
}

void job_stop(Job *j)
{
    int status;
    pid_t result;

    if (!j || j->pid <= 0)
        return;
    kill(-j->pid, SIGKILL);
    do {
        result = waitpid(j->pid, &status, 0);
    } while (result < 0 && errno == EINTR);
    job_drain(j);
    if (result == j->pid)
        j->exit_code = WIFEXITED(status) ? WEXITSTATUS(status)
                                          : 128 + WTERMSIG(status);
    close(j->fd);
    j->pid = 0;
    j->fd = -1;
}

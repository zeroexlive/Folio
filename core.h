#ifndef FOLIO_CORE_H
#define FOLIO_CORE_H

#include <stdbool.h>
#include <stddef.h>
#include <sys/stat.h>
#include <sys/types.h>

#define OUTPUT_CAP 131072

typedef struct {
    pid_t pid;
    int fd;
    int exit_code;
    size_t len;
    char output[OUTPUT_CAP];
} Job;

/* Atomically replace a regular file, preserving its permission bits.
 * Symlinks and special files are rejected. When stamp is non-NULL, it
 * receives the fstat of the replacement file before it is renamed. */
int atomic_save(const char *path, const char *text);
int atomic_save_stamp(const char *path, const char *text, struct stat *stamp);
/* Atomically replace a file with an explicit permission mode. */
int atomic_save_mode(const char *path, const char *text, mode_t mode,
                     struct stat *stamp);

/* Read a regular text file. When stamp is non-NULL, it receives the fstat
 * of the exact descriptor that was read. */
int read_text(const char *path, char *buf, size_t cap);
int read_text_stamp(const char *path, char *buf, size_t cap, struct stat *stamp);

int job_start(Job *j, const char *cwd, char *const argv[]);
void job_poll(Job *j);
/* Kill the job's process group, reap its leader, and close its pipe. */
void job_stop(Job *j);

#endif

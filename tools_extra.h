#ifndef FOLIO_EXTRA_H
#define FOLIO_EXTRA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PREVIEW_CAP (128 * 1024)
#define PREVIEW_DEFAULT_DEADLINE_MS 5000ULL
#define PREVIEW_DEFAULT_BYTE_BUDGET (64ULL * 1024 * 1024)
#define PREVIEW_CANCELLED (-2)

/*
 * Cooperative preview control. The UI/worker sets cancelled; preview
 * functions also stop at deadline_ms (monotonic milliseconds, 0 = none)
 * and, for archive skipping, after byte_budget decompressed bytes.
 */
typedef struct {
    volatile int cancelled;
    unsigned long long deadline_ms;
    unsigned long long byte_budget;
} PreviewControl;

void preview_control_init(PreviewControl *control);
void preview_control_cancel(PreviewControl *control);
bool preview_control_stopped(const PreviewControl *control);

/* All viewers are read-only and bounded. */
int preview_hex(const char *path, char *out, size_t cap);
int preview_sqlite(const char *path, char *out, size_t cap);
int preview_archive(const char *path, char *out, size_t cap);
int preview_json(const char *path, char *out, size_t cap);
int preview_disk(const char *path, char *out, size_t cap);

int preview_hex_controlled(const char *path, char *out, size_t cap,
                           PreviewControl *control);
int preview_sqlite_controlled(const char *path, char *out, size_t cap,
                              PreviewControl *control);
int preview_archive_controlled(const char *path, char *out, size_t cap,
                               PreviewControl *control);
int preview_json_controlled(const char *path, char *out, size_t cap,
                            PreviewControl *control);
int preview_disk_controlled(const char *path, char *out, size_t cap,
                            PreviewControl *control);

#endif

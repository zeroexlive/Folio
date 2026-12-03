#include "preview_worker.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void *worker(void *value)
{
    PreviewWorker *p = value;
    char *buffer = malloc(PREVIEW_CAP);
    int rc = -1;

    if (buffer) {
        switch (p->kind) {
        case 0:
            rc = preview_hex_controlled(p->path, buffer, PREVIEW_CAP,
                                        &p->control);
            break;
        case 1:
            rc = preview_sqlite_controlled(p->path, buffer, PREVIEW_CAP,
                                           &p->control);
            break;
        case 2:
            rc = preview_archive_controlled(p->path, buffer, PREVIEW_CAP,
                                            &p->control);
            break;
        case 3:
            rc = preview_json_controlled(p->path, buffer, PREVIEW_CAP,
                                         &p->control);
            break;
        default:
            rc = preview_disk_controlled(p->path, buffer, PREVIEW_CAP,
                                         &p->control);
            break;
        }
    }

    pthread_mutex_lock(&p->lock);
    p->rc = rc;
    if (rc == 0)
        memcpy(p->result, buffer, strlen(buffer) + 1);
    else if (rc == PREVIEW_CANCELLED)
        strcpy(p->result, "Preview cancelled or budget exceeded.");
    else
        strcpy(p->result, "Cannot read this file or unsupported format.");
    p->running = 0;
    pthread_mutex_unlock(&p->lock);
    free(buffer);
    return NULL;
}

int pv_init(PreviewWorker *p)
{
    memset(p, 0, sizeof *p);
    preview_control_init(&p->control);
    return pthread_mutex_init(&p->lock, NULL);
}

int pv_start(PreviewWorker *p, int kind, const char *path)
{
    int busy;

    if (kind < 0 || kind > 4 || strlen(path) >= sizeof p->path)
        return -1;
    pthread_mutex_lock(&p->lock);
    busy = p->running;
    pthread_mutex_unlock(&p->lock);
    if (busy)
        return -1;
    if (p->joinable) {
        pthread_join(p->thread, NULL);
        p->joinable = 0;
    }
    p->kind = kind;
    strcpy(p->path, path);
    preview_control_init(&p->control);
    pthread_mutex_lock(&p->lock);
    p->running = 1;
    p->result[0] = 0;
    pthread_mutex_unlock(&p->lock);
    if (pthread_create(&p->thread, NULL, worker, p)) {
        pthread_mutex_lock(&p->lock);
        p->running = 0;
        pthread_mutex_unlock(&p->lock);
        return -1;
    }
    p->joinable = 1;
    return 0;
}

int pv_result(PreviewWorker *p, char *out, size_t cap)
{
    int busy;

    pthread_mutex_lock(&p->lock);
    busy = p->running;
    if (!busy && cap)
        snprintf(out, cap, "%s", p->result);
    pthread_mutex_unlock(&p->lock);
    return busy ? 0 : 1;
}

void pv_cancel(PreviewWorker *p)
{
    preview_control_cancel(&p->control);
}

void pv_destroy(PreviewWorker *p)
{
    pv_cancel(p);
    if (p->joinable)
        pthread_join(p->thread, NULL);
    pthread_mutex_destroy(&p->lock);
}

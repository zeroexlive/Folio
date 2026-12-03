#ifndef FOLIO_PREVIEW_WORKER_H
#define FOLIO_PREVIEW_WORKER_H

#include <pthread.h>
#include "tools_extra.h"

typedef struct {
    pthread_t thread;
    pthread_mutex_t lock;
    int running;
    int joinable;
    int rc;
    int kind;
    PreviewControl control;
    char path[4096];
    char result[PREVIEW_CAP];
} PreviewWorker;

int pv_init(PreviewWorker *p);
int pv_start(PreviewWorker *p, int kind, const char *path);
int pv_result(PreviewWorker *p, char *out, size_t cap);
void pv_cancel(PreviewWorker *p);
void pv_destroy(PreviewWorker *p);

#endif

#ifndef FOLIO_WORKSPACE_H
#define FOLIO_WORKSPACE_H
#include <stddef.h>
#include <pthread.h>
#define WS_LIMIT 300
#define WS_PATH 1024
typedef struct {char path[WS_PATH], text[256]; unsigned line;} WsHit;
typedef struct {pthread_mutex_t lock; pthread_t thread; int running, started, cancel, truncated, case_sensitive; size_t count; char root[WS_PATH], query[128]; WsHit hits[WS_LIMIT];} WsSearch;
int ws_init(WsSearch *s);
int ws_start(WsSearch *s,const char *root,const char *query,int case_sensitive);
void ws_cancel(WsSearch *s);
size_t ws_snapshot(WsSearch *s,WsHit *out,size_t cap,int *running,int *truncated);
void ws_destroy(WsSearch *s);
#endif

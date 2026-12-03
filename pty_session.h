#ifndef FOLIO_PTY_SESSION_H
#define FOLIO_PTY_SESSION_H
#include <stddef.h>
#include <sys/types.h>
#define PTY_PENDING 65536
typedef struct {pid_t pid;int fd,exit_code,rows,cols;size_t pending,offset;char output[PTY_PENDING];} PtySession;
typedef void (*PtyRead)(const char*,size_t,void*);
int pty_start(PtySession *p,const char*cwd,const char*shell,int rows,int cols);
int pty_queue(PtySession*p,const char*bytes,size_t n);
int pty_resize(PtySession*p,int rows,int cols);
void pty_poll(PtySession*p,PtyRead read_cb,void*user);
void pty_close(PtySession*p);
#endif

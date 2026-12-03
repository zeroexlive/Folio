#define _POSIX_C_SOURCE 200809L
#include "pty_session.h"
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include <time.h>
static char out[8192];static size_t used;
static void read_cb(const char*b,size_t n,void*u){(void)u;if(n>sizeof out-1-used)n=sizeof out-1-used;memcpy(out+used,b,n);used+=n;out[used]=0;}
int main(void){PtySession p={0};assert(!pty_start(&p,"/tmp","/bin/sh",24,80));assert(!pty_resize(&p,30,91));const char*cmd="printf 'FOLIO-PTY-OK\\n'; stty size; exit 7\n";assert(!pty_queue(&p,cmd,strlen(cmd)));struct timespec t={0,10000000};for(int i=0;i<500&&p.pid;i++){pty_poll(&p,read_cb,NULL);nanosleep(&t,NULL);}assert(!p.pid&&p.exit_code==7);assert(strstr(out,"FOLIO-PTY-OK")&&strstr(out,"30 91"));pty_close(&p);puts("PTY shell input, output, resize and exit status passed");return 0;}

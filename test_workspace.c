#define _POSIX_C_SOURCE 200809L
#include "workspace.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <time.h>
int main(void){char dir[]="/tmp/folio-ws-XXXXXX";assert(mkdtemp(dir));char path[1024];snprintf(path,sizeof path,"%s/test.c",dir);FILE*f=fopen(path,"w");assert(f);fputs("Hello\nhello world\nother\n",f);fclose(f);WsSearch s;assert(!ws_init(&s));assert(!ws_start(&s,dir,"hello",0));WsHit h[4];int run,cut;size_t n;do{struct timespec t={0,1000000};nanosleep(&t,NULL);n=ws_snapshot(&s,h,4,&run,&cut);}while(run);assert(n==2&&!cut&&h[0].line==1&&h[1].line==2);assert(!ws_start(&s,dir,"hello",1));do{struct timespec t={0,1000000};nanosleep(&t,NULL);n=ws_snapshot(&s,h,4,&run,&cut);}while(run);assert(n==1&&h[0].line==2);ws_destroy(&s);unlink(path);rmdir(dir);puts("workspace search passed");}

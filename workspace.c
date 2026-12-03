#define _XOPEN_SOURCE 700
#include "workspace.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include <sys/stat.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
static int stopped(WsSearch*s){pthread_mutex_lock(&s->lock);int v=s->cancel||s->truncated;pthread_mutex_unlock(&s->lock);return v;}
static int match(const char *p,const char*q,int cs){size_t n=strlen(q);for(;*p;p++)if(!(cs?strncmp(p,q,n):strncasecmp(p,q,n)))return 1;return 0;}
static void scan_file(WsSearch*s,const char*p){int fd=open(p,O_RDONLY|O_NONBLOCK|O_NOFOLLOW);if(fd<0)return;struct stat st;if(fstat(fd,&st)||!S_ISREG(st.st_mode)||st.st_size>2*1024*1024){close(fd);return;}FILE*f=fdopen(fd,"r");if(!f){close(fd);return;}char sample[4096];size_t n=fread(sample,1,sizeof sample,f);if(memchr(sample,0,n)){fclose(f);return;}rewind(f);char*line=NULL;size_t cap=0;unsigned num=0;while(getline(&line,&cap,f)>=0&&!stopped(s)){num++;if(!match(line,s->query,s->case_sensitive))continue;pthread_mutex_lock(&s->lock);if(s->count==WS_LIMIT)s->truncated=1;else{WsHit*h=&s->hits[s->count++];snprintf(h->path,sizeof h->path,"%s",p);snprintf(h->text,sizeof h->text,"%s",line);h->text[strcspn(h->text,"\r\n")]=0;h->line=num;}pthread_mutex_unlock(&s->lock);}free(line);fclose(f);}
static void walk(WsSearch*s,const char*p,unsigned depth){if(depth>32||stopped(s))return;DIR*d=opendir(p);if(!d)return;struct dirent*e;while(!stopped(s)&&(e=readdir(d))){if(!strcmp(e->d_name,".")||!strcmp(e->d_name,"..")||!strcmp(e->d_name,".git")||!strcmp(e->d_name,"node_modules")||!strcmp(e->d_name,"build")||!strcmp(e->d_name,"_deps"))continue;char path[WS_PATH];int n=snprintf(path,sizeof path,"%s/%s",p,e->d_name);if(n<0||n>=(int)sizeof path)continue;struct stat st;if(lstat(path,&st))continue;if(S_ISDIR(st.st_mode))walk(s,path,depth+1);else if(S_ISREG(st.st_mode))scan_file(s,path);}closedir(d);}
static void *worker(void*p){WsSearch*s=p;walk(s,s->root,0);pthread_mutex_lock(&s->lock);s->running=0;pthread_mutex_unlock(&s->lock);return NULL;}
int ws_init(WsSearch*s){memset(s,0,sizeof *s);return pthread_mutex_init(&s->lock,NULL);}
void ws_cancel(WsSearch*s){pthread_mutex_lock(&s->lock);s->cancel=1;pthread_mutex_unlock(&s->lock);}
int ws_start(WsSearch*s,const char*r,const char*q,int cs){if(!*q||strlen(r)>=sizeof s->root||strlen(q)>=sizeof s->query)return -1;pthread_mutex_lock(&s->lock);if(s->running){pthread_mutex_unlock(&s->lock);return -1;}pthread_mutex_unlock(&s->lock);if(s->started){pthread_join(s->thread,NULL);s->started=0;}pthread_mutex_lock(&s->lock);s->count=0;s->cancel=s->truncated=0;s->running=1;s->case_sensitive=cs;strcpy(s->root,r);strcpy(s->query,q);pthread_mutex_unlock(&s->lock);if(pthread_create(&s->thread,NULL,worker,s)){pthread_mutex_lock(&s->lock);s->running=0;pthread_mutex_unlock(&s->lock);return -1;}s->started=1;return 0;}
size_t ws_snapshot(WsSearch*s,WsHit*out,size_t cap,int*running,int*truncated){pthread_mutex_lock(&s->lock);size_t n=s->count<cap?s->count:cap;if(n)memcpy(out,s->hits,n*sizeof *out);*running=s->running;*truncated=s->truncated;pthread_mutex_unlock(&s->lock);return n;}
void ws_destroy(WsSearch*s){ws_cancel(s);if(s->started)pthread_join(s->thread,NULL);pthread_mutex_destroy(&s->lock);}

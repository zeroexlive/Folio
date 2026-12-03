#define _POSIX_C_SOURCE 200809L
#include "core.h"
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <sys/stat.h>
int main(void){char dir[]="/tmp/folio-test-XXXXXX";assert(mkdtemp(dir));char p[512],q[512],b[32];snprintf(p,sizeof p,"%s/a",dir);snprintf(q,sizeof q,"%s/link",dir);assert(!atomic_save(p,"hello"));assert(!read_text(p,b,sizeof b)&&!strcmp(b,"hello"));assert(read_text(p,b,3)<0);assert(!symlink(p,q));assert(atomic_save(q,"bad")<0);assert(!atomic_save(p,"new"));assert(!read_text(p,b,sizeof b)&&!strcmp(b,"new"));Job j={0};char *args[]={"printf","test-output",NULL};assert(!job_start(&j,dir,args));for(int i=0;i<500&&j.pid;i++){struct timespec t={0,10000000};nanosleep(&t,NULL);job_poll(&j);}assert(!j.pid&&j.exit_code==0&&!strcmp(j.output,"test-output"));unlink(q);assert(!mkfifo(q,0600));assert(read_text(q,b,sizeof b)<0);assert(atomic_save(q,"bad")<0);unlink(q);FILE *f=fopen(q,"wb");assert(f);assert(fwrite("a\0b",1,3,f)==3);assert(!fclose(f));assert(read_text(q,b,sizeof b)<0);unlink(q);char *fail[]={"sh","-c","exit 7",NULL};assert(!job_start(&j,dir,fail));for(int i=0;i<500&&j.pid;i++){struct timespec t={0,10000000};nanosleep(&t,NULL);job_poll(&j);}assert(!j.pid&&j.exit_code==7);char *sleep_args[]={"sleep","30",NULL};assert(!job_start(&j,dir,sleep_args));job_stop(&j);assert(!j.pid&&j.fd==-1&&j.exit_code==137);unlink(p);rmdir(dir);puts("core tests passed");}

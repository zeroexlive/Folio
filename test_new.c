#define _POSIX_C_SOURCE 200809L
#include "icon_theme.h"
#include "tools_extra.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
static void put(const char*p,const char*s){FILE*f=fopen(p,"w");assert(f);assert(fputs(s,f)>=0);assert(!fclose(f));}
int main(void){char dir[]="/tmp/folio-new-XXXXXX";assert(mkdtemp(dir));char p[512],q[512],link[512],out[4096];snprintf(p,sizeof p,"%s/icons.json",dir);snprintf(q,sizeof q,"%s/data.json",dir);snprintf(link,sizeof link,"%s/loop",dir);IconTheme t={0};put(p,"{\"extensions\":{\".gz\":{\"tag\":\"G\",\"color\":\"#010203\"},\".tar.gz\":{\"tag\":\"ZIP\",\"color\":\"#aabbcc\"}}}");assert(!icon_theme_load(&t,p));assert(t.count==2);assert(icon_theme_find(&t,"x.TAR.GZ")->color==0xaabbcc);assert(!icon_theme_find(&t,"x.c"));put(p,"{\"extensions\":{\".c\":{\"tag\":\"C\",\"color\":\"#xxxxxx\"}}}");assert(icon_theme_load(&t,p));assert(t.count==2);put(q,"{\"items\":[1,null,{\"ok\":true}]}");assert(!preview_json(q,out,sizeof out));assert(strstr(out,"items [3]")&&strstr(out,"ok: true")&&strstr(out,"[1]: null"));put(q,"{} garbage");assert(preview_json(q,out,sizeof out));put(q,"null");assert(!preview_json(q,out,sizeof out)&&strstr(out,"null"));assert(!symlink(dir,link));assert(!preview_disk(dir,out,sizeof out));assert(strstr(out,"icons.json")&&strstr(out,"Logical bytes scanned"));unlink(link);unlink(p);unlink(q);rmdir(dir);puts("Icon themes, strict JSON tree, bounded disk scan: OK");}

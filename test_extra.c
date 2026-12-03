#define _POSIX_C_SOURCE 200809L
#include "piece.h"
#include "lsp_edit.h"
#include "preview_worker.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <sqlite3.h>
#include <archive.h>
#include <archive_entry.h>
int main(void){
 json_object *edits=json_tokener_parse("[{\"range\":{\"start\":{\"line\":0,\"character\":1},\"end\":{\"line\":0,\"character\":3}},\"newText\":\"Z\"},{\"range\":{\"start\":{\"line\":1,\"character\":0},\"end\":{\"line\":1,\"character\":1}},\"newText\":\"Q\"}]");char *changed=lsp_apply_edits("a😀b\nx",edits,100);assert(changed&&!strcmp(changed,"aZb\nQ"));free(changed);json_object_put(edits);
 PieceTable p;char ref[8192]="start",out[8192];size_t len=5;assert(!piece_init(&p,ref,len));srand(17);
 for(int i=0;i<2000;i++){size_t at=(size_t)rand()%(len+1),rem=(size_t)rand()%(len-at+1),n=(size_t)rand()%8;char t[8];for(size_t k=0;k<n;k++)t[k]='a'+rand()%26;assert(!piece_replace(&p,at,rem,t,n));memmove(ref+at+n,ref+at+rem,len-at-rem);memcpy(ref+at,t,n);len=len-rem+n;assert(p.len==len);assert(!piece_copy(&p,0,len,out));assert(!memcmp(ref,out,len));if(len){size_t off=rand()%len;assert(!piece_copy(&p,off,len-off,out));assert(!memcmp(ref+off,out,len-off));}}piece_free(&p);
 char dir[]="/tmp/folio-view-XXXXXX";assert(mkdtemp(dir));char path[512],b[PREVIEW_CAP];snprintf(path,sizeof path,"%s/test.bin",dir);FILE*f=fopen(path,"wb");assert(f);unsigned char raw[]={0,255,'A'};assert(fwrite(raw,1,3,f)==3);fclose(f);assert(!preview_hex(path,b,sizeof b));assert(strstr(b,"00 FF 41"));unlink(path);
 snprintf(path,sizeof path,"%s/test.db",dir);sqlite3*db=NULL;assert(sqlite3_open(path,&db)==SQLITE_OK);assert(sqlite3_exec(db,"CREATE TABLE \"a b\"(x,y); INSERT INTO \"a b\" VALUES ('hello',42),(x'0102',NULL);",NULL,NULL,NULL)==SQLITE_OK);sqlite3_close(db);assert(!preview_sqlite(path,b,sizeof b));assert(strstr(b,"TABLE: a b")&&strstr(b,"hello")&&strstr(b,"42")&&strstr(b,"[BLOB 2 bytes]"));unlink(path);
 snprintf(path,sizeof path,"%s/test.zip",dir);struct archive*a=archive_write_new();assert(archive_write_set_format_zip(a)==ARCHIVE_OK);assert(archive_write_open_filename(a,path)==ARCHIVE_OK);struct archive_entry*e=archive_entry_new();archive_entry_set_pathname(e,"docs/test.txt");archive_entry_set_size(e,3);archive_entry_set_filetype(e,AE_IFREG);archive_entry_set_perm(e,0644);assert(archive_write_header(a,e)==ARCHIVE_OK);assert(archive_write_data(a,"abc",3)==3);archive_entry_free(e);e=archive_entry_new();archive_entry_set_pathname(e,"big.bin");archive_entry_set_size(e,4*1024*1024);archive_entry_set_filetype(e,AE_IFREG);archive_entry_set_perm(e,0644);assert(archive_write_header(a,e)==ARCHIVE_OK);{static const char zeros[16384]={0};for(int i=0;i<256;i++)assert(archive_write_data(a,zeros,sizeof zeros)==(la_ssize_t)sizeof zeros);}archive_entry_free(e);assert(archive_write_close(a)==ARCHIVE_OK);archive_write_free(a);assert(!preview_archive(path,b,sizeof b));assert(strstr(b,"docs/test.txt"));{PreviewControl control;preview_control_init(&control);control.byte_budget=1024*1024;assert(!preview_archive_controlled(path,b,sizeof b,&control));assert(strstr(b,"archive byte budget reached"));preview_control_init(&control);preview_control_cancel(&control);assert(preview_archive_controlled(path,b,sizeof b,&control)==PREVIEW_CANCELLED);assert(preview_disk_controlled(dir,b,sizeof b,&control)==PREVIEW_CANCELLED);control.deadline_ms=1;control.cancelled=0;assert(preview_archive_controlled(path,b,sizeof b,&control)==PREVIEW_CANCELLED);}
 PreviewWorker w;assert(!pv_init(&w));assert(!pv_start(&w,2,path));struct timespec t={0,10000000};int ready=0;for(int i=0;i<300&&!ready;i++){ready=pv_result(&w,b,sizeof b);if(!ready)nanosleep(&t,NULL);}assert(ready&&strstr(b,"docs/test.txt"));pv_destroy(&w);assert(!pv_init(&w));assert(!pv_start(&w,2,path));pv_cancel(&w);pv_destroy(&w);unlink(path);rmdir(dir);puts("Piece table randomized edits; hex, read-only SQLite, ZIP and preview worker passed");return 0;
}

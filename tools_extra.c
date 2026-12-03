#define _POSIX_C_SOURCE 200809L
#include "tools_extra.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <ctype.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <time.h>
#include <sqlite3.h>
#include <archive.h>
#include <archive_entry.h>
static void add(char *o,size_t cap,size_t *n,const char *fmt,...){if(*n>=cap-1)return;va_list ap;va_start(ap,fmt);int k=vsnprintf(o+*n,cap-*n,fmt,ap);va_end(ap);if(k>0)*n+=(size_t)k>=cap-*n?cap-*n-1:(size_t)k;}
static int regular(const char *p){struct stat s;return !stat(p,&s)&&S_ISREG(s.st_mode);}
static unsigned long long monotonic_ms(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (unsigned long long)t.tv_sec*1000ULL+(unsigned long long)t.tv_nsec/1000000ULL;}
void preview_control_init(PreviewControl *control){if(!control)return;control->cancelled=0;control->deadline_ms=monotonic_ms()+PREVIEW_DEFAULT_DEADLINE_MS;control->byte_budget=PREVIEW_DEFAULT_BYTE_BUDGET;}
void preview_control_cancel(PreviewControl *control){if(control)control->cancelled=1;}
bool preview_control_stopped(const PreviewControl *control){return control&&(control->cancelled||(control->deadline_ms&&monotonic_ms()>=control->deadline_ms));}
static PreviewControl default_control(void){PreviewControl control;preview_control_init(&control);return control;}
int preview_hex_controlled(const char*p,char*o,size_t c,PreviewControl*control){if(!o||c<2)return -1;*o=0;int fd=open(p,O_RDONLY|O_NONBLOCK);if(fd<0)return -1;struct stat s;if(fstat(fd,&s)||!S_ISREG(s.st_mode)){close(fd);return -1;}unsigned char b[16];size_t n=0,off=0;ssize_t r;while(!preview_control_stopped(control)&&n+100<c&&off<16384&&(r=read(fd,b,16))>0){add(o,c,&n,"%08zx  ",off);for(int i=0;i<16;i++){if(i<r)add(o,c,&n,"%02X ",b[i]);else add(o,c,&n,"   ");}add(o,c,&n," |");for(int i=0;i<r;i++)add(o,c,&n,"%c",b[i]>=32&&b[i]<127?b[i]:'.');add(o,c,&n,"|\n");off+=(size_t)r;}if(preview_control_stopped(control)){close(fd);return PREVIEW_CANCELLED;}if((uint64_t)s.st_size>off)add(o,c,&n,"\n[Preview truncated; %lld bytes total]\n",(long long)s.st_size);close(fd);return 0;}
int preview_hex(const char*p,char*o,size_t c){PreviewControl control=default_control();return preview_hex_controlled(p,o,c,&control);}
typedef struct {int ticks;PreviewControl *control;} SqliteBudget;
static int budget(void *p){SqliteBudget *b=p;return preview_control_stopped(b->control)||--b->ticks<=0;}
static void cell(char*o,size_t c,size_t*n,const unsigned char*s){if(!s){add(o,c,n,"NULL");return;}for(int i=0;s[i]&&i<160;i++)add(o,c,n,"%c",s[i]<32||s[i]==127?' ':s[i]);}
int preview_sqlite_controlled(const char*p,char*o,size_t c,PreviewControl*control){if(!o||c<2)return -1;*o=0;if(!regular(p))return -1;sqlite3*db=NULL;sqlite3_stmt*q=NULL,*rows=NULL;size_t n=0;int rc=-1;SqliteBudget sqlite_budget={2000,control};if(sqlite3_open_v2(p,&db,SQLITE_OPEN_READONLY|SQLITE_OPEN_PRIVATECACHE,NULL)!=SQLITE_OK)goto done;sqlite3_busy_timeout(db,100);sqlite3_enable_load_extension(db,0);sqlite3_exec(db,"PRAGMA trusted_schema=OFF; PRAGMA query_only=ON",NULL,NULL,NULL);sqlite3_progress_handler(db,1000,budget,&sqlite_budget);if(sqlite3_prepare_v2(db,"SELECT name,sql FROM sqlite_master WHERE type='table' AND name NOT LIKE 'sqlite_%' ORDER BY name LIMIT 32",-1,&q,NULL)!=SQLITE_OK)goto done;int step;while(!preview_control_stopped(control)&&(step=sqlite3_step(q))==SQLITE_ROW&&n<c-2){const unsigned char*name=sqlite3_column_text(q,0);const unsigned char*schema=sqlite3_column_text(q,1);if(!name)continue;add(o,c,&n,"\nTABLE: ");cell(o,c,&n,name);add(o,c,&n,"\n");cell(o,c,&n,schema);add(o,c,&n,"\n");if(schema&&sqlite3_strnicmp((const char*)schema,"CREATE VIRTUAL",14)==0){add(o,c,&n,"[virtual table skipped]\n");continue;}char*sql=sqlite3_mprintf("SELECT * FROM \"%w\" LIMIT 20",name);if(!sql)goto done;if(sqlite3_prepare_v2(db,sql,-1,&rows,NULL)==SQLITE_OK){int cols=sqlite3_column_count(rows);for(int i=0;i<cols&&i<16;i++){cell(o,c,&n,(const unsigned char*)sqlite3_column_name(rows,i));add(o,c,&n," | ");}add(o,c,&n,"\n");while(!preview_control_stopped(control)&&sqlite3_step(rows)==SQLITE_ROW&&n<c-2){for(int i=0;i<cols&&i<16;i++){if(sqlite3_column_type(rows,i)==SQLITE_BLOB)add(o,c,&n,"[BLOB %d bytes]",sqlite3_column_bytes(rows,i));else cell(o,c,&n,sqlite3_column_text(rows,i));add(o,c,&n," | ");}add(o,c,&n,"\n");}}sqlite3_finalize(rows);rows=NULL;sqlite3_free(sql);}if(step==SQLITE_DONE||n>=c-2){add(o,c,&n,"\n[Read-only sample: up to 32 tables, 20 rows/table, 16 columns]\n");rc=0;}done:sqlite3_finalize(rows);sqlite3_finalize(q);if(db)sqlite3_close(db);if(preview_control_stopped(control))return PREVIEW_CANCELLED;return rc;}
int preview_sqlite(const char*p,char*o,size_t c){PreviewControl control=default_control();return preview_sqlite_controlled(p,o,c,&control);}
int preview_archive_controlled(const char*p,char*o,size_t c,PreviewControl*control){
 if(!o||c<2)return -1;
 *o=0;
 if(preview_control_stopped(control))return PREVIEW_CANCELLED;
 if(!regular(p))return -1;
 struct archive*a=archive_read_new();
 if(!a)return -1;
 archive_read_support_filter_all(a);
 archive_read_support_format_zip(a);
 archive_read_support_format_tar(a);
 if(archive_read_open_filename(a,p,16384)!=ARCHIVE_OK){archive_read_free(a);return -1;}
 struct archive_entry*e;
 size_t n=0;
 int count=0,r;
 unsigned long long skipped=0;
 unsigned long long byte_budget=control?control->byte_budget:PREVIEW_DEFAULT_BYTE_BUDGET;
 bool limited=false;
 while(count<500&&n<c-2&&!preview_control_stopped(control)&&(r=archive_read_next_header(a,&e))==ARCHIVE_OK){
  add(o,c,&n,"%12lld  ",(long long)archive_entry_size(e));
  cell(o,c,&n,(const unsigned char*)archive_entry_pathname(e));
  add(o,c,&n,"\n");
  count++;
  char buffer[16384];
  for(;;){
   if(preview_control_stopped(control))break;
   ssize_t got=archive_read_data(a,buffer,sizeof buffer);
   if(got==0)break;
   if(got<0){limited=true;break;}
   skipped+=(unsigned long long)got;
   if(byte_budget&&skipped>byte_budget){limited=true;break;}
  }
  if(limited||preview_control_stopped(control))break;
 }
 if(preview_control_stopped(control)){archive_read_free(a);return PREVIEW_CANCELLED;}
 add(o,c,&n,"\n%d entries shown; no extraction performed%s\n",count,
     limited?" (archive byte budget reached)":"");
 archive_read_free(a);
 return count?0:-1;
}
int preview_archive(const char*p,char*o,size_t c){PreviewControl control=default_control();return preview_archive_controlled(p,o,c,&control);}
#include <json-c/json.h>
#include <dirent.h>
#include <stdlib.h>
static void json_tree(json_object*j,char*o,size_t c,size_t*n,int depth,const char*key,PreviewControl*control,unsigned*nodes){if(depth>32||*n>=c-2||preview_control_stopped(control)||!*nodes)return;--*nodes;add(o,c,n,"%*s%s",depth*2,"",key);if(json_object_is_type(j,json_type_object)){add(o,c,n," {\n");json_object_object_foreach(j,k,v){json_tree(v,o,c,n,depth+1,k,control,nodes);if(*n>=c-2)break;}}else if(json_object_is_type(j,json_type_array)){add(o,c,n," [%zu]\n",json_object_array_length(j));for(size_t i=0;i<json_object_array_length(j)&&*n<c-2;i++){char b[32];snprintf(b,sizeof b,"[%zu]",i);json_tree(json_object_array_get_idx(j,i),o,c,n,depth+1,b,control,nodes);}}else add(o,c,n,": %s\n",j?json_object_to_json_string_ext(j,JSON_C_TO_STRING_PLAIN):"null");}
int preview_json_controlled(const char*p,char*o,size_t c,PreviewControl*control){if(preview_control_stopped(control))return PREVIEW_CANCELLED;struct stat st;if(!o||c<2||stat(p,&st)||!S_ISREG(st.st_mode)||st.st_size>2*1024*1024)return -1;FILE*f=fopen(p,"rb");if(!f)return -1;size_t len=(size_t)st.st_size;char*b=malloc(len+1);if(!b){fclose(f);return -1;}size_t got=fread(b,1,len,f);fclose(f);b[got]=0;struct json_tokener*t=json_tokener_new_ex(64);if(!t){free(b);return -1;}json_tokener_set_flags(t,JSON_TOKENER_STRICT);json_object*j=json_tokener_parse_ex(t,b,(int)got+1);int rc=-1;if(json_tokener_get_error(t)==json_tokener_success){size_t n=0;unsigned nodes=100000;*o=0;json_tree(j,o,c,&n,0,"root",control,&nodes);rc=preview_control_stopped(control)?PREVIEW_CANCELLED:0;}if(j)json_object_put(j);json_tokener_free(t);free(b);return rc;}
int preview_json(const char*p,char*o,size_t c){PreviewControl control=default_control();return preview_json_controlled(p,o,c,&control);}
static unsigned long long disk_walk(const char*p,int depth,unsigned*budget,PreviewControl*control){if(!*budget||depth>32||preview_control_stopped(control))return 0;--*budget;struct stat s;if(lstat(p,&s))return 0;if(S_ISREG(s.st_mode))return (unsigned long long)s.st_size;if(!S_ISDIR(s.st_mode))return 0;DIR*d=opendir(p);if(!d)return 0;unsigned long long total=0;struct dirent*e;while(*budget&&!preview_control_stopped(control)&&(e=readdir(d))){if(!strcmp(e->d_name,".")||!strcmp(e->d_name,".."))continue;char q[4096];int z=snprintf(q,sizeof q,"%s/%s",p,e->d_name);if(z>0&&(size_t)z<sizeof q)total+=disk_walk(q,depth+1,budget,control);}closedir(d);return total;}
int preview_disk_controlled(const char*p,char*o,size_t c,PreviewControl*control){if(preview_control_stopped(control))return PREVIEW_CANCELLED;struct stat st;if(!o||c<2||lstat(p,&st)||!S_ISDIR(st.st_mode))return -1;DIR*d=opendir(p);if(!d)return -1;size_t n=0;*o=0;unsigned budget=100000;struct dirent*e;unsigned long long total=0;while(budget&&!preview_control_stopped(control)&&(e=readdir(d))){if(!strcmp(e->d_name,".")||!strcmp(e->d_name,".."))continue;char q[4096];int z=snprintf(q,sizeof q,"%s/%s",p,e->d_name);if(z<0||(size_t)z>=sizeof q)continue;unsigned long long bytes=disk_walk(q,0,&budget,control);total+=bytes;add(o,c,&n,"%14llu  %s\n",bytes,e->d_name);}if(preview_control_stopped(control)){closedir(d);return PREVIEW_CANCELLED;}add(o,c,&n,"\nLogical bytes scanned: %llu%s\n",total,budget?"":" (entry limit reached)");closedir(d);return 0;}
int preview_disk(const char*p,char*o,size_t c){PreviewControl control=default_control();return preview_disk_controlled(p,o,c,&control);}

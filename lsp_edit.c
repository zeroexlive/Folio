#include "lsp_edit.h"
#include "lsp.h"
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <limits.h>
typedef struct {size_t lo,hi,n;const char *text;} Edit;
static json_object *member(json_object*j,const char*k){json_object*v=NULL;return j&&json_object_object_get_ex(j,k,&v)?v:NULL;}
static int number(json_object*j,const char*k,int*out){json_object*v=member(j,k);if(!v||!json_object_is_type(v,json_type_int))return -1;int64_t n=json_object_get_int64(v);if(n<0||n>INT_MAX)return -1;*out=(int)n;return 0;}
static int offset(const char*t,json_object*r,size_t*out){int line,col;if(number(r,"line",&line)||number(r,"character",&col))return -1;return lsp_offset(t,line,col,out);}
static int cmp(const void*a,const void*b){const Edit*x=a,*y=b;if(x->lo!=y->lo)return (x->lo>y->lo)-(x->lo<y->lo);return (x->hi>y->hi)-(x->hi<y->hi);}
char *lsp_apply_edits(const char*t,json_object*arr,size_t cap){if(!t||!arr||!json_object_is_type(arr,json_type_array)||!cap)return NULL;size_t len=strlen(t),n=json_object_array_length(arr);if(len>=cap||n>10000)return NULL;Edit*ed=calloc(n?n:1,sizeof *ed);if(!ed)return NULL;size_t final=len;char*out=NULL;for(size_t i=0;i<n;i++){json_object*j=json_object_array_get_idx(arr,i),*r=member(j,"range"),*v=member(j,"newText");if(!v||!json_object_is_type(v,json_type_string)||offset(t,member(r,"start"),&ed[i].lo)||offset(t,member(r,"end"),&ed[i].hi)||ed[i].hi<ed[i].lo||ed[i].hi>len)goto done;ed[i].text=json_object_get_string(v);ed[i].n=(size_t)json_object_get_string_len(v);if(strlen(ed[i].text)!=ed[i].n||ed[i].n>SIZE_MAX-final)goto done;final+=ed[i].n;}
 qsort(ed,n,sizeof *ed,cmp);size_t prev=0;for(size_t i=0;i<n;i++){if(ed[i].lo<prev||(i&&ed[i].lo==ed[i-1].lo))goto done;prev=ed[i].hi;final-=ed[i].hi-ed[i].lo;}if(final>=cap)goto done;out=malloc(final+1);if(!out)goto done;size_t src=0,dst=0;for(size_t i=0;i<n;i++){size_t gap=ed[i].lo-src;memcpy(out+dst,t+src,gap);dst+=gap;memcpy(out+dst,ed[i].text,ed[i].n);dst+=ed[i].n;src=ed[i].hi;}memcpy(out+dst,t+src,len-src+1);
done:free(ed);return out;}

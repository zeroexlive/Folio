#include "icon_theme.h"
#include <json-c/json.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <stdlib.h>
#include <sys/stat.h>
int icon_theme_load(IconTheme*t,const char*path){struct stat st;if(stat(path,&st)||!S_ISREG(st.st_mode)||st.st_size>65536)return -1;json_object*j=json_object_from_file(path);if(!j)return -1;IconTheme tmp={0};json_object*a=NULL;int rc=-1;if(!json_object_object_get_ex(j,"extensions",&a)||!json_object_is_type(a,json_type_object))goto done;json_object_object_foreach(a,key,val){json_object *tag=NULL,*color=NULL;if(tmp.count>=128||key[0]!='.'||strlen(key)>=32||!json_object_is_type(val,json_type_object)||!json_object_object_get_ex(val,"tag",&tag)||!json_object_object_get_ex(val,"color",&color)||!json_object_is_type(tag,json_type_string)||!json_object_is_type(color,json_type_string))goto done;const char*s=json_object_get_string(tag),*c=json_object_get_string(color);if(!*s||strlen(s)>=8||strlen(c)!=7||*c!='#')goto done;for(int i=1;i<7;i++)if(!isxdigit((unsigned char)c[i]))goto done;for(const unsigned char*p=(const unsigned char*)s;*p;p++)if(*p<32||*p==127)goto done;IconRule*r=&tmp.rules[tmp.count++];strcpy(r->suffix,key);strcpy(r->tag,s);r->color=(uint32_t)strtoul(c+1,NULL,16);}*t=tmp;rc=0;done:json_object_put(j);return rc;}
const IconRule*icon_theme_find(const IconTheme*t,const char*name){size_t n=strlen(name),best=0;const IconRule*r=NULL;for(size_t i=0;i<t->count;i++){size_t k=strlen(t->rules[i].suffix);if(k>best&&k<=n&&!strcasecmp(name+n-k,t->rules[i].suffix)){best=k;r=&t->rules[i];}}return r;}

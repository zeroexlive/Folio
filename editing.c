#include "editing.h"
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
int edit_replace(char *text,size_t cap,const char *needle,const char *replacement,int all,size_t start){
 size_t len=strlen(text),n=strlen(needle),r=strlen(replacement);if(!n||len>=cap||start>len)return -1;
 char *out=malloc(cap);if(!out)return -1;memcpy(out,text,start);size_t pos=start;const char *p=text+start,*m;int count=0;
 while((m=strstr(p,needle))){size_t gap=(size_t)(m-p);if(gap>=cap-pos||r>=cap-pos-gap){free(out);return -1;}memcpy(out+pos,p,gap);pos+=gap;memcpy(out+pos,replacement,r);pos+=r;p=m+n;count++;if(!all)break;}
 size_t tail=strlen(p);if(tail>=cap-pos){free(out);return -1;}memcpy(out+pos,p,tail+1);if(count)memcpy(text,out,pos+tail+1);free(out);return count;
}
int edit_trim(char *text){char *r=text,*w=text,*line=text;int count=0;while(*r){if(*r=='\r'||*r=='\n'){while(w>line&&(w[-1]==' '||w[-1]=='\t')){--w;count++;}*w++=*r++;line=w;}else *w++=*r++;}while(w>line&&(w[-1]==' '||w[-1]=='\t')){--w;count++;}*w=0;return count;}
static int word(unsigned char c){return isalnum(c)||c=='_';}
int edit_word(const char *text,size_t offset,size_t *start,size_t *end){size_t n=strlen(text);if(offset>n)return 0;size_t a=offset,b=offset;while(a&&word((unsigned char)text[a-1]))a--;while(b<n&&word((unsigned char)text[b]))b++;*start=a;*end=b;return b>a;}

#include "editing.h"
#include <assert.h>
#include <string.h>
int main(void){char b[32]="cat cat cat";assert(edit_replace(b,sizeof b,"cat","dog",0,4)==1);assert(!strcmp(b,"cat dog cat"));assert(edit_replace(b,sizeof b,"cat","x",1,0)==2);assert(!strcmp(b,"x dog x"));assert(edit_replace(b,8,"x","longer",1,0)==-1);assert(!strcmp(b,"x dog x"));assert(edit_replace(b,sizeof b,"","z",1,0)==-1);strcpy(b,"a \t\r\nb  \n c \t");assert(edit_trim(b)==6);assert(!strcmp(b,"a\r\nb\n c"));size_t a,e;assert(edit_word("abc foo_bar",6,&a,&e)&&a==4&&e==11);return 0;}

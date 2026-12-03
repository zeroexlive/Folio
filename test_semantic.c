#include "semantic.h"
#include <assert.h>
int main(void){SemanticSpan spans[8];size_t n;json_object*l=json_tokener_parse("[\"function\",\"type\"]"),*d=json_tokener_parse("[0,2,3,0,0,1,0,3,1,0]");assert(!semantic_decode("😀foo\nint",d,l,spans,8,&n));assert(n==2&&spans[0].start==4&&spans[0].end==7&&spans[0].kind==SYN_FUNCTION&&spans[1].start==8);json_object_put(d);d=json_tokener_parse("[0,1,3,0,0]");assert(semantic_decode("😀foo",d,l,spans,8,&n)<0);json_object_put(d);json_object_put(l);return 0;}

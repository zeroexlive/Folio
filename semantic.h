#ifndef FOLIO_SEMANTIC_H
#define FOLIO_SEMANTIC_H
#include <stddef.h>
#include <json-c/json.h>
#include "syntax.h"
typedef struct {size_t start,end; int kind;} SemanticSpan;
/* Decodes LSP relative UTF-16 positions. Returns -1 for malformed data. */
int semantic_decode(const char *text,json_object *data,json_object *legend,SemanticSpan *out,size_t cap,size_t *count);
#endif

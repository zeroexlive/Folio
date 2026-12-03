#ifndef FOLIO_EDITING_H
#define FOLIO_EDITING_H
#include <stddef.h>
/* Literal, case-sensitive replace. Returns count or -1; no mutation on overflow. */
int edit_replace(char *text,size_t cap,const char *needle,const char *replacement,int all,size_t start);
/* Remove trailing spaces and tabs, preserving line endings. */
int edit_trim(char *text);
/* Find a word range at a byte offset. */
int edit_word(const char *text,size_t offset,size_t *start,size_t *end);
#endif

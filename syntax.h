#ifndef FOLIO_SYNTAX_H
#define FOLIO_SYNTAX_H
#include <stddef.h>
#include <stdint.h>
enum {SYN_TEXT,SYN_KEYWORD,SYN_STRING,SYN_COMMENT,SYN_NUMBER,SYN_TYPE,SYN_FUNCTION,SYN_OPERATOR,SYN_PREPROCESSOR,SYN_COUNT};
typedef struct {uint32_t start,end;uint8_t kind;} SynToken;
/* Mode numbers are Folio's language IDs (1=C, 3=Python, etc.). State is
 * the lexical state entering this line; returned value enters the next. */
uint8_t syntax_line(int mode,const char*text,size_t len,uint8_t state,SynToken*out,size_t cap,size_t*count);
#endif

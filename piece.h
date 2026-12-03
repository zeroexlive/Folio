#ifndef FOLIO_PIECE_H
#define FOLIO_PIECE_H
#include <stddef.h>
typedef struct {size_t start,len;unsigned source;} Piece;
typedef struct {char *original,*added;size_t original_len,added_len,added_cap,len,count;Piece *pieces;} PieceTable;
int piece_init(PieceTable *p,const char *text,size_t n);
void piece_free(PieceTable *p);
int piece_replace(PieceTable *p,size_t pos,size_t remove,const char *text,size_t n);
int piece_copy(const PieceTable *p,size_t pos,size_t n,char *out);
#endif

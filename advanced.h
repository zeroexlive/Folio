#ifndef FOLIO_ADVANCED_H
#define FOLIO_ADVANCED_H
#include "piece.h"
#include "syntax.h"
#include <stddef.h>
#include <stdint.h>
#define ADV_CARETS 32
#define ADV_HISTORY 64
#define ADV_HISTORY_BYTES (8u*1024u*1024u)
typedef struct {size_t pos,anchor;} AdvCaret;
typedef struct AdvTransaction AdvTransaction;
typedef struct {PieceTable piece;char *text;size_t len,cap;uint32_t *lines,*fold,*visible;uint8_t *states;size_t line_count,visible_count,lexed_lines;AdvCaret cursors[ADV_CARETS];int count,mode;unsigned long generation;AdvTransaction *undo[ADV_HISTORY],*redo[ADV_HISTORY];size_t undo_n,redo_n,history_bytes;} AdvModel;
int adv_init(AdvModel*m,const char*t,size_t cap,int mode);
void adv_free(AdvModel*m);
size_t adv_line(const AdvModel*m,size_t pos);
size_t adv_line_end(const AdvModel*m,size_t line);
size_t adv_column(const AdvModel*m,size_t pos,int tabs);
size_t adv_position(const AdvModel*m,size_t line,size_t col,int tabs);
size_t adv_visible_line(const AdvModel*m,size_t row);
size_t adv_visible_row(const AdvModel*m,size_t line);
size_t adv_prev(const AdvModel*m,size_t pos);
size_t adv_next(const AdvModel*m,size_t pos);
void adv_caret(AdvModel*m,size_t pos,int extend,int add);
int adv_select_next(AdvModel*m);
int adv_insert(AdvModel*m,const char*s);
int adv_delete(AdvModel*m,int back);
int adv_undo(AdvModel*m,int redo);
int adv_fold_toggle(AdvModel*m,size_t line);
int adv_can_fold(const AdvModel*m,size_t line);
char *adv_copy(const AdvModel*m);
#endif

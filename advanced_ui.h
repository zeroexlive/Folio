#ifndef FOLIO_ADVANCED_UI_H
#define FOLIO_ADVANCED_UI_H
#include "advanced.h"
#include "semantic.h"
#include <cui/cui.h>
typedef struct {AdvModel model;int doc_id;unsigned long source_generation,seen_generation;size_t first,left;float gutter,cw,rh;int rows,cols,tabs;bool drag,follow,failed,read_only;} AdvView;
void advanced_ui_draw(cui_ctx*ui,AdvView*v,float size,int tabs,const uint32_t*colors,const cui_text_mark*marks,int mark_count,const SemanticSpan*semantic,size_t semantic_count);
bool advanced_ui_capture(cui_ctx*ui,const cui_input_event*ev,void*user);
void advanced_ui_begin(void);
void advanced_ui_find(AdvView*v,const char*query);
void advanced_ui_goto(AdvView*v,size_t line,size_t col);
#endif

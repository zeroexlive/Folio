#ifndef FOLIO_TERMINAL_UI_H
#define FOLIO_TERMINAL_UI_H
#include <stdbool.h>
#include <cui/cui.h>
void terminal_ui_open(const char*cwd);
void terminal_ui_draw(cui_ctx*ui,const char*cwd,float size);
void terminal_ui_tick(void);
void terminal_ui_close_all(void);
bool terminal_ui_available(void);
bool terminal_ui_alive(void);
bool terminal_ui_capture(cui_ctx*ui,const cui_input_event*ev,void*user);
void terminal_ui_end_frame(void);
#endif

#ifndef FOLIO_THEME_H
#define FOLIO_THEME_H
#include <stdint.h>
#include <stdbool.h>
#include "syntax.h"
enum { TH_BG,TH_FG,TH_SIDE,TH_RAIL,TH_STATUS,TH_RAISED,TH_SECONDARY,TH_MUTED,TH_BORDER,TH_ACCENT,TH_ACTIVE,TH_HOVER,TH_HEADER,TH_COUNT };
/* Built-in theme count. Keep in sync with builtins[] in theme.c and with
 * the theme loops in main.c (Settings / Color Themes dialog). */
#define FOLIO_THEME_BUILTIN_COUNT 8
typedef struct {char name[64]; bool dark; uint32_t c[TH_COUNT];uint32_t syntax[SYN_COUNT];} Theme;
void theme_builtin(Theme *t,int index);
int theme_load(Theme *t,const char *path);
int theme_save(const Theme *t,const char *path);
#endif

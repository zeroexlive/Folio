#ifndef FOLIO_ICON_THEME_H
#define FOLIO_ICON_THEME_H
#include <stdint.h>
#include <stddef.h>
typedef struct {char suffix[32],tag[8];uint32_t color;} IconRule;
typedef struct {IconRule rules[128];size_t count;} IconTheme;
int icon_theme_load(IconTheme *t,const char *path);
const IconRule *icon_theme_find(const IconTheme *t,const char *name);
#endif

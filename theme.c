#include "theme.h"
#include "core.h"
#include <json-c/json.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
static const char *keys[]={"editor.background","editor.foreground","sidebar.background","activityBar.background","statusBar.background","panel.background","text.secondary","text.muted","border","accent","sidebar.selection","hover","titleBar.background"};
static const char *syntax_keys[]={"text","keyword","string","comment","number","type","function","operator","preprocessor"};
static const Theme builtins[]={
{"Folio Aurora",true,{0x141126,0xf4f1ff,0x1a1733,0x17142e,0x17142e,0x28224a,0xcdc4ee,0xa79cc9,0x443b78,0x9d6bff,0x553a96,0x332b5c,0x1a1733},{0}},
{"Folio Light",false,{0xffffff,0x1e293b,0xf8fafc,0xffffff,0xf8fafc,0xffffff,0x475569,0x64748b,0xe2e8f0,0x6366f1,0xe0e7ff,0xf1f5f9,0xffffff},{0}},
{"Nord inspired",true,{0x2e3440,0xd8dee9,0x292e39,0x272c36,0x272c36,0x3b4252,0xbfc9dc,0xaebacd,0x434c5e,0x88c0d0,0x434c5e,0x3b4252,0x292e39},{0}},
{"Dracula inspired",true,{0x282a36,0xf8f8f2,0x21222c,0x191a21,0x21222c,0x343746,0xd5cfe0,0xa8abc6,0x44475a,0xbd93f9,0x44475a,0x383a49,0x21222c},{0}},
{"Tokyo Night inspired",true,{0x1a1b26,0xc0caf5,0x16161e,0x16161e,0x16161e,0x24283b,0xa9b1d6,0x96a2c4,0x343b58,0x7aa2f7,0x33467c,0x292e42,0x16161e},{0}},
{"Catppuccin inspired",true,{0x1e1e2e,0xcdd6f4,0x181825,0x11111b,0x181825,0x313244,0xbac2de,0xa6adc8,0x45475a,0x89b4fa,0x45475a,0x313244,0x181825},{0}},
{"Folio Graphite",true,{0x1c1f26,0xe6e9f0,0x16181d,0x131519,0x16181d,0x23262f,0xb8bfcc,0x8a93a6,0x2c3038,0x2f9bff,0x1d2f42,0x22262e,0x16181d},{0}},
/* Folio Reference (index 7): sampled palette from the reference workbench
 * (design-tokens.json / FOLIO-UI-IMPLEMENTATION.md §2). Colours are point
 * samples, not canonical fills. Two deliberate deviations: TH_MUTED is
 * #9A94B8, lightened from the sampled gutter #827D96, so muted text keeps
 * WCAG AA 4.5:1 on BG/SIDE/RAISED (sampled value measured 4.35/3.98/3.71);
 * TH_STATUS reuses the explorer colour, the reference status bar has no
 * separate sampled value. TH_HEADER is the sampled header #4B4773. */
{"Folio Reference",true,{0x191a2b,0xf3f1f1,0x222136,0x2c314c,0x222136,0x27263e,0xa5a0ba,0x9a94b8,0x454159,0x916bfb,0x4a417e,0x37315e,0x4b4773},{0}}};
void theme_builtin(Theme*t,int i){*t=builtins[i>=0&&i<FOLIO_THEME_BUILTIN_COUNT?i:0];const uint32_t dark[]={0xe6e0ff,0xc792ea,0xa6e3a1,0x8b93b8,0xf6c177,0x7ee0d2,0x82aaff,0xd7c6ec,0xff9e64};const uint32_t light[]={0x333333,0x8b268a,0x297538,0x687667,0x995200,0x006a70,0x005fb8,0x404040,0x9b3b20};memcpy(t->syntax,t->dark?dark:light,sizeof t->syntax);t->syntax[SYN_TEXT]=t->c[TH_FG];t->syntax[SYN_FUNCTION]=t->c[TH_ACCENT];}
int theme_load(Theme*t,const char*path){char buf[32768];if(read_text(path,buf,sizeof buf))return -1;json_tokener *tok=json_tokener_new();if(!tok)return -1;json_object*j=json_tokener_parse_ex(tok,buf,(int)strlen(buf));size_t end=json_tokener_get_parse_end(tok);int ok=json_tokener_get_error(tok)==json_tokener_success;json_tokener_free(tok);while(buf[end]&&isspace((unsigned char)buf[end]))end++;if(!ok||buf[end]||!j||!json_object_is_type(j,json_type_object)){if(j)json_object_put(j);return -1;}json_object *name,*type,*colors;Theme tmp;int rc=-1;if(!json_object_object_get_ex(j,"name",&name)||!json_object_is_type(name,json_type_string)||!json_object_object_get_ex(j,"type",&type)||!json_object_is_type(type,json_type_string)||!json_object_object_get_ex(j,"colors",&colors)||!json_object_is_type(colors,json_type_object))goto out;const char *n=json_object_get_string(name),*d=json_object_get_string(type);if(!*n||strlen(n)>=sizeof tmp.name||(strcmp(d,"dark")&&strcmp(d,"light")))goto out;theme_builtin(&tmp,!strcmp(d,"light"));strcpy(tmp.name,n);for(int i=0;i<TH_COUNT;i++){json_object*v;if(!json_object_object_get_ex(colors,keys[i],&v))continue;if(!json_object_is_type(v,json_type_string))goto out;const char*s=json_object_get_string(v);if(strlen(s)!=7||s[0]!='#')goto out;for(int k=1;k<7;k++)if(!isxdigit((unsigned char)s[k]))goto out;tmp.c[i]=(uint32_t)strtoul(s+1,NULL,16);}tmp.syntax[SYN_TEXT]=tmp.c[TH_FG];json_object *syn=NULL;if(json_object_object_get_ex(j,"syntax",&syn)){if(!json_object_is_type(syn,json_type_object))goto out;for(int i=0;i<SYN_COUNT;i++){json_object*v;if(!json_object_object_get_ex(syn,syntax_keys[i],&v))continue;if(!json_object_is_type(v,json_type_string))goto out;const char*s=json_object_get_string(v);if(strlen(s)!=7||s[0]!='#')goto out;for(int k=1;k<7;k++)if(!isxdigit((unsigned char)s[k]))goto out;tmp.syntax[i]=(uint32_t)strtoul(s+1,NULL,16);}}*t=tmp;rc=0;out:json_object_put(j);return rc;}
int theme_save(const Theme*t,const char*path){json_object*j=json_object_new_object(),*c=json_object_new_object();json_object_object_add(j,"name",json_object_new_string(t->name));json_object_object_add(j,"type",json_object_new_string(t->dark?"dark":"light"));json_object_object_add(j,"colors",c);for(int i=0;i<TH_COUNT;i++){char b[8];snprintf(b,sizeof b,"#%06X",(unsigned)(t->c[i]&0xffffff));json_object_object_add(c,keys[i],json_object_new_string(b));}json_object*syn=json_object_new_object();json_object_object_add(j,"syntax",syn);for(int i=0;i<SYN_COUNT;i++){char b[8];snprintf(b,sizeof b,"#%06X",(unsigned)(t->syntax[i]&0xffffff));json_object_object_add(syn,syntax_keys[i],json_object_new_string(b));}int rc=atomic_save(path,json_object_to_json_string_ext(j,JSON_C_TO_STRING_PRETTY));json_object_put(j);return rc;}

#include "advanced.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
int main(void){AdvModel m;assert(!adv_init(&m,"int foo = 1;\nint foo = 2;\nint foo = 3;\n",8192,1));adv_caret(&m,5,0,0);assert(adv_select_next(&m)==1);assert(adv_select_next(&m)==1);assert(adv_select_next(&m)==1);assert(m.count==3);assert(adv_insert(&m,"bar")>0);assert(!strcmp(m.text,"int bar = 1;\nint bar = 2;\nint bar = 3;\n"));assert(adv_undo(&m,0)>0&&strstr(m.text,"foo"));assert(adv_undo(&m,1)>0&&strstr(m.text,"bar"));assert(m.piece.len==m.len);char b[8192];assert(!piece_copy(&m.piece,0,m.len,b)&&!memcmp(b,m.text,m.len));adv_free(&m);
 assert(!adv_init(&m,"int main() {\n  /* hi\n  comment */\n  return 0;\n}\nint x;\nint y;\nint z;\n",8192,1));assert(m.states[2]==1);assert(adv_can_fold(&m,0));assert(adv_fold_toggle(&m,0)>0);assert(m.visible_count==5&&adv_visible_line(&m,1)==5);assert(adv_fold_toggle(&m,0)>0);assert(m.visible_count==m.line_count);adv_caret(&m,m.lines[5]+4,0,0);assert(adv_insert(&m,"a")>0);assert(m.lexed_lines<=2);adv_caret(&m,m.lines[1]+3,0,0);assert(adv_delete(&m,0)>0);assert(m.states[2]==0);adv_free(&m);
 assert(!adv_init(&m,"a😀b\n",8192,3));adv_caret(&m,5,0,0);assert(adv_delete(&m,1)>0);assert(!strcmp(m.text,"ab\n"));assert(adv_undo(&m,0)>0&&!strcmp(m.text,"a😀b\n"));adv_free(&m);puts("Multi-caret transactions, incremental lexical states, folding, UTF-8 deletion and undo/redo passed");return 0;}

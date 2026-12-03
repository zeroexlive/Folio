#include <cui/cui.h>
#include <cui/cui_app.h>
#include <stdlib.h>
#include <stdio.h>
static char code[1024*1024] = "#include <stdio.h>\n\nint main(void) {\n    return 0;\n}\n";
static void frame(cui_ctx *ui, void *unused) {
    (void)unused;
    cui_column(ui,.width=CUI_FILL,.height=CUI_FILL,.gap=0) {
        cui_code_editor(ui,"probe",code,sizeof code,.lang="c",.height=-1,.size=15,.tab_size=4);
    }
}
int main(void) {
    return cui_app_run(&(cui_app_desc){.title="CUI typing probe",.width=1200,.height=760,.theme=CUI_THEME_DARK,.continuous=getenv("FOLIO_CONTINUOUS")!=NULL,.no_vsync=getenv("FOLIO_NO_VSYNC")!=NULL},frame,NULL);
}

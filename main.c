#define _XOPEN_SOURCE 700
#include <cui/cui.h>
#include <cui/cui_app.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <dirent.h>
#include <unistd.h>
#include <strings.h>
#include <errno.h>
#include <limits.h>
#include <fcntl.h>
#include "core.h"
#include "editing.h"
#include "theme.h"
#include "lsp.h"
#include "semantic.h"
#include "git_graph.h"
#include "workspace.h"
#include "preview_worker.h"
#include "ui_tokens.h"
#include "icon_theme.h"
#include "explorer_fs.h"
#include "session_store.h"
#include "result_tag.h"
#include "assistant.h"
#include "assistant_client.h"
#include "collab_client.h"
static IconTheme file_icons;
static bool icons_picker, image_picker, image_open;
static char image_path[4096];
static cui_texture image_texture;
static int image_w,image_h;
static cui_image_view image_view;
static char icons_path[4096];
#include "lsp_edit.h"
#include "terminal_ui.h"
#include "advanced_ui.h"
static WsSearch workspace_search;
static WsHit workspace_hits[WS_LIMIT];
static char workspace_query[128];
static int workspace_case=1;
#include <time.h>
#define CAP (1024*1024)
#define MAX 16
#define PATH 1024
typedef struct { char path[PATH], name[128]; char *code; bool dirty, external; int id, mode, revision, cursor; unsigned long generation, lsp_generation, lsp_epoch; struct stat stamp; } Doc;
typedef struct { Doc d[MAX]; int n, active, serial; bool opening,saving,sidebar,inspector,dark,closing; float split; char path[PATH], msg[160], query[128]; } State;
static State a;
static char root[PATH]=".", filter[128], search[128];
static bool folder_picker, search_panel, find_pending, palette, initialized;
static bool show_open_editors=false, show_filter=false,advanced_mode=false,sidebar_right=false;
static AdvView *adv_views[MAX];
static int indent=2;
static Job job;
static cui_terminal_buffer console;
static char console_text[256*1024];
static cui_terminal_line console_lines[4096];
static size_t console_seen;
static bool console_ready;
static void console_sync(void){if(console_ready&&job.len>console_seen){cui_terminal_write(&console,job.output+console_seen,(int)(job.len-console_seen));console_seen=job.len;}}
static bool output_panel, minimap=true, command_panel, quick_open,interactive_terminal;
static PreviewWorker preview_worker;
static bool preview_picker, preview_dialog, preview_busy, markdown_open, diff_open, git_commit_open, git_branch_open;
static char preview_path[PATH], preview_text[PREVIEW_CAP], diff_before[CAP], git_message[512], git_branch[128];
static int preview_kind, markdown_id, diff_id, diff_current=-1;
static bool diff_split=true;
static float font_size=15;
static int icon_size=FOLIO_UI_RAIL_ICON_SIZE, ui_size=14, terminal_size=13;
static bool settings_open, replace_open, commands_open, split_open, complete_open;
static int split_id; static float editor_split=.5f;
static char replacement[256], session_path[PATH], legacy_session_path[PATH];
static char recovery_dir[PATH];
static bool session_save_disabled;
static unsigned long long session_signature;
static unsigned long long last_session_autosave_ms;
static char edit_backup[CAP]; static int backup_id; static bool backup_dirty;
static time_t last_watch;
static bool select_pending;
static char completions[64][80];static int completion_count,completion_id;static size_t completion_start,completion_end;
static char setting_path[PATH];
static Theme theme;
static char theme_path[PATH], theme_io[PATH];
static bool theme_open,theme_import,theme_export;
static bool intelligence_open, problems_open, lsp_enabled, lsp_result_open, rename_open, rename_review;
static char rename_name[128];
typedef struct {int id;unsigned long generation;char *after;} RenameTarget;
static RenameTarget rename_targets[MAX];static int rename_count;
static void rename_clear(void){for(int i=0;i<rename_count;i++)free(rename_targets[i].after);rename_count=0;rename_review=false;}
typedef struct {Lsp *ctx;char tool[64];unsigned long epoch;} ServerSlot;
#define SERVER_MAX 6
static ServerSlot server_slots[SERVER_MAX];
static Lsp server_empty,*server_active=&server_empty,*pending_server;
static unsigned long server_epoch;
#define server (*server_active)
static int pending_id,pending_doc,pending_kind,pending_version,pending_cursor;
static time_t pending_since;
static char trusted_root[PATH];
static json_object *language_result;
static GitGraph git_graph; static Job graph_job; static bool graph_open,graph_busy; static int graph_selected=-1; static Job git_info; static bool git_info_busy; static char graph_root[PATH]; static char graph_error[128];
static unsigned long graph_generation,git_info_generation;
static FolioResultTag graph_tag,git_info_tag;
static void git_panel_refresh(void);
static SemanticSpan semantic_spans[8192]; static size_t semantic_count; static int semantic_doc,semantic_version; static unsigned long semantic_generation,semantic_epoch; static bool semantic_enabled=true;
static char server_root[PATH],server_tool[64];
static char synced[CAP];
static int synced_id;
static unsigned long long last_edit_ms, last_sync_check_ms;
static bool perf_profile, perf_focus;
static double perf_editor_ms;
static double perf_now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*1000.0+t.tv_nsec/1000000.0;}
static unsigned long long monotonic_ms(void){struct timespec ts;if(clock_gettime(CLOCK_MONOTONIC,&ts))return 0;return (unsigned long long)ts.tv_sec*1000u+(unsigned long long)ts.tv_nsec/1000000u;}

static void persist_theme(void){if(theme_path[0])theme_save(&theme,theme_path);}
static void choose_theme(cui_ctx*ui,int i){theme_builtin(&theme,i);a.dark=theme.dark;cui_set_theme(ui,a.dark?CUI_THEME_DARK:CUI_THEME_LIGHT);persist_theme();}

static int clamp(int n,int lo,int hi){return n<lo?lo:n>hi?hi:n;}
typedef struct {const char *label; cui_key_combo combo;} Binding;
static Binding bindings[]={ {"New document",{CUI_MOD_PRIMARY,CUI_KEY_N}},{"Open file",{CUI_MOD_PRIMARY,CUI_KEY_O}},{"Save",{CUI_MOD_PRIMARY,CUI_KEY_S}},{"Close tab",{CUI_MOD_PRIMARY,CUI_KEY_W}},{"Quick open",{CUI_MOD_PRIMARY,CUI_KEY_P}},{"Toggle sidebar",{CUI_MOD_PRIMARY,CUI_KEY_B}},{"Replace",{CUI_MOD_PRIMARY,CUI_KEY_H}},{"Completion",{CUI_MOD_PRIMARY,CUI_KEY_SPACE}},{"Go to definition",{0,CUI_KEY_F12}},{"Hover information",{CUI_MOD_PRIMARY,CUI_KEY_I}},{"Command palette",{CUI_MOD_PRIMARY|CUI_MOD_SHIFT,CUI_KEY_P}}};
#define BIND_COUNT (sizeof bindings/sizeof bindings[0])
static cui_key_combo defaults[BIND_COUNT]; static char keys_path[PATH];
static bool parse_int_token(const char **cursor, int *out)
{
    char *end;
    long value;

    while (**cursor == ' ' || **cursor == '\t' || **cursor == '\r' ||
           **cursor == '\n')
        (*cursor)++;
    if (!**cursor)
        return false;
    errno = 0;
    value = strtol(*cursor, &end, 10);
    if (errno || end == *cursor || value < INT_MIN || value > INT_MAX)
        return false;
    if (*end && *end != ' ' && *end != '\t' && *end != '\r' && *end != '\n')
        return false;
    *cursor = end;
    *out = (int)value;
    return true;
}

static bool only_whitespace(const char *p)
{
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
        p++;
    return *p == '\0';
}

static void keys_load(void)
{
    const char *home;
    char buf[512];
    const char *cursor = buf;
    int written;

    for (size_t i = 0; i < BIND_COUNT; i++)
        defaults[i] = bindings[i].combo;
    home = getenv("HOME");
    if (!home)
        return;
    written = snprintf(keys_path, sizeof keys_path, "%s/.folio-keybindings", home);
    if (written < 0 || written >= PATH) {
        keys_path[0] = 0;
        return;
    }
    if (read_text(keys_path, buf, sizeof buf))
        return;
    for (size_t i = 0; i < BIND_COUNT; i++) {
        int mods, key;
        bool duplicate = false;
        if (!parse_int_token(&cursor, &mods) ||
            !parse_int_token(&cursor, &key))
            break;
        if (mods < 0 || mods > 15 || key <= 0 || key >= CUI_KEY_COUNT ||
            (!mods && (key < CUI_KEY_F1 || key > CUI_KEY_F12)))
            continue;
        for (size_t j = 0; j < BIND_COUNT; j++) {
            if (j != i && bindings[j].combo.mods == mods &&
                (int)bindings[j].combo.key == key)
                duplicate = true;
        }
        if (!duplicate)
            bindings[i].combo = (cui_key_combo){mods, key};
    }
}

static void keys_save(void){if(!keys_path[0])return;char b[512];size_t n=0;for(size_t i=0;i<BIND_COUNT;i++){int w=snprintf(b+n,sizeof b-n,"%d %d\n",bindings[i].combo.mods,(int)bindings[i].combo.key);if(w<0||(size_t)w>=sizeof b-n)return;n+=(size_t)w;}atomic_save(keys_path,b);}
static bool key_action(cui_ctx*ui,int i){return cui_shortcut(ui,bindings[i].combo.mods,bindings[i].combo.key);}
static void settings_load(void)
{
    const char *home = getenv("HOME");
    char buf[512];
    const char *cursor = buf;
    int values[10] = {0};
    int count = 0;
    int written;

    if (!home)
        return;
    written = snprintf(setting_path, sizeof setting_path,
                       "%s/.folio-settings", home);
    if (written < 0 || written >= PATH) {
        setting_path[0] = 0;
        return;
    }
    if (read_text(setting_path, buf, sizeof buf))
        return;
    while (count < 10 && parse_int_token(&cursor, &values[count]))
        count++;
    if (count < 8 || !only_whitespace(cursor) ||
        (values[0] != 1 && values[0] != 2))
        return;
    a.dark = values[1] != 0;
    icon_size = clamp(values[2], 16, 40);
    ui_size = clamp(values[3], 10, 20);
    font_size = (float)clamp(values[4], 9, 32);
    terminal_size = clamp(values[5], 9, 28);
    indent = values[6] == 2 ? 2 : 4;
    minimap = values[7] != 0;
    advanced_mode = count > 8 && values[8] != 0;
    sidebar_right = count > 9 && values[9] != 0;
}

static void settings_save(void){if(!setting_path[0])return;char b[128];snprintf(b,sizeof b,"2 %d %d %d %d %d %d %d %d %d\n",a.dark,icon_size,ui_size,(int)font_size,terminal_size,indent,minimap,advanced_mode,sidebar_right);if(atomic_save(setting_path,b))snprintf(a.msg,sizeof a.msg,"Could not save settings");}
static void toggle_theme(cui_ctx *ui){choose_theme(ui,a.dark?1:0);settings_save();}

static int goto_line;
static char quick_query[128];
static char command[512], build_path[PATH];
static float vertical_split=.72f;
static int run_after_build;

static void status(const char *s);
static void run_job(char *const args[],const char *cwd){if(job_start(&job,cwd,args)){run_after_build=0;status("Cannot start command (already running?)");}else {console_seen=0;interactive_terminal=false;output_panel=true;status("Running command");}}

#define ENTRY_MAX 1200
#define TREE_DEPTH 12
typedef struct {char name[256],path[PATH];bool folder;int depth;} Entry;
static Entry entries[ENTRY_MAX];static int entry_count;static char cached_root[PATH];
static char expanded[128][PATH];static int expanded_count;
static bool is_expanded(const char*p){for(int i=0;i<expanded_count;i++)if(!strcmp(expanded[i],p))return true;return false;}
static void toggle_folder(const char*p){for(int i=0;i<expanded_count;i++)if(!strcmp(expanded[i],p)){memmove(expanded[i],expanded[i+1],(size_t)(expanded_count-i-1)*PATH);expanded_count--;cached_root[0]=0;return;}if(expanded_count<128){strcpy(expanded[expanded_count++],p);cached_root[0]=0;}}
static int entry_cmp(const void *a,const void*b){const Entry*x=a,*y=b;if(x->folder!=y->folder)return y->folder-x->folder;return strcasecmp(x->name,y->name);}
static void scan_tree(const char*dirpath,int depth){if(depth>=TREE_DEPTH||entry_count>=ENTRY_MAX)return;DIR*dir=opendir(dirpath);if(!dir)return;size_t capacity=32;Entry*local=malloc(capacity*sizeof *local);if(!local){closedir(dir);return;}int count=0;struct dirent*e;while((e=readdir(dir))&&count<ENTRY_MAX){if(!strcmp(e->d_name,".")||!strcmp(e->d_name,".."))continue;if((size_t)count==capacity){size_t next=capacity*2;if(next>ENTRY_MAX)next=ENTRY_MAX;Entry*tmp=realloc(local,next*sizeof *local);if(!tmp)break;local=tmp;capacity=next;}Entry*x=&local[count];int n=snprintf(x->path,sizeof x->path,"%s/%s",dirpath,e->d_name);if(n<0||n>=PATH)continue;struct stat st;if(lstat(x->path,&st)||(!S_ISDIR(st.st_mode)&&!S_ISREG(st.st_mode)))continue;snprintf(x->name,sizeof x->name,"%s",e->d_name);x->folder=S_ISDIR(st.st_mode);x->depth=depth;count++;}closedir(dir);qsort(local,count,sizeof *local,entry_cmp);for(int i=0;i<count&&entry_count<ENTRY_MAX;i++){entries[entry_count++]=local[i];if(local[i].folder&&is_expanded(local[i].path))scan_tree(local[i].path,depth+1);}free(local);}
static void scan_folder(void){entry_count=0;snprintf(cached_root,sizeof cached_root,"%s",root);scan_tree(root,0);}
#define INDEX_MAX 5000
static char *index_paths[INDEX_MAX];static int index_count;static bool index_limited;
static void index_walk(const char *path,int depth){if(depth>=12||index_count>=INDEX_MAX){index_limited=true;return;}DIR*d=opendir(path);if(!d)return;struct dirent*e;while((e=readdir(d))){if(index_count>=INDEX_MAX){index_limited=true;break;}if(!strcmp(e->d_name,".")||!strcmp(e->d_name,"..")||!strcmp(e->d_name,".git")||!strcmp(e->d_name,"node_modules")||!strcmp(e->d_name,"build")||!strcmp(e->d_name,"_deps"))continue;char p[PATH];int n=snprintf(p,sizeof p,"%s/%s",path,e->d_name);if(n<0||n>=PATH)continue;struct stat st;if(lstat(p,&st))continue;if(S_ISDIR(st.st_mode))index_walk(p,depth+1);else if(S_ISREG(st.st_mode)){char *copy=strdup(p);if(!copy){index_limited=true;break;}index_paths[index_count++]=copy;}}closedir(d);}
static void index_clear(void){for(int i=0;i<index_count;i++){free(index_paths[i]);index_paths[i]=NULL;}index_count=0;}
static void index_refresh(void){index_clear();index_limited=false;index_walk(root,0);}
static const char *names[]={"Auto","C","C++","Python","JavaScript","TypeScript","Rust","Go","JSON","Shell","HTML","CSS","Markdown","Java","PHP","Ruby","Lua","SQL","YAML","NIX","Plain text"};
static const char *modes[]={"text","c","cpp","python","js","ts","rust","go","json","shell","text","text","text","text","text","text","text","sql","text","text","text"};
static const char *base(const char *s){const char *p=strrchr(s,'/');return p?p+1:s;}
static void status(const char *s){snprintf(a.msg,sizeof a.msg,"%s",s);}
static Doc *current(void){return a.n?&a.d[a.active]:NULL;}
static void number_setting(cui_ctx*ui,const char*label,int *n,int lo,int hi);
/* Assistant UI state. Provider/TLS/credential work is confined to
 * folio-assistant-host; this code builds an explicit context manifest,
 * polls bounded helper IPC, and reviews structured edit proposals before
 * applying selected hunks to in-memory buffers. */
static FolioAssistantProfile assistant_profile;
static char assistant_profile_path[PATH], assistant_helper_path[PATH];
static bool assistant_open, assistant_include_selection=true;
static bool assistant_include_file, assistant_include_open_files;
static bool assistant_include_diagnostics;
static bool assistant_reviewed, assistant_preview_open;
static FolioAssistantMode assistant_mode;
static char assistant_prompt[16384];
static FolioAssistantClient assistant_client;
static unsigned long assistant_generation;
static int assistant_selection_doc;
static size_t assistant_selection_start, assistant_selection_end;
static unsigned long assistant_selection_generation;
static FolioAssistantAttachment assistant_attachments[MAX+2];
static size_t assistant_attachment_count, assistant_context_bytes;
static char assistant_manifest_error[192];
static char assistant_diagnostics_text[32768];
static char *assistant_preview_text;
static char assistant_consent_key[65];
static char assistant_settings_status[256];
static FolioAssistantEditTarget assistant_targets[FOLIO_ASSISTANT_MAX_ATTACHMENTS];
static size_t assistant_target_count;
static FolioAssistantEditProposal assistant_proposal;
static bool assistant_proposal_selected[FOLIO_ASSISTANT_MAX_EDITS];
static bool assistant_proposal_ready, assistant_proposal_preflight_dirty;
static char assistant_proposal_error[256];
static char assistant_proposal_preflight_error[256];
static char *assistant_proposal_diff;
static unsigned long assistant_proposal_request_generation;
static unsigned long assistant_proposal_parsed_generation;
typedef struct {int id;unsigned long generation;bool exists;} AssistantProposalCache;
static AssistantProposalCache assistant_proposal_cache[MAX];
static size_t assistant_proposal_cache_count;
typedef struct {int id;unsigned long after_generation;bool dirty_before;char *before;} AssistantUndo;
static AssistantUndo assistant_undo[MAX];
static size_t assistant_undo_count;

static Doc *assistant_doc_by_id(int id){
    for(int i=0;i<a.n;i++)if(a.d[i].id==id)return &a.d[i];
    return NULL;
}
static void assistant_clear_proposal(void){
    folio_assistant_edit_proposal_free(&assistant_proposal);
    free(assistant_proposal_diff);assistant_proposal_diff=NULL;
    assistant_proposal_ready=false;assistant_proposal_error[0]=0;
    assistant_proposal_preflight_error[0]=0;
    assistant_proposal_cache_count=0;
    memset(assistant_proposal_selected,0,sizeof assistant_proposal_selected);
}
static void assistant_clear_undo(void){
    for(size_t i=0;i<assistant_undo_count;i++)free(assistant_undo[i].before);
    assistant_undo_count=0;
}
static void assistant_refresh_helper(void){
    if(folio_assistant_helper_path(assistant_helper_path,sizeof assistant_helper_path))assistant_helper_path[0]=0;
}
static void assistant_init(void){
    folio_assistant_profile_defaults(&assistant_profile);
    folio_assistant_client_init(&assistant_client);
    if(!folio_assistant_profile_default_path(assistant_profile_path,sizeof assistant_profile_path)){
        int rc=folio_assistant_profile_load(assistant_profile_path,&assistant_profile);
        if(rc<0)snprintf(assistant_settings_status,sizeof assistant_settings_status,"Assistant profile file is malformed; it was not loaded");
    }
    assistant_refresh_helper();
}
static bool assistant_configured(void){
    return assistant_profile.configured&&!folio_assistant_profile_validate(&assistant_profile,NULL,0);
}
static bool assistant_available(void){return assistant_configured()&&assistant_helper_path[0];}
static const char *assistant_attachment_path(Doc*d){
    const char *path=d->path[0]?d->path:d->name;size_t root_len=strlen(root);
    if(root_len&&!strncmp(path,root,root_len)&&path[root_len]=='/')return path+root_len+1;
    return path;
}
static size_t assistant_snapshots(FolioAssistantDocumentSnapshot *out){
    for(int i=0;i<a.n;i++){
        Doc*d=&a.d[i];
        out[i]=(FolioAssistantDocumentSnapshot){d->id,d->generation,assistant_attachment_path(d),d->code,strlen(d->code),CAP};
    }
    return (size_t)a.n;
}
static void assistant_refresh_proposal_diff(void){
    FolioAssistantDocumentSnapshot docs[MAX];size_t count=assistant_snapshots(docs);
    free(assistant_proposal_diff);
    assistant_proposal_diff=assistant_proposal_ready?folio_assistant_edit_proposal_diff(&assistant_proposal,assistant_proposal_selected,docs,count):NULL;
}
static void assistant_refresh_preflight(bool force){
    if(!assistant_proposal_ready)return;
    AssistantProposalCache cache[MAX];size_t cache_count=0;
    for(size_t i=0;i<assistant_proposal.edit_count;i++){
        if(!assistant_proposal_selected[i])continue;
        int id=(int)assistant_proposal.edits[i].document_id;bool seen=false;
        for(size_t j=0;j<cache_count;j++)if(cache[j].id==id)seen=true;
        if(!seen&&cache_count<MAX){
            Doc*d=assistant_doc_by_id(id);
            cache[cache_count++]=(AssistantProposalCache){id,d?d->generation:0,d!=NULL};
        }
    }
    bool same=cache_count==assistant_proposal_cache_count;
    if(same)for(size_t i=0;i<cache_count;i++){
        if(cache[i].id!=assistant_proposal_cache[i].id||cache[i].generation!=assistant_proposal_cache[i].generation||cache[i].exists!=assistant_proposal_cache[i].exists)same=false;
    }
    if(!force&&!assistant_proposal_preflight_dirty&&same)return;
    FolioAssistantDocumentSnapshot docs[MAX];size_t count=assistant_snapshots(docs);
    assistant_proposal_preflight_error[0]=0;
    folio_assistant_edit_proposal_preflight(&assistant_proposal,assistant_proposal_selected,assistant_targets,assistant_target_count,docs,count,assistant_proposal_preflight_error,sizeof assistant_proposal_preflight_error);
    memcpy(assistant_proposal_cache,cache,sizeof cache);
    assistant_proposal_cache_count=cache_count;
    assistant_proposal_preflight_dirty=false;
}
static void assistant_parse_completed(void){
    if(assistant_client.state!=FOLIO_ASSISTANT_CLIENT_DONE||assistant_client.mode!=FOLIO_ASSISTANT_MODE_EDIT_PROPOSAL||assistant_client.generation!=assistant_proposal_request_generation||assistant_proposal_parsed_generation==assistant_client.generation)return;
    assistant_proposal_parsed_generation=assistant_client.generation;
    assistant_clear_proposal();
    if(assistant_client.incomplete||strcmp(assistant_client.finish_reason,"stop")){
        snprintf(assistant_proposal_error,sizeof assistant_proposal_error,"Edit proposal was incomplete; nothing can be applied");
        return;
    }
    if(folio_assistant_edit_proposal_parse(assistant_client.response?assistant_client.response:"",assistant_client.response_len,&assistant_proposal,assistant_proposal_error,sizeof assistant_proposal_error)){
        if(!assistant_proposal_error[0])snprintf(assistant_proposal_error,sizeof assistant_proposal_error,"Assistant returned a malformed edit proposal");
        return;
    }
    assistant_proposal_ready=true;
    for(size_t i=0;i<assistant_proposal.edit_count;i++)assistant_proposal_selected[i]=true;
    assistant_proposal_preflight_dirty=true;
    assistant_refresh_preflight(true);
    assistant_refresh_proposal_diff();
    status(assistant_proposal.edit_count?"Assistant edit proposal ready for review":"Assistant proposed no edits");
}
static void assistant_tick(void){
    if(folio_assistant_client_active(&assistant_client))folio_assistant_client_poll(&assistant_client);
    if(!folio_assistant_client_active(&assistant_client)&&assistant_client.pid)folio_assistant_client_close(&assistant_client);
    assistant_parse_completed();
}
static void assistant_rebuild_manifest(void){
    Doc*d=current();size_t total=0;assistant_attachment_count=0;assistant_context_bytes=0;assistant_manifest_error[0]=0;
    if(assistant_include_selection&&d&&assistant_selection_doc==d->id&&assistant_selection_generation==d->generation&&assistant_selection_end>assistant_selection_start&&assistant_selection_end<=strlen(d->code)){
        FolioAssistantAttachment*at=&assistant_attachments[assistant_attachment_count];
        if(!folio_assistant_attachment_init(at,"selection",FOLIO_ASSISTANT_ATTACHMENT_SELECTION,assistant_attachment_path(d),assistant_selection_start,assistant_selection_end,d->generation,d->code+assistant_selection_start,assistant_selection_end-assistant_selection_start)&&!folio_assistant_attachment_set_document(at,d->id,d->code,strlen(d->code))){assistant_attachment_count++;total+=at->bytes;}
    }
    if(assistant_include_open_files){
        for(int i=0;i<a.n&&assistant_attachment_count<MAX+2;i++){
            Doc*doc=&a.d[i];char id[64];snprintf(id,sizeof id,"doc-%d",doc->id);
            FolioAssistantAttachment*at=&assistant_attachments[assistant_attachment_count];
            size_t len=strlen(doc->code);
            if(!folio_assistant_attachment_init(at,id,FOLIO_ASSISTANT_ATTACHMENT_FILE,assistant_attachment_path(doc),0,len,doc->generation,doc->code,len)&&!folio_assistant_attachment_set_document(at,doc->id,doc->code,len)){assistant_attachment_count++;total+=at->bytes;}
        }
    }else if(assistant_include_file&&d){
        size_t len=strlen(d->code);FolioAssistantAttachment*at=&assistant_attachments[assistant_attachment_count];
        if(!folio_assistant_attachment_init(at,"current-file",FOLIO_ASSISTANT_ATTACHMENT_FILE,assistant_attachment_path(d),0,len,d->generation,d->code,len)&&!folio_assistant_attachment_set_document(at,d->id,d->code,len)){assistant_attachment_count++;total+=at->bytes;}
    }
    if(assistant_include_diagnostics&&d&&lsp_enabled&&synced_id==d->id&&server.count>0&&assistant_attachment_count<MAX+2){
        size_t used=0;assistant_diagnostics_text[0]=0;
        for(int i=0;i<server.count;i++){Diagnostic*x=&server.diag[i];int written=snprintf(assistant_diagnostics_text+used,sizeof assistant_diagnostics_text-used,"%s %d:%d-%d:%d %s\n",x->severity==1?"Error":x->severity==2?"Warning":"Info",x->line+1,x->col+1,x->end_line+1,x->end_col+1,x->text);if(written<0||(size_t)written>=sizeof assistant_diagnostics_text-used){used=sizeof assistant_diagnostics_text-1;break;}used+=(size_t)written;}
        FolioAssistantAttachment*at=&assistant_attachments[assistant_attachment_count];
        if(!folio_assistant_attachment_init(at,"diagnostics",FOLIO_ASSISTANT_ATTACHMENT_DIAGNOSTICS,assistant_attachment_path(d),0,used,d->generation,assistant_diagnostics_text,used)){assistant_attachment_count++;total+=at->bytes;}
    }
    assistant_context_bytes=total;
    if(total>(size_t)assistant_profile.context_bytes)snprintf(assistant_manifest_error,sizeof assistant_manifest_error,"Context is %zu bytes; profile limit is %d bytes. Nothing will be truncated silently.",total,assistant_profile.context_bytes);
}
static void assistant_update_consent_key(void){
    size_t cap=strlen(root)+strlen(assistant_profile.base_url)+strlen(assistant_profile.model)+strlen(assistant_prompt)+4096;
    for(size_t i=0;i<assistant_attachment_count;i++)cap+=strlen(assistant_attachments[i].id)+strlen(assistant_attachments[i].path)+384;
    char *material=malloc(cap);if(!material){assistant_reviewed=false;return;}
    size_t used=0;char hash[65];
    int written=snprintf(material,cap,"%s\n%s\n%s\n%s\n%s\n",root,folio_assistant_mode_name(assistant_mode),assistant_profile.base_url,assistant_profile.model,assistant_prompt);
    if(written<0||(size_t)written>=cap){free(material);assistant_reviewed=false;return;}
    used=(size_t)written;
    for(size_t i=0;i<assistant_attachment_count;i++){
        FolioAssistantAttachment*at=&assistant_attachments[i];
        written=snprintf(material+used,cap-used,"%s:%d:%lld:%s:%zu-%zu:%lu:%s:%s\n",at->id,(int)at->kind,at->document_id,at->path,at->start,at->end,at->generation,at->sha256,at->base_sha256);
        if(written<0||(size_t)written>=cap-used){free(material);assistant_reviewed=false;return;}
        used+=(size_t)written;
    }
    folio_assistant_sha256_hex(material,used,hash);free(material);
    if(strcmp(hash,assistant_consent_key)){snprintf(assistant_consent_key,sizeof assistant_consent_key,"%s",hash);assistant_reviewed=false;}
}
static void assistant_build_preview(void){
    FolioAssistantRequest request;char endpoint[1024];char *payload=NULL;
    memset(&request,0,sizeof request);request.profile=assistant_profile;request.mode=assistant_mode;request.prompt=assistant_prompt;
    request.attachment_count=assistant_attachment_count;
    for(size_t i=0;i<assistant_attachment_count;i++)request.attachments[i]=assistant_attachments[i];
    payload=folio_assistant_build_provider_payload(&request);
    if(folio_assistant_endpoint(&assistant_profile,false,endpoint,sizeof endpoint))snprintf(endpoint,sizeof endpoint,"%s",assistant_profile.base_url);
    free(assistant_preview_text);assistant_preview_text=NULL;
    if(!payload){assistant_preview_text=strdup("Could not build the exact provider request preview. Check the assistant profile.");return;}
    size_t cap=strlen(endpoint)+strlen(payload)+256;
    assistant_preview_text=malloc(cap);
    if(assistant_preview_text)snprintf(assistant_preview_text,cap,"POST %s\nContent-Type: application/json\nAuthorization header omitted from preview\n\n%s\n",endpoint,payload);
    free(payload);
}
static void assistant_send(void){
    assistant_rebuild_manifest();assistant_update_consent_key();
    if(!assistant_available()){status("Assistant helper or profile is not configured");return;}
    if(!assistant_prompt[0]){status("Enter an assistant prompt");return;}
    if(assistant_manifest_error[0]){status(assistant_manifest_error);return;}
    FolioAssistantEditTarget targets[FOLIO_ASSISTANT_MAX_ATTACHMENTS];size_t target_count=0;char error[192]="";
    if(assistant_mode==FOLIO_ASSISTANT_MODE_EDIT_PROPOSAL&&(folio_assistant_edit_targets_from_attachments(assistant_attachments,assistant_attachment_count,targets,FOLIO_ASSISTANT_MAX_ATTACHMENTS,&target_count,error,sizeof error)||!target_count)){
        status(error[0]?error:"Attach a selection, current file, or open files for edit proposals");return;
    }
    if(!folio_assistant_profile_is_loopback(&assistant_profile)&&!assistant_reviewed){status("Review the exact context before sending to a remote provider");return;}
    assistant_generation++;
    if(folio_assistant_client_start(&assistant_client,assistant_helper_path,assistant_generation,assistant_mode,&assistant_profile,assistant_prompt,assistant_attachments,assistant_attachment_count)){
        status(assistant_client.error[0]?assistant_client.error:"Could not start assistant");return;
    }
    assistant_clear_proposal();
    memcpy(assistant_targets,targets,sizeof targets);assistant_target_count=target_count;
    assistant_proposal_request_generation=assistant_generation;
    assistant_proposal_parsed_generation=0;
    status(assistant_mode==FOLIO_ASSISTANT_MODE_EDIT_PROPOSAL?"Edit proposal requested":"Assistant request sent");
}
static void assistant_apply_proposal(void){
    assistant_refresh_preflight(true);
    size_t selected=0;for(size_t i=0;i<assistant_proposal.edit_count;i++)if(assistant_proposal_selected[i])selected++;
    if(!assistant_proposal_ready||!selected){status("No assistant edits selected");return;}
    if(assistant_proposal_preflight_error[0]){status(assistant_proposal_preflight_error);return;}
    AssistantUndo undo[MAX];size_t undo_count=0;
    for(size_t i=0;i<assistant_proposal.edit_count;i++){
        if(!assistant_proposal_selected[i])continue;
        int id=(int)assistant_proposal.edits[i].document_id;bool seen=false;
        for(size_t j=0;j<undo_count;j++)if(undo[j].id==id)seen=true;
        if(seen)continue;
        Doc*d=assistant_doc_by_id(id);
        if(!d||undo_count>=MAX){for(size_t j=0;j<undo_count;j++)free(undo[j].before);status("Assistant edit proposal is stale");return;}
        undo[undo_count]=(AssistantUndo){id,0,d->dirty,strdup(d->code)};
        if(!undo[undo_count].before){for(size_t j=0;j<undo_count;j++)free(undo[j].before);status("Out of memory applying assistant edits");return;}
        undo_count++;
    }
    FolioAssistantMutableDocument docs[MAX];
    for(int i=0;i<a.n;i++){Doc*d=&a.d[i];docs[i]=(FolioAssistantMutableDocument){d->id,d->generation,assistant_attachment_path(d),d->code,CAP};}
    char error[256]="";
    if(folio_assistant_edit_proposal_apply(&assistant_proposal,assistant_proposal_selected,assistant_targets,assistant_target_count,docs,(size_t)a.n,error,sizeof error)){
        for(size_t i=0;i<undo_count;i++)free(undo[i].before);
        assistant_proposal_preflight_dirty=true;assistant_refresh_preflight(true);
        status(error[0]?error:"Assistant edits could not be applied");return;
    }
    assistant_clear_undo();
    memcpy(assistant_undo,undo,sizeof undo);assistant_undo_count=undo_count;
    for(size_t i=0;i<assistant_undo_count;i++){
        Doc*d=assistant_doc_by_id(assistant_undo[i].id);
        if(d){d->dirty=true;d->generation++;d->revision++;d->cursor=clamp(d->cursor,0,(int)strlen(d->code));assistant_undo[i].after_generation=d->generation;}
    }
    last_edit_ms=monotonic_ms();
    assistant_clear_proposal();
    status("Assistant edits applied to buffers; not saved");
}
static void assistant_undo_proposal(void){
    if(!assistant_undo_count){status("No assistant edit group to undo");return;}
    for(size_t i=0;i<assistant_undo_count;i++){
        Doc*d=assistant_doc_by_id(assistant_undo[i].id);
        if(!d||d->generation!=assistant_undo[i].after_generation){status("Assistant undo refused: a document changed after applying");return;}
    }
    for(size_t i=0;i<assistant_undo_count;i++){
        Doc*d=assistant_doc_by_id(assistant_undo[i].id);
        strcpy(d->code,assistant_undo[i].before);d->dirty=assistant_undo[i].dirty_before;
        d->generation++;d->revision++;d->cursor=clamp(d->cursor,0,(int)strlen(d->code));
    }
    last_edit_ms=monotonic_ms();assistant_clear_undo();
    status("Assistant edits undone");
}
static void assistant_panel(cui_ctx*ui){
    assistant_rebuild_manifest();assistant_update_consent_key();assistant_refresh_preflight(false);
    cui_column(ui,.width=CUI_FILL,.height=CUI_FILL,.bg=CUI_COLOR_SURFACE_MUTED,.pad=14,.gap=10){
        cui_row(ui,.gap=8){cui_heading(ui,"Assistant",2);cui_spacer(ui);if(cui_button(ui,"Close",.icon=CUI_ICON_X,.variant=CUI_BUTTON_GHOST))assistant_open=false;}
        cui_textf(ui,"%s  /  %s",assistant_profile.name,assistant_profile.model);
        cui_row(ui,.gap=8){
            if(cui_button(ui,"Ask",.variant=assistant_mode==FOLIO_ASSISTANT_MODE_READ_ONLY?CUI_BUTTON_PRIMARY:CUI_BUTTON_OUTLINE))assistant_mode=FOLIO_ASSISTANT_MODE_READ_ONLY;
            if(cui_button(ui,"Propose edits",.variant=assistant_mode==FOLIO_ASSISTANT_MODE_EDIT_PROPOSAL?CUI_BUTTON_PRIMARY:CUI_BUTTON_OUTLINE))assistant_mode=FOLIO_ASSISTANT_MODE_EDIT_PROPOSAL;
        }
        cui_secondary(ui,assistant_mode==FOLIO_ASSISTANT_MODE_EDIT_PROPOSAL?"Proposals are reviewed as a diff and never saved automatically. No tools.":folio_assistant_profile_is_loopback(&assistant_profile)?"Local loopback endpoint. Read-only; no tools or edits.":"Remote endpoint. Read-only; no tools or edits. Provider retention applies.");
        cui_textarea(ui,"assistant-prompt",assistant_prompt,sizeof assistant_prompt,.placeholder=assistant_mode==FOLIO_ASSISTANT_MODE_EDIT_PROPOSAL?"Describe the edit to propose...":"Ask about the selected code...",.height=110);
        cui_text(ui,"Context attachments",.font=CUI_FONT_MEDIUM);
        Doc*d=current();bool has_selection=d&&assistant_selection_doc==d->id&&assistant_selection_generation==d->generation&&assistant_selection_end>assistant_selection_start;
        if(has_selection)cui_checkbox(ui,"Current selection",&assistant_include_selection);else cui_secondary(ui,"No current selection");
        cui_checkbox(ui,"Current file",&assistant_include_file);
        cui_checkbox(ui,"All open files",&assistant_include_open_files);
        if(d&&lsp_enabled&&synced_id==d->id&&server.count>0)cui_checkbox(ui,"Current diagnostics",&assistant_include_diagnostics);
        if(assistant_attachment_count==0)cui_secondary(ui,"Manifest: prompt only");
        cui_scroll(ui,.id="assistant-manifest",.height=CUI_PX(74),.gap=2){
            for(size_t i=0;i<assistant_attachment_count;i++){FolioAssistantAttachment*at=&assistant_attachments[i];cui_textf(ui,"%s  %s  %zu bytes  %.12s",folio_assistant_attachment_kind_name(at->kind),at->path,at->bytes,at->sha256);}
        }
        cui_textf(ui,"Context: %zu / %d bytes  Output limit: %d bytes",assistant_context_bytes,assistant_profile.context_bytes,assistant_profile.output_bytes);
        if(assistant_manifest_error[0])cui_text(ui,assistant_manifest_error,.color=CUI_RGB(0xef7777));
        cui_row(ui,.gap=8){
            if(cui_button(ui,"Preview exact context",.icon=CUI_ICON_EYE)){assistant_build_preview();assistant_preview_open=true;}
            if(folio_assistant_client_active(&assistant_client)){if(cui_button(ui,"Cancel",.icon=CUI_ICON_SQUARE,.variant=CUI_BUTTON_DANGER))folio_assistant_client_cancel(&assistant_client);}
            else if(cui_button(ui,assistant_mode==FOLIO_ASSISTANT_MODE_EDIT_PROPOSAL?"Request proposal":"Send",.icon=CUI_ICON_SEND,.variant=CUI_BUTTON_PRIMARY))assistant_send();
        }
        if(!folio_assistant_profile_is_loopback(&assistant_profile))cui_checkbox(ui,"I reviewed the exact context for this request",&assistant_reviewed);
        if(assistant_client.status[0])cui_secondary(ui,assistant_client.status);
        if(assistant_client.has_usage)cui_textf(ui,"Usage: %lld input / %lld output tokens",assistant_client.input_tokens,assistant_client.output_tokens);
        if(assistant_undo_count&&cui_button(ui,"Undo assistant edits",.icon=CUI_ICON_UNDO_2))assistant_undo_proposal();
        if(assistant_proposal_ready){
            cui_text(ui,"Edit proposal",.font=CUI_FONT_MEDIUM);
            cui_secondary(ui,assistant_proposal.summary);
            if(assistant_proposal_preflight_error[0])cui_text(ui,assistant_proposal_preflight_error,.color=CUI_RGB(0xef7777));
            else if(assistant_proposal.edit_count)cui_secondary(ui,"Preflight passed. Apply changes buffers only; nothing is saved.");
            cui_scroll(ui,.id="assistant-edit-selection",.height=CUI_PX(110),.gap=3){
                for(size_t i=0;i<assistant_proposal.edit_count;i++){
                    FolioAssistantEdit*e=&assistant_proposal.edits[i];char label[640];
                    snprintf(label,sizeof label,"%s  bytes %zu-%zu  %s",e->path,e->start,e->end,e->rationale);
                    bool before=assistant_proposal_selected[i];
                    cui_push_id_int(ui,20000+(int)i);
                    cui_checkbox(ui,label,&assistant_proposal_selected[i]);
                    cui_pop_id(ui);
                    if(before!=assistant_proposal_selected[i]){assistant_proposal_preflight_dirty=true;assistant_refresh_preflight(true);assistant_refresh_proposal_diff();}
                }
            }
            cui_row(ui,.gap=8){
                if(cui_button(ui,"Apply selected edits",.icon=CUI_ICON_CHECK,.variant=CUI_BUTTON_PRIMARY))assistant_apply_proposal();
                if(cui_button(ui,"Reject proposal",.icon=CUI_ICON_X))assistant_clear_proposal();
            }
            if(assistant_proposal_diff)cui_code_editor(ui,"assistant-proposal-diff",assistant_proposal_diff,strlen(assistant_proposal_diff)+1,.read_only=true,.height=-1,.lang="text",.size=12,.no_line_numbers=true);
        }else if(assistant_proposal_error[0]){
            cui_text(ui,assistant_proposal_error,.color=CUI_RGB(0xef7777));
            if(assistant_client.response&&assistant_client.response_len)cui_code_editor(ui,"assistant-response",assistant_client.response,assistant_client.response_cap,.read_only=true,.height=-1,.lang="text",.size=12,.no_line_numbers=true);
        }else if(assistant_client.response&&assistant_client.response_len)cui_code_editor(ui,"assistant-response",assistant_client.response,assistant_client.response_cap,.read_only=true,.height=-1,.lang="text",.size=13,.no_line_numbers=true);
        else cui_secondary(ui,"Response will appear here. Transcripts stay in memory only.");
    }
    cui_dialog(ui,"Exact assistant context",&assistant_preview_open,.width=900){
        if(assistant_preview_text)cui_code_editor(ui,"assistant-context-preview",assistant_preview_text,strlen(assistant_preview_text)+1,.read_only=true,.height=520,.lang="text",.size=12,.no_line_numbers=true);
        cui_dialog_footer(ui){if(cui_button(ui,"Close",.icon=CUI_ICON_X))assistant_preview_open=false;}
    }
}
static void assistant_settings(cui_ctx*ui){
    cui_heading(ui,"Assistant",3);
    cui_secondary(ui,"OpenAI-compatible provider. The optional helper performs networking and credential lookup; Folio never stores the secret.");
    if(assistant_helper_path[0])cui_textf(ui,"Helper: %s",assistant_helper_path);else cui_text(ui,"Helper not installed. Build with FOLIO_ASSISTANT_HOST=ON.",.color=CUI_RGB(0xef7777));
    cui_text(ui,"Profile name");cui_input(ui,"assistant-name",assistant_profile.name,sizeof assistant_profile.name,.placeholder="Local model");
    cui_text(ui,"Base URL (include /v1)");cui_input(ui,"assistant-base-url",assistant_profile.base_url,sizeof assistant_profile.base_url,.placeholder="http://127.0.0.1:11434/v1");
    cui_text(ui,"Model");cui_input(ui,"assistant-model",assistant_profile.model,sizeof assistant_profile.model,.placeholder="model name");
    const char*credential_label=assistant_profile.credential_type==FOLIO_ASSISTANT_CREDENTIAL_ENV?"Credential: environment variable":assistant_profile.credential_type==FOLIO_ASSISTANT_CREDENTIAL_SECRET_SERVICE?"Credential: Secret Service item":"Credential: none";
    if(cui_button(ui,credential_label,.icon=CUI_ICON_LOCK)){assistant_profile.credential_type=(FolioAssistantCredentialType)((assistant_profile.credential_type+1)%3);if(assistant_profile.credential_type==FOLIO_ASSISTANT_CREDENTIAL_NONE)assistant_profile.credential_name[0]=0;}
    if(assistant_profile.credential_type!=FOLIO_ASSISTANT_CREDENTIAL_NONE){cui_text(ui,assistant_profile.credential_type==FOLIO_ASSISTANT_CREDENTIAL_ENV?"Environment-variable name":"Secret Service item name");cui_input(ui,"assistant-credential-name",assistant_profile.credential_name,sizeof assistant_profile.credential_name,.placeholder=assistant_profile.credential_type==FOLIO_ASSISTANT_CREDENTIAL_ENV?"OPENAI_API_KEY":"folio-assistant");}
    if(assistant_profile.credential_type==FOLIO_ASSISTANT_CREDENTIAL_SECRET_SERVICE)cui_secondary(ui,"Create the item with attributes application=folio and item=<name>. Folio stores only the name.");
    int context_kib=assistant_profile.context_bytes/1024,output_kib=assistant_profile.output_bytes/1024,timeout_sec=assistant_profile.timeout_ms/1000;
    number_setting(ui,"Context limit (KiB)",&context_kib,1,256);number_setting(ui,"Output limit (KiB)",&output_kib,1,64);number_setting(ui,"Timeout (seconds)",&timeout_sec,1,120);
    assistant_profile.context_bytes=context_kib*1024;assistant_profile.output_bytes=output_kib*1024;assistant_profile.timeout_ms=timeout_sec*1000;
    if(assistant_profile.base_url[0]&&folio_assistant_profile_is_loopback(&assistant_profile))cui_secondary(ui,"Loopback endpoint: plain HTTP is permitted only for localhost/127.0.0.0/8/::1.");
    cui_row(ui,.gap=8){
        if(cui_button(ui,"Save profile",.icon=CUI_ICON_SAVE,.variant=CUI_BUTTON_PRIMARY)){char error[192]="";if(folio_assistant_profile_validate(&assistant_profile,error,sizeof error))snprintf(assistant_settings_status,sizeof assistant_settings_status,"%s",error);else if(folio_assistant_profile_save(assistant_profile_path,&assistant_profile))snprintf(assistant_settings_status,sizeof assistant_settings_status,"Could not save assistant profile");else{assistant_profile.configured=true;assistant_refresh_helper();snprintf(assistant_settings_status,sizeof assistant_settings_status,"Assistant profile saved");}}
        if(cui_button(ui,"Test profile",.icon=CUI_ICON_CHECK)){char error[192]="";assistant_refresh_helper();if(folio_assistant_profile_validate(&assistant_profile,error,sizeof error))snprintf(assistant_settings_status,sizeof assistant_settings_status,"%s",error);else if(!assistant_helper_path[0])snprintf(assistant_settings_status,sizeof assistant_settings_status,"Assistant helper is not installed");else if(folio_assistant_client_start_test(&assistant_client,assistant_helper_path,&assistant_profile))snprintf(assistant_settings_status,sizeof assistant_settings_status,"%s",assistant_client.error);else snprintf(assistant_settings_status,sizeof assistant_settings_status,"Testing provider profile...");}
        if(cui_button(ui,"Clear profile",.icon=CUI_ICON_TRASH_2)){folio_assistant_profile_clear(assistant_profile_path);folio_assistant_profile_defaults(&assistant_profile);assistant_open=false;assistant_clear_proposal();snprintf(assistant_settings_status,sizeof assistant_settings_status,"Assistant profile cleared");}
    }
    if(folio_assistant_client_active(&assistant_client)||assistant_client.status[0])cui_secondary(ui,assistant_client.status);
    if(assistant_settings_status[0])cui_secondary(ui,assistant_settings_status);
    cui_secondary(ui,"Profile test uses the provider /models endpoint. Edit proposals require review and are never saved automatically. No assistant tools, workspace indexing, or transcript history.");
}
/* Collaboration UI state. Networking, encryption, and CRDT replicas live in
 * folio-collab-host; this code maps explicitly shared documents to local
 * buffers and never saves, commits, or pushes automatically. */
static FolioCollabClient collab_client;
static char collab_helper_path[PATH];
static bool collab_open;
static char collab_display_name[65] = "Folio user";
static char collab_relay_url[256] = "ws://127.0.0.1:8765";
static char collab_join_code[1024];
static char collab_invite_code[1024];
static char collab_room_key[64];
typedef struct {int doc;char id[129];unsigned long sent_generation;} CollabMap;
static CollabMap collab_maps[FOLIO_COLLAB_CLIENT_MAX_DOCS];
static size_t collab_map_count;
static Doc *newdoc(void);
static int collab_pending_join_doc;
static unsigned long long collab_last_presence_ms;
static char collab_status[256];

static bool collab_random_bytes(unsigned char *out, size_t len){
    int fd=open("/dev/urandom",O_RDONLY);size_t done=0;
    if(fd<0)return false;
    while(done<len){ssize_t n=read(fd,out+done,len-done);if(n<=0){close(fd);return false;}done+=(size_t)n;}
    close(fd);return true;
}
static bool collab_random_hex(char *out,size_t cap,size_t bytes){
    static const char hex[]="0123456789abcdef";unsigned char buffer[32];
    if(bytes>sizeof buffer||cap<bytes*2+1||!collab_random_bytes(buffer,bytes))return false;
    for(size_t i=0;i<bytes;i++){out[i*2]=hex[buffer[i]>>4];out[i*2+1]=hex[buffer[i]&15];}
    out[bytes*2]=0;return true;
}
static bool collab_base64(const unsigned char *data,size_t len,char *out,size_t cap,bool url){
    static const char standard[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    static const char urlsafe[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    const char *table=url?urlsafe:standard;size_t pos=0;
    if(cap<((len+2)/3)*4+1)return false;
    for(size_t i=0;i<len;i+=3){unsigned v=(unsigned)data[i]<<16;int remain=(int)(len-i);if(remain>1)v|=(unsigned)data[i+1]<<8;if(remain>2)v|=data[i+2];out[pos++]=table[(v>>18)&63];out[pos++]=table[(v>>12)&63];out[pos++]=remain>1?table[(v>>6)&63]:'=';out[pos++]=remain>2?table[v&63]:'=';}
    out[pos]=0;return true;
}
static void collab_refresh_helper(void){
    if(folio_collab_helper_path(collab_helper_path,sizeof collab_helper_path))collab_helper_path[0]=0;
}
static bool collab_available(void){return collab_helper_path[0]!=0;}
static void collab_init(void){
    const char *user=getenv("USER");
    folio_collab_client_init(&collab_client);
    if(user&&user[0])snprintf(collab_display_name,sizeof collab_display_name,"%s",user);
    collab_refresh_helper();
}
static Doc *collab_doc_by_id(int id){
    for(int i=0;i<a.n;i++)if(a.d[i].id==id)return &a.d[i];
    return NULL;
}
static CollabMap *collab_map_by_id(const char *id){
    for(size_t i=0;i<collab_map_count;i++)if(!strcmp(collab_maps[i].id,id))return &collab_maps[i];
    return NULL;
}
static CollabMap *collab_map_by_doc(int doc){
    for(size_t i=0;i<collab_map_count;i++)if(collab_maps[i].doc==doc)return &collab_maps[i];
    return NULL;
}
static CollabMap *collab_map_add(int doc,const char *id,unsigned long generation){
    if(collab_map_count>=FOLIO_COLLAB_CLIENT_MAX_DOCS)return NULL;
    CollabMap*m=&collab_maps[collab_map_count++];
    m->doc=doc;snprintf(m->id,sizeof m->id,"%s",id);m->sent_generation=generation;
    return m;
}
static void collab_apply_remote(CollabMap*m,const char *text){
    Doc*d=m?collab_doc_by_id(m->doc):NULL;size_t old_len,new_len,prefix=0,suffix=0;
    if(!d||!text)return;
    if(d->external){snprintf(collab_status,sizeof collab_status,"Sync paused: mapped file changed on disk");return;}
    if(!strcmp(d->code,text)){m->sent_generation=d->generation;return;}
    if(strlen(text)>=CAP){snprintf(collab_status,sizeof collab_status,"Remote document exceeds Folio capacity");return;}
    old_len=strlen(d->code);new_len=strlen(text);
    while(prefix<old_len&&prefix<new_len&&d->code[prefix]==text[prefix])prefix++;
    while(suffix<old_len-prefix&&suffix<new_len-prefix&&d->code[old_len-suffix-1]==text[new_len-suffix-1])suffix++;
    memcpy(edit_backup,d->code,old_len+1);backup_id=d->id;backup_dirty=d->dirty;
    strcpy(d->code,text);d->dirty=true;d->generation++;d->revision++;
    if((size_t)d->cursor>prefix&&suffix&& (size_t)d->cursor>=old_len-suffix)d->cursor=(int)(new_len-suffix+(size_t)d->cursor-(old_len-suffix));
    else if((size_t)d->cursor>new_len)d->cursor=(int)new_len;
    m->sent_generation=d->generation;last_edit_ms=monotonic_ms();
    status("Collaboration update applied to buffer; not saved");
}
static void collab_tick(void){
    if(!collab_client.active)return;
    folio_collab_client_poll(&collab_client);
    for(size_t i=0;i<collab_client.event_count;i++){
        FolioCollabClientEvent*e=&collab_client.events[i];
        if(e->kind==FOLIO_COLLAB_EVENT_DOCUMENT&&collab_pending_join_doc&&!collab_map_by_id(e->doc_id)){
            Doc*target=collab_doc_by_id(collab_pending_join_doc);
            collab_pending_join_doc=0;
            if(target&&collab_map_add(target->id,e->doc_id,target->generation))
                folio_collab_client_map(&collab_client,e->doc_id);
            else snprintf(collab_status,sizeof collab_status,"Shared document could not be mapped (limit reached)");
        }else if(e->kind==FOLIO_COLLAB_EVENT_REMOTE_TEXT){
            CollabMap*m=collab_map_by_id(e->doc_id);
            if(m)collab_apply_remote(m,e->text);
        }else if(e->kind==FOLIO_COLLAB_EVENT_KEY_ROTATED){
            if(e->text)snprintf(collab_room_key,sizeof collab_room_key,"%s",e->text);
            collab_invite_code[0]=0;
            snprintf(collab_status,sizeof collab_status,"Room key rotated to epoch %lld; create new invites",collab_client.epoch);
        }else if(e->kind==FOLIO_COLLAB_EVENT_ROOM_DELETED){
            snprintf(collab_status,sizeof collab_status,"Room deleted by owner");
        }else if(e->kind==FOLIO_COLLAB_EVENT_ERROR){
            snprintf(collab_status,sizeof collab_status,"%s",e->message);
        }
    }
    folio_collab_client_clear_events(&collab_client);
    if(strcmp(collab_client.role,"viewer"))for(size_t i=0;i<collab_map_count;i++){
        CollabMap*m=&collab_maps[i];Doc*d=collab_doc_by_id(m->doc);
        if(!d||d->generation==m->sent_generation)continue;
        if(strlen(d->code)>256*1024){snprintf(collab_status,sizeof collab_status,"Shared document exceeds 256 KiB prototype limit");}
        else if(!folio_collab_client_local_edit(&collab_client,m->id,d->code))m->sent_generation=d->generation;
    }
    unsigned long long now=monotonic_ms();
    Doc*d=current();CollabMap*current_map=d?collab_map_by_doc(d->id):NULL;
    if(d&&current_map&&now-collab_last_presence_ms>=500){
        size_t cursor=(size_t)clamp(d->cursor,0,(int)strlen(d->code));
        size_t start=cursor,end=cursor;
        if(assistant_selection_doc==d->id&&assistant_selection_generation==d->generation){start=assistant_selection_start;end=assistant_selection_end;}
        folio_collab_client_presence(&collab_client,current_map->id,cursor,start,end,now-last_edit_ms<2000);
        collab_last_presence_ms=now;
    }
}
static bool collab_share_current(void){
    Doc*d=current();char random[33];
    if(!d||!collab_client.active){status("Open a document and join a room first");return false;}
    if(strlen(d->code)>256*1024){status("Shared document exceeds 256 KiB prototype limit");return false;}
    if(collab_map_by_doc(d->id)){status("Current document is already shared");return false;}
    if(collab_map_count>=FOLIO_COLLAB_CLIENT_MAX_DOCS){status("Shared document limit reached");return false;}
    if(!collab_random_hex(random,sizeof random,16))return false;
    char doc_id[129];snprintf(doc_id,sizeof doc_id,"doc-%s",random);
    if(folio_collab_client_share(&collab_client,doc_id,assistant_attachment_path(d),d->code)){status("Could not share current document");return false;}
    collab_map_add(d->id,doc_id,d->generation);
    snprintf(collab_status,sizeof collab_status,"Sharing %s",assistant_attachment_path(d));
    return true;
}
static void collab_map_room_document(const FolioCollabClientDocument *shared){
    Doc*target;const char*name;
    if(!shared||collab_map_by_id(shared->doc_id))return;
    if(collab_map_count>=FOLIO_COLLAB_CLIENT_MAX_DOCS){status("Shared document limit reached");return;}
    target=newdoc();
    if(!target)return;
    name=strrchr(shared->display_path,'/');
    name=name?name+1:shared->display_path;
    if(name[0])snprintf(target->name,sizeof target->name,"%s",name);
    if(!collab_map_add(target->id,shared->doc_id,target->generation)){status("Shared document limit reached");return;}
    if(folio_collab_client_map(&collab_client,shared->doc_id))status("Could not map shared document");
    else snprintf(collab_status,sizeof collab_status,"Mapped %s to a new tab; remote edits will mark it dirty",target->name);
}
static void collab_unmap_document(const char *doc_id){
    for(size_t i=0;i<collab_map_count;i++)if(!strcmp(collab_maps[i].id,doc_id)){
        memmove(&collab_maps[i],&collab_maps[i+1],(collab_map_count-i-1)*sizeof collab_maps[0]);
        collab_map_count--;
        snprintf(collab_status,sizeof collab_status,"Unmapped locally; the document remains shared in the room");
        return;
    }
}
static void collab_create_room(void){
    Doc*d=current();char room[33],auth[65];unsigned char key[32];
    collab_refresh_helper();
    if(!collab_available()){status("Collaboration helper is not installed");return;}
    if(!d){status("Open a document to share first");return;}
    if(collab_client.active){status("Leave the current room first");return;}
    if(!collab_random_hex(room,sizeof room,16)||!collab_random_hex(auth,sizeof auth,32)||!collab_random_bytes(key,sizeof key)||!collab_base64(key,sizeof key,collab_room_key,sizeof collab_room_key,false)){status("Could not generate room credentials");return;}
    if(folio_collab_client_start(&collab_client,collab_helper_path,collab_relay_url,room,collab_display_name,"owner",auth,collab_room_key,1)){snprintf(collab_status,sizeof collab_status,"%s",collab_client.error);return;}
    collab_invite_code[0]=0;
    collab_share_current();
}
static bool collab_query_value(const char *query,const char *name,char *out,size_t cap){
    size_t name_len=strlen(name);const char*p=query;
    while(p&&*p){const char*amp=strchr(p,'&');size_t len=amp?(size_t)(amp-p):strlen(p);if(len>name_len&&p[name_len]=='='&&!strncmp(p,name,name_len)){size_t value_len=len-name_len-1;if(value_len>=cap)return false;memcpy(out,p+name_len+1,value_len);out[value_len]=0;return true;}p=amp?amp+1:NULL;}
    return false;
}
static void collab_join_room(void){
    Doc*d=current();char code[1024],*query,*slash,room[129],role[16],auth[129],key[64],relay[256],transport[8]="ws",epoch_text[24]="1";
    collab_refresh_helper();
    if(!collab_available()){status("Collaboration helper is not installed");return;}
    if(!d){status("Open a document to map to the shared document");return;}
    if(collab_client.active){status("Leave the current room first");return;}
    snprintf(code,sizeof code,"%s",collab_join_code);
    if(strncmp(code,"folio-collab://",15)){status("Invalid collaboration invite code");return;}
    query=strchr(code,'?');slash=strchr(code+15,'/');
    if(!query||!slash||slash>query||slash==code+15||query==slash+1){status("Invalid collaboration invite code");return;}
    if((size_t)(slash-(code+15))>=sizeof relay||(size_t)(query-slash-1)>=sizeof room){status("Invalid collaboration invite code");return;}
    memcpy(relay,code+15,(size_t)(slash-(code+15)));relay[slash-(code+15)]=0;
    memcpy(room,slash+1,(size_t)(query-slash-1));room[query-slash-1]=0;
    if(!collab_query_value(query+1,"role",role,sizeof role)||!collab_query_value(query+1,"auth",auth,sizeof auth)||!collab_query_value(query+1,"key",key,sizeof key)){status("Invalid collaboration invite code");return;}
    collab_query_value(query+1,"transport",transport,sizeof transport);collab_query_value(query+1,"epoch",epoch_text,sizeof epoch_text);
    if(strcmp(transport,"ws")&&strcmp(transport,"wss")){status("Invalid collaboration invite transport");return;}
    for(char*p=key;*p;p++){if(*p=='-')*p='+';else if(*p=='_')*p='/';}
    while(strlen(key)%4){size_t len=strlen(key);if(len+1>=sizeof key){status("Invalid collaboration invite key");return;}key[len]='=';key[len+1]=0;}
    snprintf(collab_relay_url,sizeof collab_relay_url,"%s://%s",transport,relay);
    snprintf(collab_room_key,sizeof collab_room_key,"%s",key);
    collab_pending_join_doc=d->id;collab_map_count=0;
    if(folio_collab_client_start(&collab_client,collab_helper_path,collab_relay_url,room,collab_display_name,role,auth,key,atoll(epoch_text))){snprintf(collab_status,sizeof collab_status,"%s",collab_client.error);collab_pending_join_doc=0;}
}
static void collab_make_invite(const char *role){
    char auth[65],key_url[64];unsigned char key[32];const char*host=collab_relay_url;const char*transport="ws";
    if(!collab_client.active||strcmp(collab_client.role,"owner"))return;
    if(!collab_random_hex(auth,sizeof auth,32)){status("Could not generate invite");return;}
    /* Re-encode the room key URL-safely by decoding the stored standard
     * base64 through a tiny local conversion of +, /, and padding. */
    snprintf(key_url,sizeof key_url,"%s",collab_room_key);
    for(char*p=key_url;*p;p++){if(*p=='+')*p='-';else if(*p=='/')*p='_';else if(*p=='=')*p=0;}
    (void)key;
    if(strncmp(host,"wss://",6)==0){host+=6;transport="wss";}else if(strncmp(host,"ws://",5)==0)host+=5;
    if(folio_collab_client_register_invite(&collab_client,role,auth,7*86400,0)){status("Could not register invite");return;}
    snprintf(collab_invite_code,sizeof collab_invite_code,"folio-collab://%s/%s?role=%s&auth=%s&key=%s&transport=%s&epoch=%lld",host,collab_client.room_id,role,auth,key_url,transport,collab_client.epoch?collab_client.epoch:1);
    snprintf(collab_status,sizeof collab_status,"%s invite created; expires in 7 days; treat the code as a secret",role);
}
static void collab_leave(void){
    folio_collab_client_close(&collab_client);
    collab_map_count=0;collab_pending_join_doc=0;collab_invite_code[0]=0;
    snprintf(collab_status,sizeof collab_status,"Left collaboration room");
}
static void collab_panel(cui_ctx*ui){
    cui_column(ui,.width=CUI_FILL,.height=CUI_FILL,.bg=CUI_COLOR_SURFACE_MUTED,.pad=14,.gap=10){
        cui_row(ui,.gap=8){cui_heading(ui,"Collaboration",2);cui_spacer(ui);if(cui_button(ui,"Close",.icon=CUI_ICON_X,.variant=CUI_BUTTON_GHOST))collab_open=false;}
        cui_secondary(ui,"Encrypted document/presence payloads. Plain ws:// is loopback-only; use wss:// for a self-hosted relay. Remote edits mark buffers dirty and never save automatically.");
        if(!collab_available())cui_text(ui,"Helper not installed. Build with FOLIO_COLLAB_HOST=ON.",.color=CUI_RGB(0xef7777));
        else cui_textf(ui,"Helper: %s",collab_helper_path);
        cui_text(ui,"Display name");cui_input(ui,"collab-name",collab_display_name,sizeof collab_display_name,.placeholder="Display name");
        cui_text(ui,"Relay");cui_input(ui,"collab-relay",collab_relay_url,sizeof collab_relay_url,.placeholder="ws://127.0.0.1:8765 or wss://relay.example:8765");
        if(!collab_client.active){
            if(cui_button(ui,"Create room and share current document",.icon=CUI_ICON_USERS,.variant=CUI_BUTTON_PRIMARY))collab_create_room();
            cui_text(ui,"Invite code");cui_textarea(ui,"collab-join-code",collab_join_code,sizeof collab_join_code,.placeholder="folio-collab://127.0.0.1:8765/...",.height=72);
            cui_secondary(ui,"Joining maps the first shared document onto the current buffer (replacing its contents). Further shared documents stay unmapped until you map them to new tabs.");
            if(cui_button(ui,"Join room",.icon=CUI_ICON_CHECK))collab_join_room();
        }else{
            cui_textf(ui,"Room %s  /  %s  /  %s  /  epoch %lld",collab_client.room_id,collab_client.role,collab_client.state,collab_client.epoch?collab_client.epoch:1);
            cui_textf(ui,"Offline queue: %lld",collab_client.queued);
            cui_textf(ui,"Shared documents: %zu mapped / %zu in room",collab_map_count,collab_client.document_count);
            cui_secondary(ui,"Your room role applies to every shared document. Unmapping is local only; it does not remove a document from the room.");
            for(size_t i=0;i<collab_client.document_count;i++){
                FolioCollabClientDocument*shared=&collab_client.documents[i];
                CollabMap*m=collab_map_by_id(shared->doc_id);
                Doc*d=m?collab_doc_by_id(m->doc):NULL;
                cui_push_id_int(ui,(int)i+2000);
                cui_row(ui,.gap=8){
                    cui_textf(ui,"%s%s",shared->display_path[0]?shared->display_path:shared->doc_id,m?(d&&d->dirty?"  (mapped, dirty)":"  (mapped)"):"  (unmapped)");
                    cui_spacer(ui);
                    if(m){if(cui_button(ui,"Unmap"))collab_unmap_document(shared->doc_id);}
                    else if(cui_button(ui,"Map to new tab"))collab_map_room_document(shared);
                }
                cui_pop_id(ui);
            }
            cui_text(ui,"Participants",.font=CUI_FONT_MEDIUM);
            for(size_t i=0;i<collab_client.peer_count;i++){
                FolioCollabClientPeer*p=&collab_client.peers[i];
                cui_textf(ui,"%c%c  %s  (%s)%s",p->display_name[0]?p->display_name[0]:'?',p->display_name[1]?p->display_name[1]:' ',p->display_name,p->role,p->doc_id[0]?"  cursor ":"");
                if(p->doc_id[0])cui_secondary(ui,p->typing?"typing":"present");
                if(!strcmp(collab_client.role,"owner")&&strcmp(p->role,"owner")&&strcmp(p->sender_id,collab_client.sender_id)){
                    cui_push_id_int(ui,(int)i+1000);
                    if(cui_button(ui,"Revoke access",.variant=CUI_BUTTON_DANGER)){folio_collab_client_revoke_peer(&collab_client,p->sender_id);snprintf(collab_status,sizeof collab_status,"Revoking %s; rotate the room key to exclude retained keys",p->display_name);}
                    cui_pop_id(ui);
                }
            }
            if(!strcmp(collab_client.role,"owner")){
                cui_row(ui,.gap=8){
                    if(cui_button(ui,"Editor invite"))collab_make_invite("editor");
                    if(cui_button(ui,"Viewer invite"))collab_make_invite("viewer");
                }
                if(collab_invite_code[0])cui_textarea(ui,"collab-invite-code",collab_invite_code,sizeof collab_invite_code,.height=72);
                cui_row(ui,.gap=8){
                    if(cui_button(ui,"Rotate room key")){if(folio_collab_client_rotate_key(&collab_client))status("Could not rotate room key");else snprintf(collab_status,sizeof collab_status,"Rotating room key; existing invites will stop working");}
                    if(cui_button(ui,"Delete room",.variant=CUI_BUTTON_DANGER)){if(folio_collab_client_delete_room(&collab_client))status("Could not delete room");else snprintf(collab_status,sizeof collab_status,"Deleting room and relay history");}
                }
            }
            cui_row(ui,.gap=8){
                if(strcmp(collab_client.role,"viewer")&&cui_button(ui,"Share current document"))collab_share_current();
                if(!strcmp(collab_client.state,"offline")){if(cui_button(ui,"Reconnect"))folio_collab_client_reconnect(&collab_client);}
                else if(cui_button(ui,"Pause sync"))folio_collab_client_disconnect(&collab_client);
                if(cui_button(ui,"Leave",.variant=CUI_BUTTON_DANGER))collab_leave();
            }
            if(!strcmp(collab_client.role,"viewer"))cui_secondary(ui,"Viewer role: mapped documents are read-only in the classic editor and the relay rejects updates.");
        }
        if(collab_client.error[0])cui_text(ui,collab_client.error,.color=CUI_RGB(0xef7777));
        if(collab_status[0])cui_secondary(ui,collab_status);
    }
}
static Doc *newdoc(void){if(a.n==MAX){status("Tab limit reached");return NULL;} Doc *d=&a.d[a.n];memset(d,0,sizeof *d);d->code=malloc(CAP);if(!d->code){status("Out of memory");return NULL;}d->code[0]=0;d->id=++a.serial;snprintf(d->name,sizeof d->name,"Untitled-%d.c",d->id);a.active=a.n++;return d;}
static int detect(Doc*d){const char*e=strrchr(d->name,'.');if(!e)return 20;
 const char*ext[][6]={{0},{".c",".h"},{".cpp",".hpp",".cc",".cxx",".hh"},{".py",".pyw"},{".js",".jsx",".mjs",".cjs"},{".ts",".tsx"},{".rs"},{".go"},{".json"},{".sh",".bash",".zsh"},{".html",".htm"},{".css",".scss"},{".md",".markdown"},{".java"},{".php"},{".rb"},{".lua"},{".sql"},{".yaml",".yml"},{".nix"},{".txt"}};
 for(int i=1;i<21;i++)for(int j=0;j<6&&ext[i][j];j++)if(!strcasecmp(e,ext[i][j]))return i;
 return 20;}
static int mode(Doc*d){return d->mode?d->mode:detect(d);}
static const char*lang(Doc*d){return modes[mode(d)];}
static bool same_file_identity(const struct stat *a, const struct stat *b)
{
    return a->st_dev == b->st_dev && a->st_ino == b->st_ino;
}

static bool same_file_stamp(const struct stat *a, const struct stat *b)
{
    return same_file_identity(a, b) && a->st_size == b->st_size &&
           a->st_mtim.tv_sec == b->st_mtim.tv_sec &&
           a->st_mtim.tv_nsec == b->st_mtim.tv_nsec;
}

static bool canonical_destination(const char *path, char *out, size_t cap)
{
    char *resolved = realpath(path, NULL);
    const char *slash;
    const char *name;
    char parent[PATH];
    char *resolved_parent;
    int written;

    if (resolved) {
        bool ok = strlen(resolved) < cap;
        if (ok)
            strcpy(out, resolved);
        free(resolved);
        return ok;
    }
    slash = strrchr(path, '/');
    name = slash ? slash + 1 : path;
    if (!*name || !strcmp(name, ".") || !strcmp(name, ".."))
        return false;
    if (!slash)
        snprintf(parent, sizeof parent, ".");
    else if (slash == path)
        snprintf(parent, sizeof parent, "/");
    else {
        size_t length = (size_t)(slash - path);
        if (length >= sizeof parent)
            return false;
        memcpy(parent, path, length);
        parent[length] = '\0';
    }
    resolved_parent = realpath(parent, NULL);
    if (!resolved_parent)
        return false;
    written = snprintf(out, cap, "%s%s%s", resolved_parent,
                       strcmp(resolved_parent, "/") ? "/" : "", name);
    free(resolved_parent);
    return written >= 0 && (size_t)written < cap;
}

static void load(const char *p)
{
    char *canonical = realpath(p, NULL);
    struct stat stamp;
    static char buf[CAP];
    Doc *d;

    if (!canonical) {
        status("Cannot resolve file");
        return;
    }
    if (strlen(canonical) >= PATH) {
        free(canonical);
        status("Path too long");
        return;
    }
    if (stat(canonical, &stamp) == 0) {
        for (int i = 0; i < a.n; i++) {
            if (a.d[i].path[0] &&
                (!strcmp(a.d[i].path, canonical) ||
                 same_file_identity(&a.d[i].stamp, &stamp))) {
                a.active = i;
                free(canonical);
                return;
            }
        }
    }
    if (a.n == MAX) {
        free(canonical);
        status("Tab limit reached");
        return;
    }
    if (read_text_stamp(canonical, buf, sizeof buf, &stamp)) {
        free(canonical);
        status("Cannot read text file or file too large");
        return;
    }
    d = newdoc();
    if (d) {
        strcpy(d->code, buf);
        strcpy(d->path, canonical);
        snprintf(d->name, sizeof d->name, "%.127s", base(canonical));
        d->stamp = stamp;
        status("File opened");
    }
    free(canonical);
}

static void save(Doc *d, const char *p)
{
    char dest[PATH];
    struct stat dest_stamp;
    struct stat replacement;
    struct stat current;
    bool dest_exists;
    bool same_as_current = false;

    if (!d || !p || strlen(p) >= PATH)
        return;
    if (!canonical_destination(p, dest, sizeof dest)) {
        status("Cannot resolve save destination");
        return;
    }
    dest_exists = stat(dest, &dest_stamp) == 0;
    for (int i = 0; i < a.n; i++) {
        Doc *other = &a.d[i];
        if (other == d || !other->path[0])
            continue;
        if (!strcmp(other->path, dest) ||
            (dest_exists && same_file_identity(&other->stamp, &dest_stamp))) {
            status("File already open in another tab");
            return;
        }
    }
    if (d->path[0] &&
        (!strcmp(dest, d->path) ||
         (dest_exists && same_file_identity(&d->stamp, &dest_stamp))))
        same_as_current = true;
    if (same_as_current &&
        (!dest_exists || !same_file_stamp(&dest_stamp, &d->stamp)))
        d->external = true;
    if (d->external && same_as_current) {
        status("File changed on disk; reload or Save As");
        return;
    }
    if (atomic_save_stamp(dest, d->code, &replacement)) {
        status("Save failed; original preserved");
        return;
    }
    strcpy(d->path, dest);
    snprintf(d->name, sizeof d->name, "%.127s", base(dest));
    d->lsp_epoch = 0;
    if (stat(dest, &current) != 0 || !same_file_stamp(&current, &replacement)) {
        if (stat(dest, &current) == 0)
            d->stamp = current;
        d->dirty = true;
        d->external = true;
        status("File changed during save; buffer kept dirty");
        return;
    }
    d->stamp = replacement;
    d->dirty = false;
    d->external = false;
    for (size_t i = 0; i < assistant_undo_count; i++) {
        if (assistant_undo[i].id == d->id) {
            assistant_clear_undo();
            break;
        }
    }
    status("Saved");
}

static void save_current(void){Doc*d=current();if(!d)return;if(d->path[0])save(d,d->path);else a.saving=true;}
static void save_all(void){int saved=0,unsaved=0;for(int i=0;i<a.n;i++){Doc*d=&a.d[i];if(!d->dirty)continue;if(!d->path[0]){unsaved++;continue;}save(d,d->path);if(!d->dirty)saved++;else unsaved++;}char msg[120];snprintf(msg,sizeof msg,"Saved %d; %d still require Save As or retry",saved,unsaved);status(msg);}
static void close_doc(void){if(!a.n)return;free(a.d[a.active].code);memmove(&a.d[a.active],&a.d[a.active+1],(size_t)(a.n-a.active-1)*sizeof(Doc));--a.n;memset(&a.d[a.n],0,sizeof(Doc));if(a.active>=a.n)a.active=a.n?a.n-1:0;}
static void request_close(void){if(current()&&current()->dirty)a.closing=true;else close_doc();}
static bool fs_dialog_open; static int fs_action; static char fs_target[PATH],fs_name[256],fs_error[160];
static void fs_begin(int action,const char *path){fs_action=action;fs_dialog_open=true;fs_error[0]=0;snprintf(fs_target,sizeof fs_target,"%s",path);fs_name[0]=0;if(action==2)snprintf(fs_name,sizeof fs_name,"%.255s",base(path));if(action==3)snprintf(fs_name,sizeof fs_name,"%.245s.copy",base(path));}
static bool fs_affects_open_tab(const char *canonical_target) {
    for (int i = 0; i < a.n; i++) {
        if (!a.d[i].path[0])
            continue;
        if (folio_fs_path_is_within(a.d[i].path, canonical_target))
            return true;
    }
    return false;
}

static void fs_execute(void) {
    char canonical[PATH];
    char destination[PATH];

    if (folio_fs_canonical_target(fs_target, canonical, sizeof canonical) != 0) {
        snprintf(fs_error, sizeof fs_error, "Invalid or missing target");
        return;
    }
    if ((fs_action == FOLIO_FS_RENAME || fs_action == FOLIO_FS_DELETE) &&
        fs_affects_open_tab(canonical)) {
        snprintf(fs_error, sizeof fs_error,
                 fs_action == FOLIO_FS_RENAME
                     ? "Close affected tabs before renaming"
                     : "Close affected editor tabs first");
        return;
    }
    if (folio_fs_execute((FolioFsAction)fs_action, fs_target, fs_name,
                         destination, sizeof destination) != 0) {
        if (errno == EINVAL && fs_action != FOLIO_FS_DELETE)
            snprintf(fs_error, sizeof fs_error, "Enter a single valid file name");
        else
            snprintf(fs_error, sizeof fs_error, "%s", strerror(errno));
        return;
    }
    if (fs_action == FOLIO_FS_CREATE_FILE)
        load(destination);
    cached_root[0] = 0;
    index_clear();
    fs_dialog_open = false;
    status("File operation completed");
}

static void fs_dialog(cui_ctx *ui){const char *titles[]={"New file","New folder","Rename","Duplicate file","Delete permanently"};cui_dialog(ui,titles[fs_action],&fs_dialog_open,.width=480){cui_secondary(ui,fs_target);if(fs_action==4)cui_secondary(ui,"Permanent deletion. Only empty directories can be deleted.");else cui_input(ui,"file-name",fs_name,sizeof fs_name,.placeholder="Name");if(fs_error[0])cui_text(ui,fs_error,.color=CUI_RGB(0xef7777));cui_dialog_footer(ui){if(cui_button(ui,"Cancel",.icon=CUI_ICON_X))fs_dialog_open=false;if(cui_button(ui,fs_action==4?"Delete":"Confirm",.icon=fs_action==4?CUI_ICON_TRASH_2:CUI_ICON_CHECK,.variant=CUI_BUTTON_PRIMARY))fs_execute();}}}
static void fs_menu(cui_ctx *ui,const char *path,bool folder,bool is_root){cui_context_menu(ui,"file-context"){if(cui_menu_item(ui,"New file",.icon=CUI_ICON_PLUS))fs_begin(0,path);if(cui_menu_item(ui,"New folder",.icon=CUI_ICON_FOLDER))fs_begin(1,path);if(!is_root){cui_menu_separator(ui);if(cui_menu_item(ui,"Rename",.icon=CUI_ICON_PENCIL))fs_begin(2,path);if(cui_menu_item(ui,"Duplicate",.icon=CUI_ICON_COPY,.disabled=folder))fs_begin(3,path);if(cui_menu_item(ui,"Delete",.icon=CUI_ICON_TRASH_2,.danger=true))fs_begin(4,path);}}}
static void snapshot(Doc*d){memcpy(edit_backup,d->code,strlen(d->code)+1);backup_id=d->id;backup_dirty=d->dirty;}
static void undo_external(void){Doc*d=current();if(!d||d->id!=backup_id){status("No bulk edit snapshot");return;}strcpy(d->code,edit_backup);d->dirty=backup_dirty;d->generation++;last_edit_ms=monotonic_ms();d->revision++;backup_id=0;status("Bulk edit reverted");}
static void replace_text(bool all){Doc*d=current();if(!d||!search[0])return;snapshot(d);int n=edit_replace(d->code,CAP,search,replacement,all,all?0:(size_t)clamp(d->cursor,0,(int)strlen(d->code)));if(n>0){d->dirty=true;d->generation++;last_edit_ms=monotonic_ms();d->revision++;char b[80];snprintf(b,sizeof b,"Replaced %d occurrence(s)",n);status(b);}else {backup_id=0;status(n<0?"Replacement exceeds capacity":"No match after caret");}}
static void trim_text(void){Doc*d=current();if(!d)return;snapshot(d);if(edit_trim(d->code)){d->dirty=true;d->generation++;last_edit_ms=monotonic_ms();d->revision++;status("Trailing whitespace removed");}else {backup_id=0;status("No trailing whitespace");}}
static void watch_files(void){time_t now=time(NULL);if(now==last_watch)return;last_watch=now;for(int i=0;i<a.n;i++){Doc*d=&a.d[i];if(!d->path[0]||d->external)continue;struct stat st;if(stat(d->path,&st)||st.st_mtim.tv_sec!=d->stamp.st_mtim.tv_sec||st.st_mtim.tv_nsec!=d->stamp.st_mtim.tv_nsec||st.st_size!=d->stamp.st_size||st.st_ino!=d->stamp.st_ino){d->external=true;status("File changed on disk; use Reload or Save As");}}}
static void reload_current(void){Doc*d=current();if(!d||!d->path[0])return;if(d->dirty){status("Save As or close dirty document before reloading");return;}static char b[CAP];struct stat stamp;if(read_text_stamp(d->path,b,sizeof b,&stamp)){status("Reload failed");return;}strcpy(d->code,b);d->stamp=stamp;d->external=false;d->generation++;last_edit_ms=monotonic_ms();d->revision++;status("Reloaded from disk");}
static void session_init(void)
{
    const char *xdg = getenv("XDG_DATA_HOME");
    const char *home = getenv("HOME");
    int written;

    session_path[0] = 0;
    legacy_session_path[0] = 0;
    recovery_dir[0] = 0;
    if (home) {
        written = snprintf(legacy_session_path, sizeof legacy_session_path,
                           "%s/.folio-session", home);
        if (written < 0 || written >= PATH)
            legacy_session_path[0] = 0;
    }
    if (xdg && xdg[0] == '/') {
        written = snprintf(session_path, sizeof session_path,
                           "%s/folio/session", xdg);
        if (written < 0 || written >= PATH)
            session_path[0] = 0;
        written = snprintf(recovery_dir, sizeof recovery_dir,
                           "%s/folio/recovery", xdg);
        if (written < 0 || written >= PATH)
            recovery_dir[0] = 0;
    } else if (home) {
        written = snprintf(session_path, sizeof session_path,
                           "%s/.local/share/folio/session", home);
        if (written < 0 || written >= PATH)
            session_path[0] = 0;
        written = snprintf(recovery_dir, sizeof recovery_dir,
                           "%s/.local/share/folio/recovery", home);
        if (written < 0 || written >= PATH)
            recovery_dir[0] = 0;
    }
    if (!session_path[0] || !recovery_dir[0])
        session_save_disabled = true;
}

static unsigned long long session_hash_text(unsigned long long hash,
                                            const char *text)
{
    const unsigned char *p = (const unsigned char *)text;
    while (*p) {
        hash ^= *p++;
        hash *= 1099511628211ULL;
    }
    hash ^= 0xff;
    hash *= 1099511628211ULL;
    return hash;
}

static unsigned long long session_current_signature(void)
{
    unsigned long long hash = 1469598103934665603ULL;
    char number[64];

    hash = session_hash_text(hash, root);
    snprintf(number, sizeof number, "%d:%d", a.n,
             current() ? current()->id : 0);
    hash = session_hash_text(hash, number);
    for (int i = 0; i < a.n; i++) {
        Doc *d = &a.d[i];
        snprintf(number, sizeof number, "%d:%d:%d:%d:%lld:%lld:%lld",
                 d->id, d->mode, d->cursor, d->dirty ? 1 : 0,
                 (long long)d->stamp.st_dev, (long long)d->stamp.st_ino,
                 (long long)d->stamp.st_size);
        hash = session_hash_text(hash, number);
        hash = session_hash_text(hash, d->path);
        hash = session_hash_text(hash, d->name);
        if (d->dirty || !d->path[0])
            hash = session_hash_text(hash, d->code);
    }
    return hash;
}

static bool session_save(void)
{
    FolioSession session;
    unsigned long long signature;

    if (session_save_disabled || !session_path[0] || !recovery_dir[0])
        return false;
    memset(&session, 0, sizeof session);
    snprintf(session.root, sizeof session.root, "%s", root);
    session.active_id = current() ? current()->id : 0;
    session.count = a.n;
    for (int i = 0; i < a.n; i++) {
        Doc *d = &a.d[i];
        FolioSessionDoc *doc = &session.docs[i];
        doc->id = d->id;
        doc->mode = d->mode;
        doc->cursor = d->cursor;
        doc->dirty = d->dirty;
        doc->untitled = d->path[0] == '\0';
        doc->has_stamp = d->path[0] != '\0';
        doc->stamp_dev = (long long)d->stamp.st_dev;
        doc->stamp_ino = (long long)d->stamp.st_ino;
        doc->stamp_size = (long long)d->stamp.st_size;
        doc->stamp_mtime_sec = (long long)d->stamp.st_mtim.tv_sec;
        doc->stamp_mtime_nsec = (long long)d->stamp.st_mtim.tv_nsec;
        snprintf(doc->path, sizeof doc->path, "%s", d->path);
        snprintf(doc->name, sizeof doc->name, "%s", d->name);
        doc->text = (d->dirty || doc->untitled) ? d->code : NULL;
    }
    signature = session_current_signature();
    if (folio_session_save(session_path, recovery_dir, &session) != 0)
        return false;
    session_signature = signature;
    last_session_autosave_ms = monotonic_ms();
    return true;
}

static void session_autosave_tick(void)
{
    unsigned long long now = monotonic_ms();
    if (session_save_disabled || now - last_session_autosave_ms < 10000)
        return;
    last_session_autosave_ms = now;
    if (session_current_signature() == session_signature)
        return;
    if (!session_save())
        status("Could not save session recovery data");
}

static int session_try_load(FolioSession *session)
{
    int result;
    int saved;

    result = folio_session_load(session_path, recovery_dir, session);
    if (result == 0)
        return 0;
    saved = errno;
    if (saved == ENOENT && legacy_session_path[0] &&
        strcmp(legacy_session_path, session_path) != 0)
        return folio_session_load(legacy_session_path, recovery_dir, session);
    errno = saved;
    return -1;
}

static void session_load(void)
{
    FolioSession session;
    struct stat root_stat;
    int recovered = 0;
    int skipped = 0;

    if (!session_path[0] || !recovery_dir[0])
        return;
    if (session_try_load(&session) != 0) {
        if (errno != ENOENT) {
            session_save_disabled = true;
            status("Session recovery data is unreadable; not overwriting it");
        }
        return;
    }
    if (session.root[0] && stat(session.root, &root_stat) == 0 &&
        S_ISDIR(root_stat.st_mode))
        snprintf(root, sizeof root, "%s", session.root);

    for (int i = 0; i < session.count && a.n < MAX; i++) {
        FolioSessionDoc *saved = &session.docs[i];
        Doc *d;
        static char clean_text[CAP];
        struct stat stamp;
        bool external = false;

        if (saved->id > a.serial)
            a.serial = saved->id;
        if (!saved->untitled && !saved->dirty) {
            if (read_text_stamp(saved->path, clean_text, sizeof clean_text,
                                &stamp) != 0) {
                skipped++;
                continue;
            }
        } else if (!saved->untitled && saved->has_stamp) {
            memset(&stamp, 0, sizeof stamp);
            stamp.st_dev = (dev_t)saved->stamp_dev;
            stamp.st_ino = (ino_t)saved->stamp_ino;
            stamp.st_size = (off_t)saved->stamp_size;
            stamp.st_mtim.tv_sec = (time_t)saved->stamp_mtime_sec;
            stamp.st_mtim.tv_nsec = (long)saved->stamp_mtime_nsec;
            {
                struct stat current_stat;
                if (stat(saved->path, &current_stat) != 0 ||
                    !same_file_stamp(&current_stat, &stamp))
                    external = true;
            }
        } else {
            memset(&stamp, 0, sizeof stamp);
        }

        d = &a.d[a.n];
        memset(d, 0, sizeof *d);
        d->code = malloc(CAP);
        if (!d->code) {
            skipped++;
            continue;
        }
        strcpy(d->code, saved->text ? saved->text : clean_text);
        snprintf(d->path, sizeof d->path, "%s", saved->path);
        snprintf(d->name, sizeof d->name, "%s",
                 saved->name[0] ? saved->name : base(saved->path));
        d->id = saved->id;
        d->mode = saved->mode;
        d->cursor = clamp(saved->cursor, 0, (int)strlen(d->code));
        d->dirty = saved->dirty;
        d->external = external;
        d->stamp = stamp;
        if (d->dirty || saved->untitled)
            recovered++;
        a.n++;
    }

    a.active = 0;
    for (int i = 0; i < a.n; i++) {
        if (a.d[i].id == session.active_id)
            a.active = i;
    }
    folio_session_free(&session);
    session_signature = session_current_signature();
    last_session_autosave_ms = monotonic_ms();
    if (recovered || skipped) {
        char message[160];
        snprintf(message, sizeof message,
                 "Session restored; %d recovered buffer(s)%s", recovered,
                 skipped ? ", some files skipped" : "");
        status(message);
    } else if (a.n) {
        status("Session restored");
    }
}

static void session_prepare(bool restore)
{
    FolioSession session;

    if (restore) {
        session_load();
        return;
    }
    if (!session_path[0] || !recovery_dir[0])
        return;
    if (session_try_load(&session) != 0) {
        if (errno != ENOENT)
            session_save_disabled = true;
        return;
    }
    for (int i = 0; i < session.count; i++) {
        if (session.docs[i].dirty || session.docs[i].untitled) {
            session_save_disabled = true;
            status("Previous recovered session preserved; start without arguments to restore it");
            break;
        }
    }
    folio_session_free(&session);
}

static bool ident(unsigned char c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_';}
static void completion_add(const char*p,size_t n,const char*prefix,size_t k){if(n<=k||n>=80||strncmp(p,prefix,k)||completion_count>=64)return;for(int i=0;i<completion_count;i++)if(strlen(completions[i])==n&&!memcmp(completions[i],p,n))return;memcpy(completions[completion_count],p,n);completions[completion_count++][n]=0;}
static void complete_prepare(void){Doc*d=current();if(!d)return;size_t n=strlen(d->code),pos=(size_t)d->cursor;if(pos>n)pos=n;completion_start=pos;completion_end=pos;while(completion_start&&ident((unsigned char)d->code[completion_start-1]))completion_start--;while(completion_end<n&&ident((unsigned char)d->code[completion_end]))completion_end++;size_t k=pos-completion_start;completion_count=0;completion_id=d->id;const char*prefix=d->code+completion_start;
 for(int i=0;i<a.n&&completion_count<64;i++){const char*p=a.d[i].code;while(*p&&completion_count<64){if(!ident((unsigned char)*p)){p++;continue;}const char*q=p;while(ident((unsigned char)*p))p++;completion_add(q,(size_t)(p-q),prefix,k);}}
 static const char*kw[]={"return","while","for","if","else","struct","typedef","const","static","void","int","float","double","char","break","continue","switch","case","def","class","import","function","let","async","await","print","printf","include","public","private"};for(size_t i=0;i<sizeof kw/sizeof *kw;i++)completion_add(kw[i],strlen(kw[i]),prefix,k);complete_open=true;}
static void complete_apply(const char*w){Doc*d=current();if(!d||d->id!=completion_id)return;size_t n=strlen(d->code),k=strlen(w);if(completion_end>n||completion_start>completion_end||n-(completion_end-completion_start)+k>=CAP)return;snapshot(d);memmove(d->code+completion_start+k,d->code+completion_end,n-completion_end+1);memcpy(d->code+completion_start,w,k);d->dirty=true;d->generation++;last_edit_ms=monotonic_ms();d->revision++;d->cursor=(int)(completion_start+k);status("Completion inserted");}
static void split_toggle(void){if(split_open){split_open=false;return;}if(a.n<2){status("Open two files to split editor");return;}split_id=a.d[(a.active+1)%a.n].id;split_open=true;}
static void build_run(bool run){Doc*d=current();if(!d||!d->path[0]||d->dirty){status("Save the file before running");return;}if(job.pid){status("A command is running");return;}int m=mode(d);run_after_build=0;if(m==1||m==2){const char *ext=strrchr(d->path,'.');if(ext&&(!strcmp(ext,".h")||!strcmp(ext,".hpp"))){status("Open a source file, not a header");return;}if(!build_path[0]){char tmp[]="/tmp/folio-build-XXXXXX";int fd=mkstemp(tmp);if(fd<0){status("Cannot create build target");return;}close(fd);strcpy(build_path,tmp);}char *args[]={m==1?"cc":"c++","-Wall","-Wextra","-g",d->path,"-o",build_path,NULL};run_after_build=run;run_job(args,root);}else if(run){char *tool=m==3?"python3":m==5?NULL:m==4?"node":m==9?"sh":m==16?"lua":m==14?"php":m==15?"ruby":NULL;if(!tool){status("No runner configured; use Tasks");return;}char *args[]={tool,d->path,NULL};run_job(args,root);}else status("Build supported for C/C++; use Tasks for other languages");}
static void git_action(int action){char *status_args[]={"git","status","--short","--branch",NULL};char *diff_args[]={"git","--no-pager","diff","--no-ext-diff",NULL};char *log_args[]={"git","--no-pager","log","-n","15","--oneline",NULL};run_after_build=0;run_job(action==0?status_args:action==1?diff_args:log_args,root);}
static void custom_task(void){if(!command[0])return;char *args[]={"sh","-c",command,NULL};run_after_build=0;run_job(args,root);}
/* Workbench palette and compact canvas rows. */
static void apply_theme(cui_ctx *ui){
 cui_theme *t=cui_theme_get(ui);
 t->radius_control=FOLIO_UI_RADIUS_CONTROL;t->radius_panel=FOLIO_UI_RADIUS_PANEL;t->radius_surface=FOLIO_UI_RADIUS_SURFACE;
 t->control_sm=30;t->control_md=38;t->control_lg=46;t->text_body=ui_size;t->text_sm=ui_size-1;t->text_xs=ui_size-2;t->text_lg=ui_size+2;t->motion=1;
#define T(k,x) t->colors[CUI_TOKEN_##k]=CUI_RGB(theme.c[x])
 T(BACKGROUND,TH_BG);T(SURFACE,TH_BG);T(SURFACE_MUTED,TH_SIDE);T(SURFACE_RAISED,TH_RAISED);
 T(FOREGROUND,TH_FG);T(TEXT_SECONDARY,TH_SECONDARY);T(TEXT_MUTED,TH_MUTED);
 T(BORDER,TH_BORDER);T(BORDER_SUBTLE,TH_BORDER);T(BORDER_STRONG,TH_BORDER);
 T(ACCENT,TH_ACCENT);T(ACCENT_STRONG,TH_ACCENT);T(ACCENT_SUBTLE,TH_ACTIVE);
 T(HOVER,TH_HOVER);T(ACTIVE,TH_ACTIVE);T(FOCUS_RING,TH_ACCENT);
#undef T
}
typedef struct {char title[320],tag[8]; int depth; bool selected, folder, expanded, dirty; unsigned color; float *hover;} FileRow;
static void paint_file(cui_ctx *ui,cui_rect r,void *user){FileRow *f=user;float x=r.x+10+f->depth*FOLIO_UI_EXPLORER_INDENT;
 if(f->selected)cui_draw_rect(ui,r,CUI_CORNERS(8),CUI_RGB(theme.c[TH_ACTIVE])); else if(f->hover && *f->hover>0.01f){unsigned c=0; for(int k=0;k<24;k+=8){unsigned b=(theme.c[TH_SIDE]>>k)&255, h=(theme.c[TH_HOVER]>>k)&255;c|=((unsigned)(b+(float)((int)h-(int)b)*(*f->hover)))<<k;}cui_draw_rect(ui,r,CUI_CORNERS(8),CUI_RGB(c));}
 cui_push_clip(ui,r);
 if(f->folder){cui_draw_text(ui,CUI_FONT_BODY,12,(cui_vec2){x,r.y+7},CUI_COLOR_TEXT_MUTED,f->expanded?"v":">",1);cui_draw_icon(ui,CUI_ICON_FOLDER,(cui_rect){x+14,r.y+6,17,17},16,CUI_RGB(0xb7a6e8));}
 else if(!strcmp(f->tag,"TXT")||!strcmp(f->tag,"MD"))cui_draw_icon(ui,CUI_ICON_FILE_TEXT,(cui_rect){x+14,r.y+6,17,17},16,CUI_RGB(f->color));else cui_draw_text(ui,CUI_FONT_MEDIUM,11,(cui_vec2){x+14,r.y+8},CUI_RGB(f->color),f->tag,(int)strlen(f->tag));
 cui_draw_text(ui,CUI_FONT_BODY,(float)ui_size,(cui_vec2){x+38,r.y+6},CUI_COLOR_FOREGROUND,f->title,(int)strlen(f->title));
 if(f->dirty)cui_draw_circle(ui,(cui_vec2){r.x+r.w-10,r.y+15},3,CUI_COLOR_FOREGROUND);
 cui_pop_clip(ui);
}
static bool file_row(cui_ctx *ui,const char *name,int depth,bool folder,bool expanded,bool selected,bool dirty){FileRow f={0};snprintf(f.title,sizeof f.title,"%s",name);f.depth=depth;f.folder=folder;f.expanded=expanded;f.selected=selected;f.dirty=dirty;f.color=0x9da5b4;strcpy(f.tag,"TXT");
 const char *e=strrchr(name,'.');if(e){if(!strcasecmp(e,".c")){strcpy(f.tag,"C");f.color=0x519aba;}else if(!strcasecmp(e,".h")||!strcasecmp(e,".cpp")||!strcasecmp(e,".hpp")){strcpy(f.tag,"C+");f.color=0xb392f0;}else if(!strcasecmp(e,".py")){strcpy(f.tag,"PY");f.color=0x519aba;}else if(!strcasecmp(e,".js")||!strcasecmp(e,".jsx")){strcpy(f.tag,"JS");f.color=0xe8c85b;}else if(!strcasecmp(e,".ts")||!strcasecmp(e,".tsx")){strcpy(f.tag,"TS");f.color=0x519aba;}else if(!strcasecmp(e,".json")){strcpy(f.tag,"{}");f.color=0xd7ba7d;}else if(!strcasecmp(e,".html")){strcpy(f.tag,"<>");f.color=0xe37933;}else if(!strcasecmp(e,".css")){strcpy(f.tag,"#");f.color=0xb392f0;}else if(!strcasecmp(e,".rs")){strcpy(f.tag,"RS");f.color=0xe37933;}else if(!strcasecmp(e,".go")){strcpy(f.tag,"GO");f.color=0x56b6c2;}else if(!strcasecmp(e,".md")){strcpy(f.tag,"MD");f.color=0x519aba;}}
 const IconRule*rule=icon_theme_find(&file_icons,name);if(rule&&!folder){strcpy(f.tag,rule->tag);f.color=rule->color;}
 f.hover=cui_state(ui,cui_make_id(ui,"file-hover-value"),sizeof(float));cui_canvas_opts o={.focusable=true};cui_canvas_result r=cui_canvas_ex(ui,"row",CUI_FILL,CUI_PX(FOLIO_UI_EXPLORER_ROW_HEIGHT),paint_file,&f,sizeof f,&o);*f.hover=cui_animate(ui,cui_make_id(ui,"file-hover-animation"),r.hovered?1.0f:0.0f);return r.clicked;
}
typedef struct {Doc *doc;int caret,total;} Mini;
static void paint_map(cui_ctx *ui,cui_rect r,void *user){Mini *m=user;const char *p=m->doc->code;float dy=r.h/(m->total?m->total:1);if(dy>4)dy=4;if(dy<1)dy=1;int n=(int)(r.h/dy);int stride=(m->total+n-1)/(n?n:1);if(stride<1)stride=1;int line=0;while(*p&&line<n*stride){int col=0;bool comment=false;const char *q=p;while(*q==' '||*q=='\t')q++;comment=q[0]=='/'&&q[1]=='/';while(*p&&*p!='\n'){col++;p++;}if(line%stride==0){float y=r.y+(line/stride)*dy;float w=col*0.9f;if(w>r.w-8)w=r.w-8;if(w>0)cui_draw_rect(ui,(cui_rect){r.x+4,y,w,dy>2?2:1},CUI_CORNERS(0),comment?CUI_RGB(0x6a9955):CUI_RGB(0x6582a0));}if(*p)p++;line++;}
 float y=r.y+((m->caret-1)/stride)*dy; cui_draw_rect(ui,(cui_rect){r.x,y,r.w,3},CUI_CORNERS(0),CUI_RGB(theme.c[TH_ACCENT]));}
static void preview_map(cui_ctx*ui,Doc*d,int caret,int total){Mini m={d,caret,total};cui_canvas_result r=cui_canvas(ui,"minimap",CUI_PX(FOLIO_UI_MINIMAP_WIDTH),CUI_FILL,paint_map,&m,sizeof m);if(r.clicked&&r.rect.h>0){float dy=r.rect.h/(total?total:1);if(dy>4)dy=4;if(dy<1)dy=1;int n=(int)(r.rect.h/dy);int stride=(total+n-1)/(n?n:1);if(stride<1)stride=1;goto_line=(int)(r.mouse.y/dy)*stride+1;if(goto_line>total)goto_line=total;}}
static void output(cui_ctx*ui){if(interactive_terminal){cui_column(ui,.width=CUI_FILL,.height=CUI_FILL,.gap=2){cui_row(ui,.gap=4){if(cui_button(ui,"Task output",.icon=CUI_ICON_TERMINAL,.size=CUI_SIZE_SM))interactive_terminal=false;if(cui_button(ui,"Hide",.icon=CUI_ICON_X,.size=CUI_SIZE_SM))output_panel=false;}terminal_ui_draw(ui,root,terminal_size);}return;}cui_column(ui,.width=CUI_FILL,.height=CUI_FILL,.gap=1,.pad=3){cui_row(ui,.gap=4){cui_text(ui,"Terminal",.font=CUI_FONT_MEDIUM,.size=13);if(cui_button(ui,"Problems",.size=CUI_SIZE_SM,.variant=CUI_BUTTON_GHOST))problems_open=true;if(cui_button(ui,"Interactive PTY",.icon=CUI_ICON_TERMINAL,.size=CUI_SIZE_SM)&&terminal_ui_available()){interactive_terminal=true;}cui_spacer(ui);if(job.pid){if(cui_button(ui,"Stop",.icon=CUI_ICON_SQUARE,.size=CUI_SIZE_SM,.variant=CUI_BUTTON_GHOST))job_stop(&job);}else cui_textf(ui,"Exit: %d",job.exit_code);if(cui_button(ui,"Clear",.icon=CUI_ICON_TRASH_2,.size=CUI_SIZE_SM,.variant=CUI_BUTTON_GHOST)){cui_terminal_clear(&console);console_seen=job.len;}if(cui_button(ui,"Hide",.icon=CUI_ICON_X,.size=CUI_SIZE_SM,.variant=CUI_BUTTON_GHOST))output_panel=false;}cui_terminal_result r=cui_terminal(ui,"console",&console,.height=-1,.size=terminal_size,.prompt="$ ",.no_input=job.pid>0);if(r.interrupt)job_stop(&job);if(r.command&&*r.command&&!job.pid){char *args[]={"sh","-c",(char*)r.command,NULL};run_after_build=0;run_job(args,root);}}}
static void explorer(cui_ctx*ui){
 cui_column(ui,.width=CUI_FILL,.height=CUI_FILL,.bg=CUI_COLOR_SURFACE_MUTED,.pad=10,.gap=6){
 cui_row(ui,.pad_x=6,.pad_y=4,.gap=2){
 cui_text(ui,search_panel?"Search":"Explorer",.size=15,.font=CUI_FONT_MEDIUM,.width=CUI_FILL,.nowrap=true);if(!search_panel){cui_push_id(ui,"root-context");fs_menu(ui,root,true,true);cui_pop_id(ui);}
 if(cui_icon_button(ui,CUI_ICON_PLUS,.tooltip="New file",.size=CUI_SIZE_SM,.variant=CUI_BUTTON_GHOST))fs_begin(0,root);
 if(cui_icon_button(ui,CUI_ICON_FOLDER,.tooltip="New folder",.size=CUI_SIZE_SM,.variant=CUI_BUTTON_GHOST))fs_begin(1,root);
 if(cui_icon_button(ui,CUI_ICON_FOLDER_OPEN,.tooltip="Open workspace",.size=CUI_SIZE_SM,.variant=CUI_BUTTON_GHOST))folder_picker=true;
 if(cui_icon_button(ui,CUI_ICON_REFRESH_CW,.tooltip="Refresh",.size=CUI_SIZE_SM,.variant=CUI_BUTTON_GHOST))cached_root[0]=0;
 cui_menu(ui,"...",.variant=CUI_BUTTON_GHOST){if(cui_menu_item(ui,"Filter files",.icon=CUI_ICON_SEARCH,.checked=show_filter))show_filter=!show_filter;if(cui_menu_item(ui,"Open editors",.icon=CUI_ICON_LIST,.checked=show_open_editors))show_open_editors=!show_open_editors;if(cui_menu_item(ui,"Parent folder",.icon=CUI_ICON_ARROW_UP)){char*slash=strrchr(root,'/');if(slash&&slash!=root)*slash=0;else if(slash)root[1]=0;}}
 }
 if(search_panel){cui_search(ui,"search",search,sizeof search,.placeholder="Find in active file");if(cui_button(ui,"Find",.icon=CUI_ICON_SEARCH,.variant=CUI_BUTTON_PRIMARY))find_pending=current()!=NULL;cui_row(ui,.gap=6){cui_secondary(ui,"Current document");cui_spacer(ui);if(cui_button(ui,"Replace",.size=CUI_SIZE_SM,.variant=CUI_BUTTON_GHOST))replace_open=true;}cui_text(ui,"Workspace",.size=12,.font=CUI_FONT_MEDIUM);cui_search(ui,"workspace-query",workspace_query,sizeof workspace_query,.placeholder="Find in workspace");int running,truncated;size_t hits=ws_snapshot(&workspace_search,workspace_hits,WS_LIMIT,&running,&truncated);if(cui_button(ui,workspace_case?"Case sensitive: on":"Case sensitive: off",.variant=CUI_BUTTON_GHOST))workspace_case=!workspace_case;if(running){if(cui_button(ui,"Cancel search",.icon=CUI_ICON_X))ws_cancel(&workspace_search);}else if(cui_button(ui,"Search workspace",.icon=CUI_ICON_SEARCH)&&workspace_query[0]){if(ws_start(&workspace_search,root,workspace_query,workspace_case))status("Cannot start search");}cui_textf(ui,"Results  %zu matches%s%s",hits,running?"  (searching)":"",truncated?"  (limit reached)":"");cui_scroll(ui,.id="workspace-matches",.gap=2){for(size_t i=0;i<hits;i++){WsHit*h=&workspace_hits[i];char label[400];snprintf(label,sizeof label,"%.100s:%u  %.240s",base(h->path),h->line,h->text);cui_push_id_int(ui,(int)i);if(cui_list_item(ui,label)){load(h->path);char *resolved=realpath(h->path,NULL);if(resolved&&current()&&!strcmp(current()->path,resolved))goto_line=(int)h->line;free(resolved);}cui_pop_id(ui);}}}
 else {
 if(show_open_editors){cui_text(ui,"OPEN EDITORS",.size=11,.font=CUI_FONT_MEDIUM);for(int i=0;i<a.n;i++){Doc*d=&a.d[i];cui_push_id_int(ui,d->id);if(file_row(ui,d->name,0,false,false,i==a.active,d->dirty))a.active=i;cui_pop_id(ui);}}
 if(show_filter)cui_search(ui,"filter",filter,sizeof filter,.placeholder="Filter files",.size=CUI_SIZE_SM);
 if(strcmp(root,cached_root))scan_folder();
 cui_row(ui,.pad_x=6,.pad_y=3,.gap=6){cui_text(ui,"v",.size=12,.color=CUI_COLOR_TEXT_MUTED);cui_text(ui,base(root),.size=14,.font=CUI_FONT_MEDIUM,.nowrap=true,.width=CUI_FILL);}
 cui_scroll(ui,.id="workspace",.gap=1){for(int i=0;i<entry_count;i++){Entry*e=&entries[i];if(show_filter&&filter[0]&&!e->folder&&!strstr(e->name,filter))continue;cui_push_id(ui,e->path);bool click=file_row(ui,e->name,e->depth,e->folder,is_expanded(e->path),current()&&!strcmp(current()->path,e->path),false);fs_menu(ui,e->path,e->folder,false);cui_pop_id(ui);if(click){if(e->folder){toggle_folder(e->path);break;}else load(e->path);}}}
 }
 }}
static int mark_cmp(const void*a,const void*b){const cui_text_mark*x=a,*y=b;return (x->start>y->start)-(x->start<y->start);}
static cui_text_mark *doc_marks(Doc*d,int *count){static cui_text_mark marks[128];static unsigned long long hash;static unsigned long gen;static int id,version,n;*count=0;if(!lsp_enabled||synced_id!=d->id||d->lsp_generation!=d->generation||!server.ready)return NULL;unsigned long long h=1469598103934665603ULL;for(int i=0;i<server.count;i++){Diagnostic*x=&server.diag[i];h=(h^(unsigned)x->line)*1099511628211ULL;h=(h^(unsigned)x->col)*1099511628211ULL;h=(h^(unsigned)x->end_line)*1099511628211ULL;h=(h^(unsigned)x->end_col)*1099511628211ULL;h=(h^(unsigned)x->severity)*1099511628211ULL;}if(id==d->id&&version==server.version&&gen==d->generation&&hash==h){*count=n;return marks;}id=d->id;version=server.version;gen=d->generation;hash=h;n=0;size_t len=strlen(d->code);for(int i=0;i<server.count;i++){Diagnostic*x=&server.diag[i];size_t lo,hi;if(lsp_offset(d->code,x->line,x->col,&lo)||lsp_offset(d->code,x->end_line,x->end_col,&hi))continue;if(hi<=lo&&lo<len)hi=lo+1;if(hi>lo&&hi<=len)marks[n++]=(cui_text_mark){(int)lo,(int)hi,x->severity==1?3:2};}qsort(marks,n,sizeof marks[0],mark_cmp);*count=n;return marks;}
static bool capture_input(cui_ctx*ui,const cui_input_event*e,void*u){return terminal_ui_capture(ui,e,u)||advanced_ui_capture(ui,e,u);}
static void advanced_sync(void) {
    for (int i = 0; i < MAX; i++) {
        AdvView *v = adv_views[i];
        Doc *d = NULL;
        if (!v)
            continue;
        for (int j = 0; j < a.n; j++)
            if (a.d[j].id == v->doc_id)
                d = &a.d[j];
        if (!d) {
            adv_free(&v->model);
            free(v);
            adv_views[i] = NULL;
            continue;
        }
        if (v->seen_generation != v->model.generation &&
            d->generation != v->source_generation) {
            /* Another edit path changed the document while the advanced
             * model had unsynced text. Preserve that text in the existing
             * bulk-edit snapshot instead of silently discarding it when the
             * advanced view is recreated. */
            memcpy(edit_backup, v->model.text, strlen(v->model.text) + 1);
            backup_id = d->id;
            backup_dirty = true;
            v->seen_generation = v->model.generation;
            v->source_generation = d->generation + 1;
            status("Advanced edits conflicted; saved to bulk-edit snapshot");
            continue;
        }
        if (v->seen_generation != v->model.generation &&
            d->generation == v->source_generation) {
            strcpy(d->code, v->model.text);
            d->dirty = true;
            d->generation++;
            v->source_generation = d->generation;
            v->seen_generation = v->model.generation;
            last_edit_ms = monotonic_ms();
            if (backup_id == d->id)
                backup_id = 0;
        }
        if (advanced_mode && d->generation == v->source_generation)
            d->cursor = (int)v->model.cursors[0].pos;
    }
}
static AdvView *advanced_get(Doc*d){int slot=-1;for(int i=0;i<MAX;i++){if(adv_views[i]&&adv_views[i]->doc_id==d->id){slot=i;break;}if(!adv_views[i]&&slot<0)slot=i;}if(slot<0)return NULL;AdvView*v=adv_views[slot];if(v&&(v->doc_id!=d->id||v->source_generation!=d->generation||v->model.mode!=mode(d))){adv_free(&v->model);free(v);adv_views[slot]=v=NULL;}if(!v){v=calloc(1,sizeof *v);if(!v)return NULL;if(adv_init(&v->model,d->code,CAP,mode(d))){free(v);return NULL;}v->doc_id=d->id;v->source_generation=d->generation;v->tabs=indent;adv_caret(&v->model,(size_t)clamp(d->cursor,0,(int)v->model.len),0,0);v->follow=true;adv_views[slot]=v;}return v;}
static void advanced_cleanup(void){for(int i=0;i<MAX;i++)if(adv_views[i]){adv_free(&adv_views[i]->model);free(adv_views[i]);adv_views[i]=NULL;}}
static void editor(cui_ctx*ui,int*line,int*col){
 int total=1;
 cui_column(ui,.width=CUI_FILL,.height=CUI_FILL,.gap=0){
 if(a.n){cui_doc_tab tabs[MAX];char labels[MAX][160];for(int i=0;i<a.n;i++){snprintf(labels[i],sizeof labels[i],"%.120s##%d",a.d[i].name,a.d[i].id);const char *ext=strrchr(a.d[i].name,'.');const char *icon=ext&&(!strcasecmp(ext,".json"))?CUI_ICON_LIST:ext&&(!strcasecmp(ext,".md")||!strcasecmp(ext,".txt"))?CUI_ICON_FILE_TEXT:CUI_ICON_CODE;tabs[i]=(cui_doc_tab){labels[i],icon,a.d[i].path,a.d[i].dirty};}cui_doc_tabs_result tr=cui_doc_tabs(ui,"documents",tabs,a.n,&a.active,.no_reorder=true);if(tr.close>=0&&tr.close<a.n){a.active=tr.close;request_close();}}
 Doc*d=current();if(d){const char *crumb=d->path[0]?d->path:d->name;size_t root_len=strlen(root);if(d->path[0]&&!strncmp(d->path,root,root_len)&&d->path[root_len]=='/')crumb=d->path+root_len+1;cui_row(ui,.pad_x=14,.pad_y=5,.gap=8){cui_text(ui,crumb,.size=12,.color=CUI_COLOR_TEXT_MUTED,.nowrap=true,.width=CUI_FILL);if(d->external)cui_text(ui,"Changed on disk",.size=12,.color=CUI_COLOR_ACCENT);if(cui_button(ui,names[mode(d)],.size=CUI_SIZE_SM,.variant=CUI_BUTTON_GHOST))palette=true;}
 cui_row(ui,.width=CUI_FILL,.height=CUI_FILL,.gap=0){cui_column(ui,.width=CUI_FILL,.height=CUI_FILL){cui_push_id_int(ui,d->id);cui_push_id_int(ui,d->revision);AdvView*v=advanced_mode?advanced_get(d):NULL;if(v){if(select_pending){adv_select_next(&v->model);select_pending=false;}if(goto_line>0){advanced_ui_goto(v,(size_t)(goto_line-1),0);goto_line=0;}if(find_pending){advanced_ui_find(v,search);find_pending=false;}int count=0;cui_text_mark*marks=doc_marks(d,&count);advanced_ui_draw(ui,v,font_size,indent,theme.syntax,marks,count,semantic_spans,(semantic_enabled&&semantic_doc==d->id&&semantic_generation==d->generation&&semantic_epoch==d->lsp_epoch)?semantic_count:0);d->cursor=(int)v->model.cursors[0].pos;assistant_selection_doc=d->id;assistant_selection_start=v->model.cursors[0].anchor<v->model.cursors[0].pos?v->model.cursors[0].anchor:v->model.cursors[0].pos;assistant_selection_end=v->model.cursors[0].anchor>v->model.cursors[0].pos?v->model.cursors[0].anchor:v->model.cursors[0].pos;assistant_selection_generation=d->generation;*line=(int)adv_line(&v->model,v->model.cursors[0].pos)+1;*col=(int)adv_column(&v->model,v->model.cursors[0].pos,indent)+1;total=(int)v->model.line_count;}else{if(select_pending){size_t lo,hi;if(edit_word(d->code,(size_t)d->cursor,&lo,&hi))cui_code_editor_select(ui,"editor",(int)lo,(int)hi);select_pending=false;}if(goto_line>0){cui_code_editor_goto(ui,"editor",goto_line,1);goto_line=0;}if(find_pending){cui_code_editor_find(ui,"editor",search);find_pending=false;}double editor_start=perf_profile?perf_now():0; int mark_count=0;cui_text_mark*marks=doc_marks(d,&mark_count);cui_code_editor_result r=cui_code_editor(ui,"editor",d->code,CAP,.lang=lang(d),.height=-1,.tab_size=indent,.size=font_size,.marks=marks,.mark_count=mark_count,.read_only=collab_client.active&&!strcmp(collab_client.role,"viewer")&&collab_map_by_doc(d->id)!=NULL);if(perf_profile)perf_editor_ms+=perf_now()-editor_start;if(r.changed){last_edit_ms=monotonic_ms();d->dirty=true;d->generation++;last_edit_ms=monotonic_ms();if(backup_id==d->id)backup_id=0;}d->cursor=r.cursor;assistant_selection_doc=d->id;assistant_selection_start=(size_t)(r.anchor<r.cursor?r.anchor:r.cursor);assistant_selection_end=(size_t)(r.anchor>r.cursor?r.anchor:r.cursor);assistant_selection_generation=d->generation;if(r.refused)status("Document capacity reached");*line=r.line;*col=r.column;total=r.line_count;}cui_pop_id(ui);cui_pop_id(ui);}if(minimap&&!perf_focus)preview_map(ui,d,*line,total);}
 }else{cui_spacer(ui);cui_column(ui,.gap=10,.pad=28){cui_heading(ui,"Folio",1);cui_secondary(ui,"Native code editor  /  2.5.4 workbench");if(cui_button(ui,"New File     Ctrl+N",.icon=CUI_ICON_PLUS,.variant=CUI_BUTTON_GHOST))newdoc();if(cui_button(ui,"Open File     Ctrl+O",.icon=CUI_ICON_FILE_TEXT,.variant=CUI_BUTTON_GHOST))a.opening=true;if(cui_button(ui,"Open Folder",.icon=CUI_ICON_FOLDER_OPEN,.variant=CUI_BUTTON_GHOST))folder_picker=true;if(cui_button(ui,"Quick Open     Ctrl+P",.icon=CUI_ICON_SEARCH,.variant=CUI_BUTTON_GHOST))quick_open=true;}cui_spacer(ui);}
 }}
static void secondary_editor(cui_ctx*ui){Doc*d=NULL;for(int i=0;i<a.n;i++)if(a.d[i].id==split_id)d=&a.d[i];cui_column(ui,.width=CUI_FILL,.height=CUI_FILL,.gap=0){cui_row(ui,.pad=3){cui_text(ui,d?d->name:"Split editor",.width=CUI_FILL);if(cui_button(ui,"Close",.variant=CUI_BUTTON_GHOST))split_open=false;}if(d&&d!=current()){cui_push_id_int(ui,d->id);cui_push_id_int(ui,d->revision);cui_code_editor_result r=cui_code_editor(ui,"secondary",d->code,CAP,.lang=lang(d),.height=-1,.size=font_size,.tab_size=indent,.read_only=collab_client.active&&!strcmp(collab_client.role,"viewer")&&collab_map_by_doc(d->id)!=NULL);if(r.changed){last_edit_ms=monotonic_ms();d->dirty=true;d->generation++;last_edit_ms=monotonic_ms();if(backup_id==d->id)backup_id=0;}cui_pop_id(ui);cui_pop_id(ui);}else cui_secondary(ui,"Select another tab in the primary editor.");}}
static void editors(cui_ctx*ui,int*line,int*col){if(split_open){cui_split(ui,"edit-split",&editor_split,.min_first=200,.min_second=200){editor(ui,line,col);cui_split_next(ui);secondary_editor(ui);}}else editor(ui,line,col);}
static void workbench(cui_ctx*ui,int*line,int*col){if(output_panel&&!perf_focus){cui_split(ui,"vertical",&vertical_split,.vertical=true,.min_first=180,.min_second=120){editors(ui,line,col);cui_split_next(ui);output(ui);}}else editors(ui,line,col);}
typedef struct {const char *icon;const char *label;bool selected;float *hover;bool *hot;} RailPaint;
static void paint_rail(cui_ctx*ui,cui_rect r,void *user){RailPaint *p=user;float h=*p->hover;
 if(p->selected){cui_draw_rect(ui,r,CUI_CORNERS(9),CUI_TOKEN_COLOR(CUI_TOKEN_ACTIVE));cui_draw_rect(ui,(cui_rect){r.x,r.y,2,r.h},CUI_CORNERS(0),CUI_COLOR_ACCENT);}
 else if(*p->hot)cui_draw_rect(ui,r,CUI_CORNERS(5),CUI_COLOR_HOVER);
 cui_rect icon_rect={r.x,r.y+(r.h-30)/2,r.w,30};cui_draw_icon(ui,p->icon,icon_rect,(float)icon_size*(1.0f+0.08f*h),(p->selected||h>0.5f)?CUI_COLOR_FOREGROUND:CUI_COLOR_TEXT_SECONDARY);

}
static bool rail_icon(cui_ctx*ui,const char *id,const char *icon,const char *tip,bool selected){
 cui_push_id(ui,id);cui_id anim_id=cui_make_id(ui,"hover-animation");float *h=cui_state(ui,cui_make_id(ui,"hover-value"),sizeof(float));
 bool *hot=cui_state(ui,cui_make_id(ui,"hover-hot"),sizeof(bool));RailPaint p={icon,tip,selected,h,hot};cui_canvas_opts o={.focusable=true};cui_canvas_result r=cui_canvas_ex(ui,id,CUI_FILL,CUI_PX(FOLIO_UI_RAIL_ITEM_HEIGHT),paint_rail,&p,sizeof p,&o);
 *hot=r.hovered;float v=cui_animate(ui,anim_id,r.hovered?1.0f:0.0f);*h=r.hovered?v:0.0f;cui_tooltip(ui,tip);cui_pop_id(ui);return r.clicked;
}
static void number_setting(cui_ctx*ui,const char*label,int *n,int lo,int hi){cui_push_id(ui,label);cui_row(ui,.gap=8){cui_text(ui,label,.width=CUI_FILL);if(cui_button(ui,"-",.size=CUI_SIZE_SM)&&*n>lo)(*n)--;cui_textf(ui,"%d",*n);if(cui_button(ui,"+",.size=CUI_SIZE_SM)&&*n<hi)(*n)++;}cui_pop_id(ui);}
static void settings_workspace(cui_ctx*ui){static int category;static char settings_query[64]; cui_column(ui,.width=CUI_FILL,.height=CUI_FILL,.pad=16,.gap=12){cui_row(ui,.gap=8){cui_heading(ui,"Settings",2);cui_search(ui,"settings-query",settings_query,sizeof settings_query,.placeholder="Search settings",.width=CUI_PX(320));cui_spacer(ui);if(cui_button(ui,"Done",.icon=CUI_ICON_CHECK,.variant=CUI_BUTTON_PRIMARY)){settings_save();keys_save();settings_open=false;}}cui_row(ui,.height=CUI_FILL,.gap=16){cui_column(ui,.width=CUI_PX(220),.bg=CUI_COLOR_SURFACE_MUTED,.pad=12,.gap=6){if((!settings_query[0]||strstr("Appearance",settings_query))&&cui_button(ui,"Appearance",.icon=CUI_ICON_PALETTE,.width=CUI_FILL))category=0;if((!settings_query[0]||strstr("Fonts",settings_query))&&cui_button(ui,"Fonts",.icon=CUI_ICON_TYPE,.width=CUI_FILL))category=1;if((!settings_query[0]||strstr("Editor",settings_query))&&cui_button(ui,"Editor",.icon=CUI_ICON_CODE,.width=CUI_FILL))category=2;if((!settings_query[0]||strstr("Keyboard shortcuts",settings_query))&&cui_button(ui,"Keyboard shortcuts",.icon=CUI_ICON_KEYBOARD,.width=CUI_FILL))category=3;if((!settings_query[0]||strstr("Assistant",settings_query))&&cui_button(ui,"Assistant",.icon=CUI_ICON_SPARKLES,.width=CUI_FILL))category=4;}cui_column(ui,.width=CUI_FILL,.height=CUI_FILL,.gap=8,.pad=12){cui_scroll(ui,.id="settings-scroll",.gap=10){if(category==0){cui_heading(ui,"Appearance",3);for(int i=0;i<6;i++){Theme t;theme_builtin(&t,i);if(cui_list_item(ui,t.name,.selected=!strcmp(t.name,theme.name)))choose_theme(ui,i);}if(cui_button(ui,"Import / export theme",.icon=CUI_ICON_PALETTE))theme_open=true;if(cui_button(ui,"Import file icon theme",.icon=CUI_ICON_FOLDER))icons_picker=true;cui_checkbox(ui,"Sidebar on right",&sidebar_right);}else if(category==1){cui_heading(ui,"Font sizes",3);int ed=(int)font_size;number_setting(ui,"Activity icon size",&icon_size,16,40);number_setting(ui,"Interface font size",&ui_size,10,20);number_setting(ui,"Editor font size",&ed,9,32);font_size=ed;number_setting(ui,"Terminal font size",&terminal_size,9,28);}else if(category==2){cui_heading(ui,"Editor",3);cui_checkbox(ui,"Advanced editor",&advanced_mode);cui_checkbox(ui,"Show minimap",&minimap);if(cui_button(ui,indent==4?"Indent: 4 spaces":"Indent: 2 spaces"))indent=indent==4?2:4;}else if(category==3){cui_heading(ui,"Keyboard shortcuts",3);cui_secondary(ui,a.msg);cui_secondary(ui,"Select a shortcut and press a new combination. Use a modifier or function key. Duplicate combinations are rejected.");for(size_t i=0;i<BIND_COUNT;i++){cui_push_id_int(ui,(int)i);cui_row(ui,.gap=8){cui_text(ui,bindings[i].label,.width=CUI_FILL);cui_key_combo old=bindings[i].combo;if(cui_shortcut_recorder(ui,"binding",&bindings[i].combo,.width=CUI_PX(180))){bool conflict=bindings[i].combo.key<=0||bindings[i].combo.key>=CUI_KEY_COUNT||(!bindings[i].combo.mods&&(bindings[i].combo.key<CUI_KEY_F1||bindings[i].combo.key>CUI_KEY_F12));for(size_t j=0;j<BIND_COUNT;j++)if(i!=j&&bindings[j].combo.key==bindings[i].combo.key&&bindings[j].combo.mods==bindings[i].combo.mods)conflict=true;if(conflict){bindings[i].combo=old;status("Invalid or duplicate shortcut");}else keys_save();}}cui_pop_id(ui);}if(cui_button(ui,"Reset shortcuts",.icon=CUI_ICON_REFRESH_CW)){for(size_t i=0;i<BIND_COUNT;i++)bindings[i].combo=defaults[i];keys_save();}}else{assistant_settings(ui);}}}}}}
static json_object *member(json_object*j,const char*k){json_object*v=NULL;return j&&json_object_object_get_ex(j,k,&v)?v:NULL;}
static const char *jstr(json_object*j,const char*k){json_object*v=member(j,k);return v&&json_object_is_type(v,json_type_string)?json_object_get_string(v):NULL;}
static void language_reset(void){semantic_count=0;semantic_doc=0;for(int i=0;i<SERVER_MAX;i++){if(server_slots[i].ctx){lsp_stop(server_slots[i].ctx);free(server_slots[i].ctx);}memset(&server_slots[i],0,sizeof server_slots[i]);}server_active=&server_empty;memset(&server_empty,0,sizeof server_empty);pending_server=NULL;server_root[0]=server_tool[0]=0;synced_id=0;last_sync_check_ms=0;pending_id=0;if(language_result){json_object_put(language_result);language_result=NULL;}lsp_result_open=false;}
static ServerSlot *slot_for(const char*tool,bool create){for(int i=0;i<SERVER_MAX;i++)if(server_slots[i].ctx&&!strcmp(server_slots[i].tool,tool))return &server_slots[i];if(!create)return NULL;for(int i=0;i<SERVER_MAX;i++)if(!server_slots[i].ctx){ServerSlot*s=&server_slots[i];s->ctx=calloc(1,sizeof *s->ctx);if(!s->ctx)return NULL;snprintf(s->tool,sizeof s->tool,"%s",tool);s->epoch=++server_epoch;char*canonical=realpath(root,NULL);int rc=canonical?lsp_start(s->ctx,tool,canonical):-1;free(canonical);if(rc)snprintf(s->ctx->error,sizeof s->ctx->error,"Could not start %s",tool);return s;}return NULL;}
static bool slot_owns_doc(ServerSlot*s,Doc*d){const char*t=lsp_tool(mode(d));return d->path[0]=='/'&&t&&!strcmp(t,s->tool);}
static void sync_slot(ServerSlot*s,Doc*active,bool quiet){Lsp*l=s->ctx;if(!l->ready||!quiet)return;for(int i=0;i<l->doc_count;){char path[PATH];if(lsp_path(l->docs[i].uri,path,sizeof path)){i++;continue;}bool found=false;for(int j=0;j<a.n;j++)if(slot_owns_doc(s,&a.d[j])&&!strcmp(a.d[j].path,path)){found=true;break;}if(!found&&!lsp_close_document(l,path))continue;i++;}
 /* Prioritize the focused file; then queue at most two other changed buffers. */
 int budget=3;for(int k=-1;k<a.n&&budget;k++){Doc*d=k<0?active:&a.d[k];if(!d||(k>=0&&d==active)||!slot_owns_doc(s,d))continue;bool is_active=d==active;if(d->lsp_epoch!=s->epoch||d->lsp_generation!=d->generation){if(l->tn-l->ts>2u*CAP)break;if(!lsp_sync_document(l,d->path,lsp_language(mode(d)),d->code,is_active)){d->lsp_epoch=s->epoch;d->lsp_generation=d->generation;budget--;}}else if(is_active)lsp_activate(l,d->path);}}
static void language_tick(bool force){
 if(!lsp_enabled)return;
 if(strcmp(trusted_root,root)){language_reset();lsp_enabled=false;status("Workspace changed; enable language servers again if trusted");return;}
 Doc*d=current();const char*tool=d&&d->path[0]=='/'?lsp_tool(mode(d)):NULL;ServerSlot*slot=tool?slot_for(tool,true):NULL;
 Lsp*prev=server_active;server_active=slot?slot->ctx:&server_empty;if(prev!=server_active||!d||d->id!=synced_id){synced_id=0;last_sync_check_ms=0;if(slot&&d)lsp_activate(slot->ctx,d->path);}snprintf(server_tool,sizeof server_tool,"%s",tool?tool:"");
 for(int i=0;i<SERVER_MAX;i++)if(server_slots[i].ctx)lsp_poll(server_slots[i].ctx);
 unsigned long long now=monotonic_ms();bool fresh=d&&slot&&(synced_id!=d->id||d->lsp_epoch!=slot->epoch);bool quiet=force||fresh||(now-last_edit_ms>=180&&now-last_sync_check_ms>=100);
 if(quiet){last_sync_check_ms=now;for(int i=0;i<SERVER_MAX;i++)if(server_slots[i].ctx)sync_slot(&server_slots[i],d,true);}
 if(d&&slot&&server.ready&&d->lsp_epoch==slot->epoch&&d->lsp_generation==d->generation){if(synced_id!=d->id||quiet){lsp_activate(&server,d->path);if(synced_id!=d->id||strcmp(synced,d->code)){strcpy(synced,d->code);synced_id=d->id;}}}
 if(pending_id>0&&time(NULL)-pending_since>10){if(pending_server)lsp_discard(pending_server,pending_id);pending_id=0;pending_server=NULL;status("Language request timed out");}
 if(pending_id>0&&pending_server){json_object*r=lsp_take(pending_server,pending_id);if(r){if(pending_kind==6){if(d&&pending_server==server_active&&d->id==pending_doc&&server.version==pending_version&&!strcmp(synced,d->code)){semantic_count=0;if(semantic_decode(d->code,member(member(r,"result"),"data"),server.semantic_legend,semantic_spans,8192,&semantic_count))semantic_count=0;semantic_doc=d->id;semantic_generation=d->generation;semantic_epoch=d->lsp_epoch;semantic_version=server.version;}json_object_put(r);}else if(d&&pending_server==server_active&&d->id==pending_doc&&server.version==pending_version&&d->cursor==pending_cursor&&!strcmp(synced,d->code)){if(language_result)json_object_put(language_result);language_result=r;lsp_result_open=true;}else json_object_put(r);pending_id=0;pending_server=NULL;}}
 if(!lsp_result_open&&semantic_enabled&&advanced_mode&&quiet&&!force&&d&&server.ready&&server.semantic_legend&&synced_id==d->id&&d->lsp_generation==d->generation&&pending_id<=0&&(semantic_doc!=d->id||semantic_generation!=d->generation||semantic_epoch!=d->lsp_epoch||semantic_version!=server.version)){pending_id=lsp_request(&server,"textDocument/semanticTokens/full",0,0);if(pending_id>0){pending_server=server_active;pending_doc=d->id;pending_kind=6;pending_version=server.version;pending_since=time(NULL);semantic_doc=d->id;semantic_generation=d->generation;semantic_epoch=d->lsp_epoch;semantic_version=server.version;semantic_count=0;}}
}
static void language_request(int kind){language_tick(true);Doc*d=current();if(!lsp_enabled||!server.ready||!d||synced_id!=d->id||strcmp(synced,d->code)||pending_id>0){status("Language server not ready; use Language > Start server");return;}
 int line,col;lsp_position(d->code,(size_t)clamp(d->cursor,0,(int)strlen(d->code)),&line,&col);const char*m=kind==1?"textDocument/completion":kind==2?"textDocument/hover":kind==4?"textDocument/references":kind==5?"textDocument/rename":"textDocument/definition";
 pending_id=lsp_request_ex(&server,m,line,col,kind==5?rename_name:NULL);pending_server=server_active;pending_doc=d->id;pending_kind=kind;pending_version=server.version;pending_cursor=d->cursor;pending_since=time(NULL);status(pending_id>0?"Language request sent":"Language request failed");}
static void completion_insert(json_object*item){Doc*d=current();if(!d||d->id!=pending_doc||server.version!=pending_version||d->cursor!=pending_cursor||strcmp(synced,d->code)){status("Completion expired");return;}
 if(json_object_get_int(member(item,"insertTextFormat"))==2||member(item,"additionalTextEdits")||member(item,"command")){status("Complex completion not supported");return;}
 const char*text=jstr(item,"insertText");json_object*edit=member(item,"textEdit");size_t lo=(size_t)clamp(d->cursor,0,(int)strlen(d->code)),hi=lo;
 if(edit){json_object*r=member(edit,"range"),*st=member(r,"start"),*en=member(r,"end");text=jstr(edit,"newText");if(!st||!en||lsp_offset(d->code,json_object_get_int(member(st,"line")),json_object_get_int(member(st,"character")),&lo)||lsp_offset(d->code,json_object_get_int(member(en,"line")),json_object_get_int(member(en,"character")),&hi)){status("Unsupported completion edit");return;}}
 else {size_t end;if(edit_word(d->code,lo,&lo,&end))hi=end;}
 if(!text)text=jstr(item,"label");
 if(!text||hi<lo||strlen(d->code)-(hi-lo)+strlen(text)>=CAP){status("Invalid completion");return;}snapshot(d);size_t n=strlen(text);memmove(d->code+lo+n,d->code+hi,strlen(d->code+hi)+1);memcpy(d->code+lo,text,n);d->dirty=true;d->generation++;last_edit_ms=monotonic_ms();d->revision++;lsp_result_open=false;status("Completion inserted");}
static void definition_open(json_object*loc){const char*uri=jstr(loc,"uri");json_object*r=member(loc,"range");if(!uri){uri=jstr(loc,"targetUri");r=member(loc,"targetSelectionRange");}char path[PATH];if(!uri||lsp_path(uri,path,sizeof path)){status("Unsupported definition URI");return;}load(path);if(current()&&!strcmp(current()->path,path)){goto_line=json_object_get_int(member(member(r,"start"),"line"))+1;lsp_result_open=false;}}
static bool rename_add(const char*uri,json_object*edits){char path[PATH];if(!uri||lsp_path(uri,path,sizeof path)||rename_count==MAX)return false;Doc*d=NULL;for(int i=0;i<a.n;i++)if(!strcmp(a.d[i].path,path))d=&a.d[i];if(!d)return false;for(int i=0;i<rename_count;i++)if(rename_targets[i].id==d->id)return false;char*out=lsp_apply_edits(d->code,edits,CAP);if(!out)return false;rename_targets[rename_count++]=(RenameTarget){d->id,d->generation,out};return true;}
static bool rename_plan(json_object*r){rename_clear();json_object*changes=member(r,"changes"),*docs=member(r,"documentChanges");if(changes&&json_object_is_type(changes,json_type_object)){json_object_object_foreach(changes,uri,edits){if(!rename_add(uri,edits))goto fail;}}else if(docs&&json_object_is_type(docs,json_type_array)){for(size_t i=0;i<json_object_array_length(docs);i++){json_object*j=json_object_array_get_idx(docs,i),*td=member(j,"textDocument"),*ver=member(td,"version");const char*uri=jstr(td,"uri");if(ver&&!json_object_is_type(ver,json_type_null)){bool match=false;for(int k=0;k<server.doc_count;k++)if(uri&&!strcmp(server.docs[k].uri,uri)&&server.docs[k].version==json_object_get_int(ver))match=true;if(!match)goto fail;}if(!rename_add(uri,member(j,"edits")))goto fail;}}else goto fail;if(!rename_count)goto fail;rename_review=true;return true;fail:rename_clear();return false;}
static void rename_apply(void){for(int i=0;i<rename_count;i++){Doc*d=NULL;for(int j=0;j<a.n;j++)if(a.d[j].id==rename_targets[i].id)d=&a.d[j];if(!d||d->generation!=rename_targets[i].generation){status("Rename review expired; request again");rename_clear();return;}}for(int i=0;i<rename_count;i++)for(int j=0;j<a.n;j++)if(a.d[j].id==rename_targets[i].id){Doc*d=&a.d[j];strcpy(d->code,rename_targets[i].after);d->dirty=true;d->revision++;d->generation++;}last_edit_ms=monotonic_ms();rename_clear();status("Rename applied to buffers; Save all to write to disk");}
static void language_dialogs(cui_ctx*ui){
 cui_dialog(ui,"Rename symbol",&rename_open,.width=480){cui_input(ui,"new-symbol",rename_name,sizeof rename_name,.placeholder="New identifier");cui_dialog_footer(ui){if(cui_button(ui,"Request rename")&&rename_name[0]){rename_open=false;language_request(5);}}}
 cui_dialog(ui,"Review workspace rename",&rename_review,.width=820){static int selected=0;static int change=-1;if(selected>=rename_count)selected=0;cui_secondary(ui,"Review all changed buffers. Nothing is written to disk automatically.");for(int i=0;i<rename_count;i++){Doc*d=NULL;for(int j=0;j<a.n;j++)if(a.d[j].id==rename_targets[i].id)d=&a.d[j];if(d){cui_push_id_int(ui,i);if(cui_list_item(ui,d->name,.selected=i==selected)){selected=i;change=-1;}cui_pop_id(ui);}}if(rename_count&&selected<rename_count){Doc*d=NULL;for(int j=0;j<a.n;j++)if(a.d[j].id==rename_targets[selected].id)d=&a.d[j];if(d)cui_diff_view(ui,"rename-diff",d->code,rename_targets[selected].after,.mode=CUI_DIFF_SPLIT,.height=300,.current=&change,.language=lang(d));}cui_dialog_footer(ui){if(cui_button(ui,"Cancel",.icon=CUI_ICON_X))rename_clear();if(rename_count&&cui_button(ui,"Apply to open buffers"))rename_apply();}}

 cui_dialog(ui,"Language Intelligence",&intelligence_open,.width=520){bool before=lsp_enabled;cui_checkbox(ui,"Enable local language servers",&lsp_enabled);cui_checkbox(ui,"Semantic highlighting (advanced editor)",&semantic_enabled);if(lsp_enabled&&!before)snprintf(trusted_root,sizeof trusted_root,"%s",root);if(!lsp_enabled&&before)language_reset();cui_text(ui,server.error[0]?server.error:server.ready?"Connected":server.pid?"Initializing":"Not connected");cui_text(ui,server_tool[0]?server_tool:"Open a supported saved file");cui_secondary(ui,"Only enable in trusted workspaces. Servers run with your user permissions.");if(cui_button(ui,"Restart server")){language_reset();lsp_enabled=true;snprintf(trusted_root,sizeof trusted_root,"%s",root);}if(cui_button(ui,"Problems",.icon=CUI_ICON_LIST)){problems_open=true;intelligence_open=false;}}
 cui_dialog(ui,"Problems",&problems_open,.width=620){cui_textf(ui,"%d diagnostics in active document",server.count);cui_scroll(ui,.id="diagnostics",.gap=3){for(int i=0;i<server.count;i++){Diagnostic*d=&server.diag[i];char label[600];snprintf(label,sizeof label,"%s %d:%d  %s##%d",d->severity==1?"Error":d->severity==2?"Warning":"Info",d->line+1,d->col+1,d->text,i);if(cui_list_item(ui,label)){goto_line=d->line+1;problems_open=false;}}}}
 cui_dialog(ui,pending_kind==1?"Language completions":pending_kind==2?"Hover information":pending_kind==4?"Find references":pending_kind==5?"Rename result":"Go to definition",&lsp_result_open,.width=600){json_object*r=member(language_result,"result");if(member(language_result,"error"))cui_secondary(ui,"Server returned an error");else if(!r)cui_secondary(ui,"No result");else if(pending_kind==1){json_object*items=json_object_is_type(r,json_type_array)?r:member(r,"items");cui_scroll(ui,.id="lsp-completion",.gap=1){for(size_t i=0;items&&json_object_is_type(items,json_type_array)&&i<json_object_array_length(items)&&i<100;i++){json_object*it=json_object_array_get_idx(items,i);const char*label=jstr(it,"label");if(label){cui_push_id_int(ui,(int)i);if(cui_list_item(ui,label))completion_insert(it);cui_pop_id(ui);}}}}else if(pending_kind==5){cui_secondary(ui,"Rename edits can only target already-open documents. Open affected files and retry if needed.");if(cui_button(ui,"Review proposed edits")){if(rename_plan(r)){lsp_result_open=false;}else status("Rename cannot be applied: unsupported edits or a target is not open");}}else if(pending_kind==2){json_object*c=member(r,"contents");const char*str=c?json_object_get_string(c):NULL;cui_scroll(ui,.id="hover-text",.gap=4){cui_text(ui,str?str:"No hover information");}}else{if(json_object_is_type(r,json_type_array)){for(size_t i=0;i<json_object_array_length(r)&&i<30;i++){json_object*loc=json_object_array_get_idx(r,i);const char*u=jstr(loc,"uri");if(!u)u=jstr(loc,"targetUri");cui_push_id_int(ui,(int)i);if(cui_button(ui,u?u:"Definition"))definition_open(loc);cui_pop_id(ui);}}else if(cui_button(ui,"Open definition"))definition_open(r);}}
}
static void theme_dialog(cui_ctx*ui){cui_dialog(ui,"Color Themes",&theme_open,.width=460){cui_textf(ui,"Active: %s",theme.name);for(int i=0;i<6;i++){Theme t;theme_builtin(&t,i);if(cui_list_item(ui,t.name,.selected=!strcmp(theme.name,t.name)))choose_theme(ui,i);}cui_dialog_footer(ui){if(cui_button(ui,"Import JSON")){theme_import=true;theme_open=false;}if(cui_button(ui,"Export JSON")){theme_export=true;theme_open=false;}}}
 if(cui_file_picker(ui,"theme-import",&theme_import,theme_io,sizeof theme_io,.filter="*.json;*.ftheme")){if(!theme_load(&theme,theme_io)){a.dark=theme.dark;cui_set_theme(ui,a.dark?CUI_THEME_DARK:CUI_THEME_LIGHT);persist_theme();status("Theme imported");}else status("Invalid theme JSON");}
 if(cui_file_picker(ui,"theme-export",&theme_export,theme_io,sizeof theme_io,.save=true,.name="folio-theme.json"))status(theme_save(&theme,theme_io)?"Theme export failed":"Theme exported");}
static Doc *doc_by_id(int id){for(int i=0;i<a.n;i++)if(a.d[i].id==id)return &a.d[i];return NULL;}
static void open_markdown(void){Doc*d=current();if(!d){status("Open a Markdown document first");return;}markdown_id=d->id;markdown_open=true;}
static void open_saved_diff(void){Doc*d=current();if(!d||!d->path[0]||read_text(d->path,diff_before,sizeof diff_before)){status("Cannot read saved file for comparison");return;}diff_id=d->id;diff_current=-1;diff_open=true;}
static void preview_select(int kind){if(preview_busy){status("Preview is still loading");return;}preview_kind=kind;preview_picker=true;}
static void git_file(bool stage){Doc*d=current();if(!d||!d->path[0]){status("Open a saved file first");return;}char *args[]={"git",stage?"add":"restore",stage?"--":"--staged",stage?d->path:"--",stage?NULL:d->path,NULL};run_job(args,root);}
static void graph_start(void){
 if(graph_job.pid&&folio_result_tag_matches(&graph_tag,graph_generation,root))return;
 if(graph_job.pid)job_stop(&graph_job);
 if(git_info.pid)job_stop(&git_info);
 git_info_busy=false;
 char *args[]={"git","--no-pager","log","--topo-order","--all","--format=%H%x09%P%x09%an%x09%ar%x09%D%x09%s","-n","100",NULL};
 graph_open=true;graph_selected=-1;snprintf(graph_root,sizeof graph_root,"%s",root);graph_error[0]=0;memset(&git_graph,0,sizeof git_graph);
 folio_result_tag_begin(&graph_tag,++graph_generation,root);
 graph_busy=job_start(&graph_job,root,args)==0;
 if(!graph_busy)snprintf(graph_error,sizeof graph_error,"Could not start git");
}
static void graph_tick(void){
 if(git_info_busy){job_poll(&git_info);if(!git_info.pid)git_info_busy=false;}
 if(graph_open&&strcmp(graph_root,root)){graph_start();git_panel_refresh();return;}
 if(!graph_busy)return;
 job_poll(&graph_job);
 if(!graph_job.pid){
  graph_busy=false;
  if(!folio_result_tag_matches(&graph_tag,graph_generation,root)){memset(&git_graph,0,sizeof git_graph);return;}
  if(graph_job.exit_code||git_graph_parse(&git_graph,graph_job.output))snprintf(graph_error,sizeof graph_error,"Git log failed or graph exceeds lane limits");
 }
}
static void graph_paint(cui_ctx*ui,cui_rect r,void*u){int i=*(int*)u;GitNode*n=&git_graph.nodes[i];float base=r.x+12,step=14,y=r.y+r.h/2;unsigned colors[]={0x85b4f5,0xd8a38b,0xa6d698,0xc792ea,0xe8c85b};if(i==graph_selected)cui_draw_rect(ui,r,CUI_CORNERS(10),CUI_TOKEN_COLOR(CUI_TOKEN_ACTIVE));cui_push_clip(ui,r);for(int j=0;j<=i;j++){GitNode*q=&git_graph.nodes[j];for(int k=0;k<q->parent_count;k++){int end=q->parent_row[k];if(end<0)end=git_graph.count;if(i<j||i>end)continue;int lane=q->parent_lane[k];float x=base+lane*step; if(i==j){cui_draw_line(ui,(cui_vec2){base+q->lane*step,y},(cui_vec2){x,r.y+r.h},1.5f,CUI_RGB(colors[lane%5]));}else if(i==end)cui_draw_line(ui,(cui_vec2){x,r.y},(cui_vec2){base+n->lane*step,y},1.5f,CUI_RGB(colors[lane%5]));else cui_draw_line(ui,(cui_vec2){x,r.y},(cui_vec2){x,r.y+r.h},1.5f,CUI_RGB(colors[lane%5]));}}cui_draw_circle(ui,(cui_vec2){base+n->lane*step,y},3.5f,CUI_RGB(colors[n->lane%5]));float tx=base+git_graph.lanes*step+10;if(n->refs[0]){cui_draw_rect(ui,(cui_rect){tx,r.y+8,86,20},CUI_CORNERS(10),CUI_COLOR_ACCENT);cui_draw_text(ui,CUI_FONT_MEDIUM,11,(cui_vec2){tx+8,r.y+12},CUI_COLOR_FOREGROUND,n->refs,(int)strlen(n->refs)>12?12:(int)strlen(n->refs));tx+=94;}cui_draw_text(ui,CUI_FONT_BODY,13,(cui_vec2){tx,r.y+9},CUI_COLOR_FOREGROUND,n->subject,(int)strlen(n->subject));char meta[160];snprintf(meta,sizeof meta,"%s  %s",n->author,n->relative);cui_draw_text(ui,CUI_FONT_BODY,11,(cui_vec2){r.x+r.w-190,r.y+11},CUI_COLOR_TEXT_SECONDARY,meta,(int)strlen(meta));cui_pop_clip(ui);}
static bool ext_open,ext_picker;static char ext_path[PATH],ext_query[128],ext_tool[PATH],ext_id[128];
static Job ext_job;static char ext_action[32];static bool ext_loaded;static char ext_command[256],ext_theme_file[PATH];static bool ext_trust;
static void ext_request(const char *action,const char *arg){
 if(!ext_tool[0]){status("Extension manager not found");return;}
 if(ext_job.pid){status("Extension operation busy");return;}char *args[]={"python3",ext_tool,(char*)action,(char*)arg,NULL};
 if(!job_start(&ext_job,root,args))snprintf(ext_action,sizeof ext_action,"%s",action);else status("Could not start extension manager");
}
static void ext_extra(bool run){
 if(!ext_tool[0]||ext_job.pid||!ext_id[0])return;
 if(run){if(!ext_trust||!ext_command[0])return;char *args[]={"python3",ext_tool,"run",ext_id,ext_command,"--trust",NULL};if(!job_start(&ext_job,root,args)){strcpy(ext_action,"run");ext_trust=false;}}
 else {char tmp[]="/tmp/folio-theme-XXXXXX";int fd=mkstemp(tmp);if(fd<0){status("Cannot create theme file");return;}close(fd);strcpy(ext_theme_file,tmp);char *args[]={"python3",ext_tool,"theme",ext_id,"0",ext_theme_file,NULL};if(!job_start(&ext_job,root,args))strcpy(ext_action,"theme");else {unlink(ext_theme_file);ext_theme_file[0]=0;}}
}
static void ext_tick(cui_ctx *ui){bool running=ext_job.pid>0;job_poll(&ext_job);if(!running||ext_job.pid)return;
 if(!strcmp(ext_action,"theme")){if(!ext_job.exit_code&&!theme_load(&theme,ext_theme_file)){a.dark=theme.dark;cui_set_theme(ui,a.dark?CUI_THEME_DARK:CUI_THEME_LIGHT);persist_theme();status("Extension theme applied");}else status("Could not apply extension theme");unlink(ext_theme_file);ext_theme_file[0]=0;}
 if(!ext_job.exit_code&&(!strcmp(ext_action,"install")||!strcmp(ext_action,"download")||!strcmp(ext_action,"remove"))){status("Extension operation completed");ext_request("list",NULL);}
}
static void extensions_ui(cui_ctx*ui){if(cui_file_picker(ui,"extension-file",&ext_picker,ext_path,sizeof ext_path,.filter="*.vsix"))ext_request("install",ext_path);}
static void extensions_workspace(cui_ctx*ui){
 if(!ext_loaded){ext_loaded=true;ext_request("list",NULL);}
 cui_column(ui,.width=CUI_FILL,.height=CUI_FILL,.pad=12,.gap=10){
  cui_row(ui,.gap=8){cui_heading(ui,"Extensions",2);cui_spacer(ui);if(cui_button(ui,"Back to editor",.icon=CUI_ICON_ARROW_LEFT))ext_open=false;}
  static float ratio=.40f;
  cui_split(ui,"extensions-workspace",&ratio,.min_first=230,.min_second=260){
   cui_column(ui,.width=CUI_FILL,.height=CUI_FILL,.bg=CUI_COLOR_SURFACE_MUTED,.pad=12,.gap=8){
    cui_heading(ui,"Marketplace",3);cui_secondary(ui,"Open VSX  /  VSIX compatible");cui_search(ui,"ext-query",ext_query,sizeof ext_query,.placeholder="Search extensions");
    cui_row(ui,.gap=6){if(cui_button(ui,"Search",.icon=CUI_ICON_SEARCH,.variant=CUI_BUTTON_PRIMARY)&&ext_query[0])ext_request("search",ext_query);if(cui_button(ui,"Installed",.icon=CUI_ICON_PACKAGE))ext_request("list",NULL);}
    if(cui_button(ui,"Install from VSIX",.icon=CUI_ICON_DOWNLOAD))ext_picker=true;
    if(ext_job.pid)cui_secondary(ui,"Working...");else if(ext_job.exit_code)cui_secondary(ui,"Operation failed; see output below.");
    cui_scroll(ui,.id="extension-results",.gap=6){const char *p=ext_job.output;int row=0;while(*p){const char *end=strchr(p,'\n');size_t n=end?(size_t)(end-p):strlen(p);char label[512];if(n>=sizeof label)n=sizeof label-1;memcpy(label,p,n);label[n]=0;cui_push_id_int(ui,row++);if(cui_list_item(ui,label)){size_t k=strcspn(label," \t");if(k>0&&k<sizeof ext_id&&strchr(label,'.')){memcpy(ext_id,label,k);ext_id[k]=0;}}cui_pop_id(ui);if(!end)break;p=end+1;}}
   }
   cui_split_next(ui);
   cui_column(ui,.width=CUI_FILL,.height=CUI_FILL,.bg=CUI_COLOR_SURFACE_MUTED,.pad=16,.gap=12){
    cui_heading(ui,"Extension details",2);cui_input(ui,"ext-id",ext_id,sizeof ext_id,.placeholder="publisher.extension");
    cui_secondary(ui,"Select a result or enter its extension ID.");
    cui_row(ui,.gap=8){if(cui_button(ui,"Install",.icon=CUI_ICON_DOWNLOAD,.variant=CUI_BUTTON_PRIMARY)&&ext_id[0])ext_request("download",ext_id);if(cui_button(ui,"Remove",.icon=CUI_ICON_TRASH_2)&&ext_id[0])ext_request("remove",ext_id);}
    cui_heading(ui,"Compatibility",3);cui_row(ui,.gap=6){cui_text(ui,"VSIX",.font=CUI_FONT_MEDIUM);cui_text(ui,"Open VSX",.font=CUI_FONT_MEDIUM);cui_text(ui,"Themes",.font=CUI_FONT_MEDIUM);}cui_secondary(ui,"Theme conversion and explicit trusted JS command execution are available through the extension CLI. Full VS Code API, TextMate and webviews are not implemented.");
    if(cui_button(ui,"Inspect installed extension")&&ext_id[0])ext_request("inspect",ext_id);
    if(cui_button(ui,"Apply first color theme")&&ext_id[0])ext_extra(false);
    cui_heading(ui,"Runtime",3);cui_input(ui,"extension-command",ext_command,sizeof ext_command,.placeholder="Extension command ID");cui_checkbox(ui,"Trust this code (full user privileges)",&ext_trust);if(cui_button(ui,"Run command",.icon=CUI_ICON_PLAY)&&ext_trust)ext_extra(true);cui_secondary(ui,"Node.js starts only for explicitly trusted commands. Not a security sandbox.");
    if(!ext_tool[0])cui_secondary(ui,"Extension manager missing. Reinstall Folio or run from the source build.");
   }
  }
 }
}
static void git_detail(const char *hash){
 char context[PATH+80];
 snprintf(context,sizeof context,"%s\n%s",root,hash);
 if(git_info.pid&&folio_result_tag_matches(&git_info_tag,git_info_generation,context))return;
 if(git_info.pid)job_stop(&git_info);
 char *args[]={"git","--no-pager","show","--no-ext-diff","--no-color","--format=fuller","--stat","--patch",(char*)hash,NULL};
 folio_result_tag_begin(&git_info_tag,++git_info_generation,context);
 git_info.output[0]=0;git_info.len=0;
 git_info_busy=job_start(&git_info,root,args)==0;
}
static void team_git(int action){char *fetch[]={"git","fetch","--all",NULL};char *pull[]={"git","pull","--ff-only",NULL};char *push[]={"git","push",NULL};char *remote[]={"git","remote","-v",NULL};run_job(action==0?fetch:action==1?pull:action==2?push:remote,root);}
static Job git_status_job,git_branches_job;static bool git_panel_loaded;static char git_panel_root[PATH];
static unsigned long git_panel_generation;
static FolioResultTag git_status_tag,git_branches_tag;
static void git_panel_refresh(void){
 if(git_status_job.pid)job_stop(&git_status_job);
 if(git_branches_job.pid)job_stop(&git_branches_job);
 git_status_job.output[0]=0;git_status_job.len=0;git_status_job.exit_code=0;
 git_branches_job.output[0]=0;git_branches_job.len=0;git_branches_job.exit_code=0;
 ++git_panel_generation;
 folio_result_tag_begin(&git_status_tag,git_panel_generation,root);
 folio_result_tag_begin(&git_branches_tag,git_panel_generation,root);
 {char *args[]={"git","-c","color.status=false","status","--short","--branch",NULL};job_start(&git_status_job,root,args);}
 {char *args[]={"git","--no-pager","branch","--all","--no-color",NULL};job_start(&git_branches_job,root,args);}
 snprintf(git_panel_root,sizeof git_panel_root,"%s",root);git_panel_loaded=true;
}
static void git_panel_tick(void){
 job_poll(&git_status_job);
 job_poll(&git_branches_job);
 if(!folio_result_tag_matches(&git_status_tag,git_panel_generation,root)){
  git_status_job.output[0]=0;git_status_job.len=0;
 }
 if(!folio_result_tag_matches(&git_branches_tag,git_panel_generation,root)){
  git_branches_job.output[0]=0;git_branches_job.len=0;
 }
}
static const char *git_panel_status_text(void){
 return folio_result_tag_matches(&git_status_tag,git_panel_generation,root)
  ? git_status_job.output : "Reading repository status...";
}
static const char *git_panel_branches_text(void){
 return folio_result_tag_matches(&git_branches_tag,git_panel_generation,root)
  ? git_branches_job.output : "Reading branches...";
}
static void git_colored_patch(cui_ctx *ui,const char *p){
 int rows=0;while(*p&&rows<1500){const char *end=strchr(p,'\n');size_t n=end?(size_t)(end-p):strlen(p);char line[2048];if(n>=sizeof line)n=sizeof line-1;memcpy(line,p,n);line[n]=0;
 cui_color color=CUI_COLOR_FOREGROUND;
 if(!strncmp(line,"diff --git",10)||!strncmp(line,"index ",6)||!strncmp(line,"+++ ",4)||!strncmp(line,"--- ",4)||!strncmp(line,"@@",2))color=CUI_RGB(a.dark?0x9db9fa:0x2455a4);
 else if(line[0]=='+')color=CUI_RGB(a.dark?0x91d5a2:0x176b38);else if(line[0]=='-')color=CUI_RGB(a.dark?0xff9aab:0xb42335);
 cui_text(ui,line[0]?line:" ",.font=CUI_FONT_MONO,.size=12,.color=color);rows++;if(!end)break;p=end+1;}
 if(*p)cui_secondary(ui,"Patch display limited to 1500 lines.");
}
static bool git_detail_current(void){
 char context[PATH+80];
 if(graph_selected<0||graph_selected>=git_graph.count)return false;
 snprintf(context,sizeof context,"%s\n%s",root,git_graph.nodes[graph_selected].hash);
 return folio_result_tag_matches(&git_info_tag,git_info_generation,context);
}
static void git_workspace(cui_ctx*ui){
 if(!git_panel_loaded||strcmp(git_panel_root,root))git_panel_refresh();
 cui_column(ui,.width=CUI_FILL,.height=CUI_FILL,.gap=10,.pad=10){
  cui_row(ui,.gap=8){cui_heading(ui,"Source Control",2);cui_spacer(ui);if(cui_button(ui,"Refresh",.icon=CUI_ICON_REFRESH_CW)){graph_start();git_panel_refresh();}if(cui_button(ui,"Back to editor",.icon=CUI_ICON_ARROW_LEFT))graph_open=false;}
  static float left=.26f,ratio=.60f;
  cui_split(ui,"git-source-split",&left,.min_first=205,.min_second=420){
   cui_column(ui,.width=CUI_FILL,.height=CUI_FILL,.bg=CUI_COLOR_SURFACE_MUTED,.pad=12,.gap=8){
    cui_text(ui,base(root),.font=CUI_FONT_MEDIUM,.size=14);
    cui_input(ui,"git-inline-message",git_message,sizeof git_message,.placeholder="Commit message");
    if(cui_button(ui,"Commit",.icon=CUI_ICON_CHECK,.variant=CUI_BUTTON_PRIMARY)&&git_message[0]&&!job.pid){char *args[]={"git","commit","-m",git_message,NULL};run_job(args,root);}
    cui_row(ui,.gap=4){if(cui_button(ui,"Stage file",.icon=CUI_ICON_PLUS))git_file(true);if(cui_button(ui,"Unstage",.icon=CUI_ICON_UNDO_2))git_file(false);}
    cui_heading(ui,"Branches",3);if(cui_button(ui,"New branch",.icon=CUI_ICON_GIT_BRANCH))git_branch_open=true;
    cui_scroll(ui,.id="branch-list",.gap=3){cui_text(ui,git_panel_branches_text(),.font=CUI_FONT_MONO,.size=12);}
    cui_heading(ui,"Changed Files",3);cui_scroll(ui,.id="changed-files",.gap=3){cui_text(ui,git_panel_status_text(),.font=CUI_FONT_MONO,.size=12);}
    cui_heading(ui,"Repositories",3);cui_row(ui,.gap=4){if(cui_button(ui,"Fetch",.icon=CUI_ICON_DOWNLOAD))team_git(0);if(cui_button(ui,"Pull",.icon=CUI_ICON_ARROW_DOWN))team_git(1);if(cui_button(ui,"Push",.icon=CUI_ICON_UPLOAD))team_git(2);}
    if(cui_button(ui,"Remotes",.icon=CUI_ICON_GIT_BRANCH))team_git(3);
    if(job.pid)cui_secondary(ui,"Git operation running...");else if(job.len)cui_secondary(ui,job.exit_code?"Last command failed":"Last command finished");
    if(cui_button(ui,"Command output",.icon=CUI_ICON_TERMINAL)){graph_open=false;output_panel=true;}
   }
   cui_split_next(ui);
   cui_split(ui,"git-detail-split",&ratio,.min_first=220,.min_second=180){
    cui_column(ui,.height=CUI_FILL,.width=CUI_FILL,.pad=12,.gap=8){cui_row(ui,.gap=8){cui_column(ui,.gap=2){cui_heading(ui,"Commit Graph",2);cui_secondary(ui,"History, branches, and merges");}cui_spacer(ui);cui_text(ui,"Graph",.font=CUI_FONT_MEDIUM);cui_text(ui,"List",.color=CUI_COLOR_TEXT_SECONDARY);}static char graph_query[96];cui_search(ui,"graph-query",graph_query,sizeof graph_query,.placeholder="Search commits...");cui_textf(ui,"%d commits",git_graph.count);
     if(graph_busy)cui_secondary(ui,"Reading commit history...");else if(graph_error[0])cui_secondary(ui,graph_error);else cui_scroll(ui,.id="graph-scroll",.gap=0){for(int i=0;i<git_graph.count;i++){if(graph_query[0]&&!strstr(git_graph.nodes[i].subject,graph_query)&&!strstr(git_graph.nodes[i].author,graph_query)&&!strstr(git_graph.nodes[i].hash,graph_query))continue;cui_push_id_int(ui,i);cui_canvas_result rr=cui_canvas(ui,"graph-row",CUI_FILL,CUI_PX(48),graph_paint,&i,sizeof i);if(rr.clicked&&!git_info_busy){graph_selected=i;git_detail(git_graph.nodes[i].hash);}cui_pop_id(ui);}}
    }
    cui_split_next(ui);
    cui_column(ui,.height=CUI_FILL,.width=CUI_FILL,.bg=CUI_COLOR_SURFACE_MUTED,.pad=12,.gap=10){cui_heading(ui,"Commit Details",3);if(git_info_busy)cui_secondary(ui,"Reading commit...");else if(graph_selected>=0&&graph_selected<git_graph.count){cui_text(ui,git_graph.nodes[graph_selected].subject,.font=CUI_FONT_MEDIUM,.size=15);cui_textf(ui,"%.8s  %s",git_graph.nodes[graph_selected].hash,git_graph.nodes[graph_selected].refs);cui_textf(ui,"%s  %s",git_graph.nodes[graph_selected].author,git_graph.nodes[graph_selected].relative);cui_scroll(ui,.id="commit-details",.gap=4){if(git_detail_current())git_colored_patch(ui,git_info.output);else cui_secondary(ui,"Reading commit...");}}else cui_secondary(ui,"Select a commit to inspect its author, changes and patch.");}
   }
  }
 }
}
static void extra_dialogs(cui_ctx*ui){


 if(cui_file_picker(ui,"image-picker",&image_picker,image_path,sizeof image_path,.filter="*.png;*.jpg;*.jpeg")){struct stat st;if(!stat(image_path,&st)&&S_ISREG(st.st_mode)&&st.st_size<=16*1024*1024){if(image_texture)cui_image_destroy(ui,image_texture);image_texture=cui_image_load(ui,image_path,&image_w,&image_h);memset(&image_view,0,sizeof image_view);image_open=image_texture!=0;if(!image_open)status("Image load failed");}else status("Image missing or exceeds 16 MiB file limit");}
 cui_dialog(ui,"Image preview",&image_open,.width=840){if(image_texture)cui_image_viewer(ui,"image-view",image_texture,image_w,image_h,&image_view,.height=CUI_PX(420),.checkerboard=true);}
 if(!image_open&&image_texture){cui_image_destroy(ui,image_texture);image_texture=0;}
 if(cui_file_picker(ui,"icon-theme-picker",&icons_picker,icons_path,sizeof icons_path,.filter="*.json")){status(icon_theme_load(&file_icons,icons_path)?"Invalid icon theme":"Icon theme loaded");}

 if(cui_file_picker(ui,"preview-file",&preview_picker,preview_path,sizeof preview_path)){if(pv_start(&preview_worker,preview_kind,preview_path))status("Cannot start preview");else {preview_busy=true;preview_dialog=true;preview_text[0]=0;}}
 if(preview_busy&&pv_result(&preview_worker,preview_text,sizeof preview_text))preview_busy=false;
 if(preview_busy&&!preview_dialog)pv_cancel(&preview_worker);
 cui_dialog(ui,"Read-only file preview",&preview_dialog,.width=840){cui_text(ui,preview_path,.nowrap=true);if(preview_busy){cui_secondary(ui,"Loading in background...");if(cui_button(ui,"Cancel preview",.icon=CUI_ICON_X))pv_cancel(&preview_worker);}else cui_code_editor(ui,"file-preview",preview_text,sizeof preview_text,.read_only=true,.height=420,.lang="text",.size=12,.no_line_numbers=true);}
 Doc*m=doc_by_id(markdown_id);if(!m)markdown_open=false;
 cui_dialog(ui,"Markdown preview",&markdown_open,.width=780){if(m){cui_scroll(ui,.id="markdown-view",.gap=8){cui_markdown(ui,"markdown",m->code,.size=font_size);}}}
 Doc*d=doc_by_id(diff_id);if(!d)diff_open=false;
 cui_dialog(ui,"Saved file vs current buffer",&diff_open,.width=900){if(d){if(cui_button(ui,diff_split?"Show inline":"Show side by side"))diff_split=!diff_split;cui_diff_view(ui,"saved-diff",diff_before,d->code,.mode=diff_split?CUI_DIFF_SPLIT:CUI_DIFF_INLINE,.language=lang(d),.old_title="Saved on disk",.new_title="Current buffer",.current=&diff_current,.height=420);}}
 cui_dialog(ui,"Git commit staged changes",&git_commit_open,.width=520){cui_input(ui,"commit-message",git_message,sizeof git_message,.placeholder="Commit message");cui_dialog_footer(ui){if(cui_button(ui,"Commit",.icon=CUI_ICON_CHECK)&&git_message[0]){char *args[]={"git","commit","-m",git_message,NULL};run_job(args,root);git_commit_open=false;}}}
 cui_dialog(ui,"Create Git branch",&git_branch_open,.width=520){cui_input(ui,"branch-name",git_branch,sizeof git_branch,.placeholder="feature/name");cui_dialog_footer(ui){if(cui_button(ui,"Create",.icon=CUI_ICON_PLUS)&&git_branch[0]&&git_branch[0]!='-'){char *args[]={"git","branch","--",git_branch,NULL};run_job(args,root);git_branch_open=false;}}}
}
static cui_texture brand_texture;
static void paint_brand(cui_ctx*ui,cui_rect r,void*u){(void)u;if(brand_texture)cui_draw_image(ui,brand_texture,r,(cui_rect){0,0,1,1},CUI_CORNERS(6),CUI_RGB(0xffffff));else cui_draw_text(ui,CUI_FONT_MEDIUM,20,(cui_vec2){r.x+4,r.y+4},CUI_COLOR_ACCENT,"F",1);}
static void brand_load(cui_ctx*ui){int w=0,h=0;char path[PATH];const char *suffix="/../packaging/folio-64.png";ssize_t n=readlink("/proc/self/exe",path,sizeof path-1);if(n>0){path[n]=0;char *q=strrchr(path,'/');if(q){size_t len=(size_t)(q-path);if(len+strlen(suffix)+1<=sizeof path){memcpy(path+len,suffix,strlen(suffix)+1);if(!access(path,R_OK))brand_texture=cui_image_load(ui,path,&w,&h);}}}if(!brand_texture&&!access("/usr/share/icons/hicolor/64x64/apps/folio.png",R_OK))brand_texture=cui_image_load(ui,"/usr/share/icons/hicolor/64x64/apps/folio.png",&w,&h);}
static void frame(cui_ctx*ui,void*user){(void)user;double started=perf_profile?perf_now():0;perf_editor_ms=0;advanced_sync();advanced_ui_begin();graph_tick();ext_tick(ui);git_panel_tick();language_tick(false);assistant_tick();collab_tick();watch_files();session_autosave_tick();int line=1,col=1;bool was_running=job.pid>0;job_poll(&job);console_sync();if(was_running&&!job.pid){if(graph_open){git_panel_refresh();graph_start();}if(run_after_build&&job.exit_code==0){run_after_build=0;char *args[]={build_path,NULL};run_job(args,root);}else {run_after_build=0;status(job.exit_code==0?"Command finished":"Command failed");}}terminal_ui_end_frame();terminal_ui_tick();if(!initialized){cui_set_input_hook(ui,capture_input,NULL);cui_set_theme(ui,a.dark?CUI_THEME_DARK:CUI_THEME_LIGHT);cui_terminal_init(&console,console_text,sizeof console_text,console_lines,4096);console_ready=true;brand_load(ui);initialized=true;}apply_theme(ui);
 if(!icons_picker&&!image_picker&&!image_open&&!rename_open&&!rename_review&&!preview_picker&&!preview_dialog&&!markdown_open&&!diff_open&&!git_commit_open&&!git_branch_open&&!theme_open&&!theme_import&&!theme_export&&!intelligence_open&&!problems_open&&!lsp_result_open&&!a.opening&&!a.saving&&!a.closing&&!folder_picker&&!palette&&!quick_open&&!command_panel&&!settings_open&&!fs_dialog_open&&!replace_open&&!commands_open&&!complete_open){if(key_action(ui,0))newdoc();if(key_action(ui,1))a.opening=true;if(key_action(ui,2))save_current();if(key_action(ui,3))request_close();if(key_action(ui,4))quick_open=true;if(key_action(ui,5))a.sidebar=!a.sidebar;if(key_action(ui,6))replace_open=true;if(key_action(ui,7)){if(lsp_enabled&&server.ready)language_request(1);else complete_prepare();}if(key_action(ui,8))language_request(3);if(key_action(ui,9))language_request(2);if(key_action(ui,10))commands_open=true;}
 cui_column(ui,.width=CUI_FILL,.height=CUI_FILL,.bg=CUI_COLOR_BACKGROUND,.gap=0){
 cui_row(ui,.pad=FOLIO_UI_TITLE_BAR_PAD,.gap=8,.bg=CUI_COLOR_SURFACE_MUTED){cui_canvas(ui,"brand",CUI_PX(FOLIO_UI_BRAND_SIZE),CUI_PX(FOLIO_UI_BRAND_SIZE),paint_brand,NULL,0);cui_menu(ui,"File",.icon=CUI_ICON_FOLDER,.variant=CUI_BUTTON_GHOST){if(cui_menu_item(ui,"New file",.icon=CUI_ICON_PLUS))newdoc();if(cui_menu_item(ui,"Open file",.icon=CUI_ICON_FILE_TEXT))a.opening=true;if(cui_menu_item(ui,"Open folder",.icon=CUI_ICON_FOLDER_OPEN))folder_picker=true;if(cui_menu_item(ui,"Save",.icon=CUI_ICON_SAVE))save_current();if(cui_menu_item(ui,"Save all",.icon=CUI_ICON_SAVE))save_all();if(cui_menu_item(ui,"Save as",.icon=CUI_ICON_SAVE))a.saving=current()!=NULL;if(cui_menu_item(ui,"Close tab",.icon=CUI_ICON_X))request_close();}cui_menu(ui,"Edit",.icon=CUI_ICON_PENCIL,.variant=CUI_BUTTON_GHOST){if(cui_menu_item(ui,"Find in file",.icon=CUI_ICON_SEARCH,.shortcut="Ctrl F")){search_panel=true;a.sidebar=true;}if(cui_menu_item(ui,"Language mode",.icon=CUI_ICON_CODE))palette=true;if(cui_menu_item(ui,"Find and replace",.icon=CUI_ICON_SEARCH))replace_open=true;if(cui_menu_item(ui,"Trim trailing whitespace",.icon=CUI_ICON_PENCIL))trim_text();if(cui_menu_item(ui,"Undo bulk edit",.icon=CUI_ICON_UNDO_2))undo_external();if(cui_menu_item(ui,"Select word",.icon=CUI_ICON_TYPE))select_pending=true;if(cui_menu_item(ui,"Word completion",.icon=CUI_ICON_CODE,.shortcut=cui_shortcut_label(ui,bindings[7].combo)))complete_prepare();if(cui_menu_item(ui,"Reload from disk",.icon=CUI_ICON_REFRESH_CW))reload_current();}cui_menu(ui,"View",.icon=CUI_ICON_SEARCH,.variant=CUI_BUTTON_GHOST){if(cui_menu_item(ui,"Settings",.icon=CUI_ICON_SETTINGS))settings_open=true;if(cui_menu_item(ui,"Color themes",.icon=CUI_ICON_PALETTE))theme_open=true;if(cui_menu_item(ui,"Import file icon theme",.icon=CUI_ICON_FOLDER))icons_picker=true;if(cui_menu_item(ui,"Split editor",.icon=CUI_ICON_LIST))split_toggle();if(cui_menu_item(ui,"Advanced editor",.icon=CUI_ICON_CODE,.checked=advanced_mode)){advanced_mode=!advanced_mode;settings_save();}if(cui_menu_item(ui,"Command palette",.icon=CUI_ICON_KEYBOARD))commands_open=true;if(cui_menu_item(ui,"Explorer",.icon=CUI_ICON_FOLDER))a.sidebar=!a.sidebar;if(cui_menu_item(ui,"Language mode",.icon=CUI_ICON_CODE))palette=true;if(cui_menu_item(ui,"Overview",.icon=CUI_ICON_LIST,.checked=minimap))minimap=!minimap;if(cui_menu_item(ui,"Terminal / Output",.icon=CUI_ICON_TERMINAL,.checked=output_panel))output_panel=!output_panel;}cui_menu(ui,"Run",.icon=CUI_ICON_PLAY,.variant=CUI_BUTTON_GHOST){if(cui_menu_item(ui,"Build C/C++",.icon=CUI_ICON_CODE))build_run(false);if(cui_menu_item(ui,"Run current file",.icon=CUI_ICON_PLAY))build_run(true);if(cui_menu_item(ui,"Custom task",.icon=CUI_ICON_TERMINAL))command_panel=true;if(cui_menu_item(ui,"Show terminal",.icon=CUI_ICON_TERMINAL))output_panel=true;if(cui_menu_item(ui,"Stop",.icon=CUI_ICON_SQUARE))job_stop(&job);}cui_menu(ui,"Git",.icon=CUI_ICON_GIT_BRANCH,.variant=CUI_BUTTON_GHOST){if(cui_menu_item(ui,"Status",.icon=CUI_ICON_LIST))git_action(0);if(cui_menu_item(ui,"Diff",.icon=CUI_ICON_CODE))git_action(1);if(cui_menu_item(ui,"Log",.icon=CUI_ICON_LIST))git_action(2);if(cui_menu_item(ui,"Stage current file",.icon=CUI_ICON_PLUS))git_file(true);if(cui_menu_item(ui,"Unstage current file",.icon=CUI_ICON_UNDO_2))git_file(false);if(cui_menu_item(ui,"Commit staged changes",.icon=CUI_ICON_CHECK))git_commit_open=true;if(cui_menu_item(ui,"Create branch",.icon=CUI_ICON_GIT_BRANCH))git_branch_open=true;if(cui_menu_item(ui,"Branch list",.icon=CUI_ICON_GIT_BRANCH)){char *args[]={"git","branch","--list",NULL};run_job(args,root);}if(cui_menu_item(ui,"Graphical commit history",.icon=CUI_ICON_GIT_BRANCH)){ext_open=false;graph_start();}if(cui_menu_item(ui,"Fetch team changes",.icon=CUI_ICON_DOWNLOAD))team_git(0);if(cui_menu_item(ui,"Pull team changes (ff-only)",.icon=CUI_ICON_ARROW_DOWN))team_git(1);if(cui_menu_item(ui,"Push commits",.icon=CUI_ICON_UPLOAD))team_git(2);if(cui_menu_item(ui,"Commit graph (text)",.icon=CUI_ICON_GIT_BRANCH)){char *args[]={"git","--no-pager","log","--graph","--oneline","--decorate","--all","-n","100",NULL};run_job(args,root);}}cui_menu(ui,"Preview",.icon=CUI_ICON_FOLDER_OPEN,.variant=CUI_BUTTON_GHOST){if(cui_menu_item(ui,"Markdown (active file)",.icon=CUI_ICON_FILE_TEXT))open_markdown();if(cui_menu_item(ui,"Compare with saved file",.icon=CUI_ICON_CODE))open_saved_diff();if(cui_menu_item(ui,"Hex viewer",.icon=CUI_ICON_CODE))preview_select(0);if(cui_menu_item(ui,"SQLite viewer",.icon=CUI_ICON_DATABASE))preview_select(1);if(cui_menu_item(ui,"ZIP / tar explorer",.icon=CUI_ICON_PACKAGE))preview_select(2);if(cui_menu_item(ui,"JSON tree",.icon=CUI_ICON_LIST))preview_select(3);if(cui_menu_item(ui,"Image viewer",.icon=CUI_ICON_IMAGE))image_picker=true;if(cui_menu_item(ui,"Workspace disk usage",.icon=CUI_ICON_DATABASE)&&!preview_busy){snprintf(preview_path,sizeof preview_path,"%s",root);if(!pv_start(&preview_worker,4,root)){preview_busy=true;preview_dialog=true;preview_text[0]=0;}}}cui_menu(ui,"Language",.icon=CUI_ICON_CODE,.variant=CUI_BUTTON_GHOST){if(cui_menu_item(ui,"Start / configure server",.icon=CUI_ICON_SETTINGS))intelligence_open=true;if(cui_menu_item(ui,"Completion",.icon=CUI_ICON_CODE))language_request(1);if(cui_menu_item(ui,"Hover",.icon=CUI_ICON_SEARCH))language_request(2);if(cui_menu_item(ui,"Go to definition",.icon=CUI_ICON_ARROW_RIGHT))language_request(3);if(cui_menu_item(ui,"Find references",.icon=CUI_ICON_SEARCH))language_request(4);if(cui_menu_item(ui,"Rename symbol",.icon=CUI_ICON_PENCIL))rename_open=true;if(cui_menu_item(ui,"Problems",.icon=CUI_ICON_LIST))problems_open=true;}cui_menu(ui,"Terminal",.icon=CUI_ICON_TERMINAL,.variant=CUI_BUTTON_GHOST){if(cui_menu_item(ui,"Toggle console",.icon=CUI_ICON_TERMINAL))output_panel=!output_panel;if(cui_menu_item(ui,"New interactive shell",.icon=CUI_ICON_TERMINAL)){if(terminal_ui_available()){terminal_ui_open(root);interactive_terminal=true;output_panel=true;}else status("Install libvterm-dev and rebuild");}if(cui_menu_item(ui,"Run task",.icon=CUI_ICON_PLAY))command_panel=true;if(cui_menu_item(ui,"Stop",.icon=CUI_ICON_SQUARE))job_stop(&job);}cui_spacer(ui);char quick_label[128];snprintf(quick_label,sizeof quick_label,"Search or run command...      %s",cui_shortcut_label(ui,bindings[4].combo));if(cui_button(ui,quick_label,.variant=CUI_BUTTON_OUTLINE,.size=CUI_SIZE_SM,.width=CUI_PX(FOLIO_UI_COMMAND_WIDTH)))quick_open=true;cui_spacer(ui);}
 cui_row(ui,.width=CUI_FILL,.height=CUI_FILL,.gap=1){cui_column(ui,.width=CUI_PX(FOLIO_UI_RAIL_WIDTH),.height=CUI_FILL,.bg=CUI_RGB(theme.c[TH_RAIL]),.pad=8,.gap=6){
 if(rail_icon(ui,"explorer",CUI_ICON_FOLDER,"Explorer",a.sidebar&&!search_panel&&!graph_open&&!ext_open)){settings_open=false;a.sidebar=ext_open||graph_open||search_panel||!a.sidebar;ext_open=false;graph_open=false;search_panel=false;assistant_open=false;collab_open=false;}
 if(rail_icon(ui,"search",CUI_ICON_SEARCH,"Search",a.sidebar&&search_panel&&!graph_open&&!ext_open)){settings_open=false;a.sidebar=ext_open||graph_open||!search_panel||!a.sidebar;ext_open=false;graph_open=false;search_panel=true;assistant_open=false;collab_open=false;}
 if(rail_icon(ui,"git",CUI_ICON_GIT_BRANCH,"Source Control",graph_open)){settings_open=false;ext_open=false;if(graph_open)graph_open=false;else {git_panel_loaded=false;graph_start();}}
 if(rail_icon(ui,"extensions",CUI_ICON_PACKAGE,"Extensions",ext_open)){settings_open=false;ext_open=!ext_open;graph_open=false;}
 if(rail_icon(ui,"run",CUI_ICON_PLAY,"Run",output_panel)){output_panel=true;build_run(true);}
 if(assistant_available()&&rail_icon(ui,"assistant",CUI_ICON_SPARKLES,"Assistant",assistant_open)){settings_open=false;ext_open=false;graph_open=false;assistant_open=!assistant_open;if(assistant_open){collab_open=false;search_panel=false;a.sidebar=false;}}
 if(collab_available()&&rail_icon(ui,"collaboration",CUI_ICON_USERS,"Collaboration",collab_open)){settings_open=false;ext_open=false;graph_open=false;collab_open=!collab_open;if(collab_open){assistant_open=false;search_panel=false;a.sidebar=false;}}
 cui_spacer(ui);
 if(rail_icon(ui,"settings",CUI_ICON_SETTINGS,"Settings",settings_open)){if(settings_open)settings_save();settings_open=!settings_open;}
 }
 if(settings_open)settings_workspace(ui);else if(ext_open)extensions_workspace(ui);else if(graph_open)git_workspace(ui);else if(collab_open&&collab_available()){static float collab_ratio=.68f;cui_split(ui,"collab-workbench",&collab_ratio,.min_first=520,.min_second=340){workbench(ui,&line,&col);cui_split_next(ui);collab_panel(ui);}}else if(assistant_open&&assistant_available()){static float assistant_ratio=.68f;cui_split(ui,"assistant-workbench",&assistant_ratio,.min_first=520,.min_second=340){if(a.sidebar&&!perf_focus){if(sidebar_right){static float right_ratio=.82f;cui_split(ui,"workbench-right",&right_ratio,.min_first=300,.min_second=170){workbench(ui,&line,&col);cui_split_next(ui);explorer(ui);}}else{cui_split(ui,"workbench",&a.split,.min_first=FOLIO_UI_SIDEBAR_MIN,.min_second=300){explorer(ui);cui_split_next(ui);workbench(ui,&line,&col);}}}else workbench(ui,&line,&col);cui_split_next(ui);assistant_panel(ui);}}else if(a.sidebar&&!perf_focus){if(sidebar_right){static float right_ratio=.82f;cui_split(ui,"workbench-right",&right_ratio,.min_first=300,.min_second=170){workbench(ui,&line,&col);cui_split_next(ui);explorer(ui);}}else{cui_split(ui,"workbench",&a.split,.min_first=FOLIO_UI_SIDEBAR_MIN,.min_second=300){explorer(ui);cui_split_next(ui);workbench(ui,&line,&col);}}}else workbench(ui,&line,&col);}
 cui_row(ui,.bg=CUI_RGB(theme.c[TH_STATUS]),.pad=FOLIO_UI_STATUS_PAD,.gap=14){cui_text(ui,base(root),.color=CUI_COLOR_FOREGROUND,.size=12);cui_text(ui,a.msg,.color=CUI_COLOR_TEXT_SECONDARY,.size=12);cui_spacer(ui);char bar[192];snprintf(bar,sizeof bar,"UTF-8    LF    %s    Ln %d, Col %d    Spaces: %d",current()?names[mode(current())]:"Plain text",line,col,indent);cui_text(ui,bar,.color=CUI_COLOR_FOREGROUND,.size=12);}}
 extensions_ui(ui);fs_dialog(ui);theme_dialog(ui);language_dialogs(ui);extra_dialogs(ui);
 static bool was_quick; if(quick_open&&!was_quick)index_refresh();if(!quick_open&&was_quick)index_clear();was_quick=quick_open;
 cui_dialog(ui,"Find and replace",&replace_open,.width=460){cui_input(ui,"needle",search,sizeof search,.placeholder="Find (case sensitive)");cui_input(ui,"replacement",replacement,sizeof replacement,.placeholder="Replace with");cui_dialog_footer(ui){if(cui_button(ui,"Replace next"))replace_text(false);if(cui_button(ui,"Replace all",.variant=CUI_BUTTON_PRIMARY))replace_text(true);}}
 cui_dialog(ui,"Word completion",&complete_open,.width=400){if(!completion_count)cui_secondary(ui,"No matching words");cui_scroll(ui,.id="completion-list",.gap=1){for(int i=0;i<completion_count;i++){if(cui_list_item(ui,completions[i])){complete_apply(completions[i]);complete_open=false;}}}}
 static const cui_command cmds[]={ {"New file",CUI_ICON_PLUS,"File","Ctrl N"},{"Open file",CUI_ICON_FOLDER_OPEN,"File","Ctrl O"},{"Save all",CUI_ICON_SAVE,"File",NULL},{"Find and replace",CUI_ICON_SEARCH,"Edit","Ctrl H"},{"Trim trailing whitespace",NULL,"Edit",NULL},{"Reload from disk",NULL,"File",NULL},{"Split editor",NULL,"View",NULL},{"Toggle theme",CUI_ICON_MOON,"View",NULL},{"Settings",CUI_ICON_SETTINGS,"View",NULL},{"Quick Open",CUI_ICON_SEARCH,"File","Ctrl P"},{"Run current file",CUI_ICON_PLAY,"Run",NULL}};
 switch(cui_command_palette(ui,&commands_open,cmds,11)){case 0:newdoc();break;case 1:a.opening=true;break;case 2:save_all();break;case 3:replace_open=true;break;case 4:trim_text();break;case 5:reload_current();break;case 6:split_toggle();break;case 7:toggle_theme(ui);break;case 8:settings_open=true;break;case 9:quick_open=true;break;case 10:build_run(true);break;default:break;}

 cui_dialog(ui,"Quick Open",&quick_open,.width=560){cui_search(ui,"quick-query",quick_query,sizeof quick_query,.placeholder="Filter workspace paths");if(index_limited)cui_secondary(ui,"Index limit reached (5000 files or depth 12)");cui_scroll(ui,.id="quick-results",.gap=1){int shown=0;for(int i=0;i<index_count&&shown<200;i++){const char*p=index_paths[i];if(quick_query[0]&&!strstr(p,quick_query))continue;shown++;cui_push_id(ui,p);if(file_row(ui,p,0,false,false,false,false)){load(p);quick_open=false;}cui_pop_id(ui);}}}
 cui_dialog(ui,"Run custom task",&command_panel,.description="Runs a shell command in the current folder. Only run commands you trust.",.width=520){cui_input(ui,"command",command,sizeof command,.placeholder="make test");cui_dialog_footer(ui){if(cui_button(ui,"Cancel",.icon=CUI_ICON_X))command_panel=false;if(cui_button(ui,"Run",.variant=CUI_BUTTON_PRIMARY)){custom_task();command_panel=false;}}}
 if(cui_file_picker(ui,"open",&a.opening,a.path,sizeof a.path))load(a.path);
 if(cui_file_picker(ui,"folder",&folder_picker,a.path,sizeof a.path,.folders=true))snprintf(root,sizeof root,"%s",a.path);
 if(cui_file_picker(ui,"save",&a.saving,a.path,sizeof a.path,.save=true,.name=current()?current()->name:"untitled.c"))save(current(),a.path);
 cui_dialog(ui,"Select language",&palette,.width=400){cui_scroll(ui,.id="languages",.gap=2){for(int i=0;i<21;i++){if(cui_list_item(ui,names[i],.selected=current()&&current()->mode==i)){if(current()){current()->mode=i;current()->lsp_epoch=0;}palette=false;}}}}
 cui_dialog(ui,"Discard changes?",&a.closing,.description="This document has unsaved changes.",.width=360){cui_dialog_footer(ui){if(cui_button(ui,"Cancel",.icon=CUI_ICON_X))a.closing=false;if(cui_button(ui,"Discard",.variant=CUI_BUTTON_DANGER)){close_doc();a.closing=false;}}}
 if(job.pid||ext_job.pid||git_status_job.pid||git_branches_job.pid||graph_busy||git_info_busy||lsp_enabled||preview_busy||terminal_ui_alive()||folio_assistant_client_active(&assistant_client)||collab_client.active)cui_request_wakeup(ui,.025f);else if(a.n)cui_request_wakeup(ui,1.0f);
 if(search_panel){int running=0,truncated=0;ws_snapshot(&workspace_search,NULL,0,&running,&truncated);if(running)cui_request_wakeup(ui,.05f);}
 if(perf_profile){static unsigned frames;static double sum,peak,ed,begin;double now=perf_now(),elapsed=now-started;if(!begin)begin=now;frames++;sum+=elapsed;ed+=perf_editor_ms;if(elapsed>peak)peak=elapsed;if(now-begin>=2000){fprintf(stderr,"Folio profile: frames=%u body_avg=%.2fms body_max=%.2fms editor_avg=%.2fms\n",frames,sum/frames,peak,ed/frames);frames=0;sum=peak=ed=0;begin=now;}}
}
static void configure_render_profile(void){
#ifdef FOLIO_ULTRALITE
    setenv("SDL_VIDEODRIVER","x11",0);
    setenv("SDL_FRAMEBUFFER_ACCELERATION","0",1);
    setenv("SDL_RENDER_DRIVER","software",1);
    setenv("CUI_RENDERER","software",1);
#endif
}
int main(int argc,char**argv){configure_render_profile();{char exe[PATH];ssize_t n=readlink("/proc/self/exe",exe,sizeof exe-1);if(n>0){exe[n]=0;char *q=strrchr(exe,'/');if(q){*q=0;q=strrchr(exe,'/');if(q){*q=0;size_t k=strlen(exe);const char suffix[]="/extensions/folio-ext.py";if(k+sizeof suffix<=sizeof ext_tool){memcpy(ext_tool,exe,k);memcpy(ext_tool+k,suffix,sizeof suffix);if(access(ext_tool,R_OK))ext_tool[0]=0;}}}}if(!ext_tool[0]&&access("/usr/share/folio/extensions/folio-ext.py",R_OK)==0)strcpy(ext_tool,"/usr/share/folio/extensions/folio-ext.py");}if(ws_init(&workspace_search))return 1;if(pv_init(&preview_worker)){ws_destroy(&workspace_search);return 1;}perf_profile=getenv("FOLIO_PROFILE")!=NULL;perf_focus=getenv("FOLIO_FOCUS_TEST")!=NULL;a.sidebar=true;a.dark=true;a.split=.23f;settings_load();assistant_init();collab_init();keys_load();theme_builtin(&theme,a.dark?0:1);const char*home=getenv("HOME");if(home){int n=snprintf(theme_path,sizeof theme_path,"%s/.folio-theme.json",home);if(n<0||n>=PATH)theme_path[0]=0;else if(theme_load(&theme,theme_path)==0)a.dark=theme.dark;}session_init();status("Ready");if(!getcwd(root,sizeof root))strcpy(root,".");if(argc==1&&!strcmp(base(root),"build")){char *slash=strrchr(root,'/');if(slash&&slash!=root)*slash=0;}session_prepare(argc==1);for(int i=1;i<argc;i++){struct stat st;if(!stat(argv[i],&st)&&S_ISDIR(st.st_mode)){if(argv[i][0]=='/')snprintf(root,sizeof root,"%s",argv[i]);else {char cwd[PATH];if(getcwd(cwd,sizeof cwd)){int n=snprintf(root,sizeof root,"%s/%s",cwd,argv[i]);if(n<0||n>=PATH)strcpy(root,cwd);}}}else load(argv[i]);}int rc=cui_app_run(&(cui_app_desc){.title="Folio 2.5.4",.app_id="folio",.theme=a.dark?CUI_THEME_DARK:CUI_THEME_LIGHT,.continuous=getenv("FOLIO_CONTINUOUS")!=NULL,.no_vsync=getenv("FOLIO_NO_VSYNC")!=NULL,.width=1440,.height=900,.accent=CUI_ACCENT_BLUE},frame,&a);advanced_sync();folio_assistant_client_close(&assistant_client);folio_collab_client_close(&collab_client);free(assistant_client.response);free(assistant_preview_text);assistant_clear_proposal();assistant_clear_undo();job_stop(&ext_job);if(ext_theme_file[0])unlink(ext_theme_file);job_stop(&graph_job);job_stop(&git_info);job_stop(&ext_job);job_stop(&git_status_job);job_stop(&git_branches_job);advanced_cleanup();terminal_ui_close_all();rename_clear();pv_destroy(&preview_worker);ws_destroy(&workspace_search);language_reset();persist_theme();settings_save();if(!session_save()&&!session_save_disabled)fprintf(stderr,"Could not save Folio session recovery data\n");job_stop(&job);for(int i=0;i<a.n;i++)free(a.d[i].code);index_clear();if(build_path[0])unlink(build_path);return rc;}

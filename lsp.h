#ifndef FOLIO_LSP_H
#define FOLIO_LSP_H
#include <stddef.h>
#include <stdbool.h>
#include <sys/types.h>
#include <json-c/json.h>
typedef struct {int line,col,end_line,end_col,severity;char text[512];} Diagnostic;
#define LSP_DOCUMENTS 32
#define LSP_DIAGNOSTICS 128
#define LSP_RESULTS 16
typedef struct {char uri[4096],language[32];int version,count;unsigned long long hash;size_t length;Diagnostic *diag;} LspDocument;
typedef struct {int id;json_object *message;} LspResult;
typedef struct {pid_t pid;int in,out;bool ready;char uri[4096],root[4096],tool[64],language[32],error[160];char *rx,*tx;size_t rn,tn,ts,rx_cap,tx_cap;int version,next_id,init_id;json_object *semantic_legend;LspResult results[LSP_RESULTS];int result_count;bool protocol_failed;Diagnostic diag[128];int count; LspDocument docs[LSP_DOCUMENTS];int doc_count,revision_serial; } Lsp;
const char *lsp_tool(int mode);
const char *lsp_language(int mode);
int lsp_uri(const char *path,char *out,size_t cap);
int lsp_path(const char *uri,char *out,size_t cap);
void lsp_position(const char *text,size_t byte,int *line,int *col);
int lsp_offset(const char *text,int line,int col,size_t *offset);
int lsp_start(Lsp*l,const char *tool,const char *root);
void lsp_stop(Lsp*l);
void lsp_poll(Lsp*l);
int lsp_sync(Lsp*l,const char *path,const char *lang,const char *text,bool changed);
int lsp_sync_document(Lsp*l,const char *path,const char *lang,const char *text,bool activate);
int lsp_close_document(Lsp*l,const char *path);
int lsp_activate(Lsp*l,const char *path);
int lsp_request_ex(Lsp*l,const char *method,int line,int col,const char *new_name);
int lsp_request(Lsp*l,const char *method,int line,int col);
json_object *lsp_take(Lsp*l,int id);
void lsp_discard(Lsp*l,int id);
/* Route one parsed server message. Returns -1 on a protocol error. */
int lsp_route_message(Lsp*l,json_object*j);
#endif

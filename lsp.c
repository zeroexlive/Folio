#define _POSIX_C_SOURCE 200809L
#include "lsp.h"
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#define LIMIT (8u*1024*1024)
#define INITIAL_BUFFER 16384u
static int reserve_buffer(char **p,size_t *cap,size_t need){if(need>*cap){size_t n=*cap?*cap:INITIAL_BUFFER;while(n<need){if(n>=LIMIT/2){n=LIMIT+1;break;}n*=2;}char *q=realloc(*p,n);if(!q)return -1;*p=q;*cap=n;}return 0;}
static void shrink_buffer(char **p,size_t *cap){if(*cap>INITIAL_BUFFER){char *q=realloc(*p,INITIAL_BUFFER);if(q){*p=q;*cap=INITIAL_BUFFER;}}}
static json_object *obj(void){return json_object_new_object();}
static void str(json_object*j,const char*k,const char*v){json_object_object_add(j,k,json_object_new_string(v));}
static void num(json_object*j,const char*k,int v){json_object_object_add(j,k,json_object_new_int(v));}
static json_object *get(json_object*j,const char*k){json_object*v=NULL;return j&&json_object_object_get_ex(j,k,&v)?v:NULL;}
const char*lsp_tool(int m){switch(m){case 1:case 2:return "clangd";case 3:return "pylsp";case 4:case 5:return "typescript-language-server";case 6:return "rust-analyzer";case 7:return "gopls";case 8:return "vscode-json-language-server";case 10:return "vscode-html-language-server";case 11:return "vscode-css-language-server";case 16:return "lua-language-server";default:return NULL;}}
const char*lsp_language(int m){static const char*names[]={"plaintext","c","cpp","python","javascript","typescript","rust","go","json","shellscript","html","css","markdown","java","php","ruby","lua","sql","yaml","nix","plaintext"};return m>=0&&m<=20?names[m]:names[0];}
int lsp_uri(const char*p,char*out,size_t cap){size_t n=0;if(*p!='/'||cap<8)return -1;memcpy(out,"file://",7);n=7;for(;*p;p++){unsigned char c=*p;bool safe=(c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||strchr("/-._~",c);if(n+(safe?1:3)>=cap)return -1;if(safe)out[n++]=c;else{snprintf(out+n,4,"%%%02X",c);n+=3;}}out[n]=0;return 0;}
static int hex(char c){if(c>='0'&&c<='9')return c-'0';if(c>='a'&&c<='f')return c-'a'+10;if(c>='A'&&c<='F')return c-'A'+10;return -1;}
int lsp_path(const char*u,char*out,size_t cap){if(strncmp(u,"file:///",8))return -1;u+=7;size_t n=0;while(*u){int c=(unsigned char)*u++;if(c=='%'){if(!u[0]||!u[1])return -1;int a=hex(u[0]),b=hex(u[1]);if(a<0||b<0)return -1;c=a*16+b;u+=2;}if(!c||n+1>=cap)return -1;out[n++]=(char)c;}out[n]=0;return 0;}
static int rune(const unsigned char *p, int *units)
{
    unsigned long value;
    int length;

    *units = 1;
    if (*p < 0x80)
        return 1;
    if (*p >= 0xc2 && *p <= 0xdf) {
        length = 2;
        value = *p & 0x1f;
    } else if (*p >= 0xe0 && *p <= 0xef) {
        length = 3;
        value = *p & 0x0f;
    } else if (*p >= 0xf0 && *p <= 0xf4) {
        length = 4;
        value = *p & 0x07;
    } else {
        return 1;
    }

    for (int i = 1; i < length; i++) {
        if ((p[i] & 0xc0) != 0x80)
            return 1;
        value = (value << 6) | (p[i] & 0x3f);
    }

    /* Reject overlong encodings, UTF-16 surrogates, and values outside
     * Unicode. Invalid bytes are treated as single replacement units so
     * position conversion remains deterministic. */
    if ((length == 2 && value < 0x80) ||
        (length == 3 && value < 0x800) ||
        (length == 4 && value < 0x10000) ||
        (value >= 0xd800 && value <= 0xdfff) ||
        value > 0x10ffff)
        return 1;

    if (value >= 0x10000)
        *units = 2;
    return length;
}

static size_t line_break_length(const char *text)
{
    if (text[0] == '\r' && text[1] == '\n')
        return 2;
    if (text[0] == '\r' || text[0] == '\n')
        return 1;
    return 0;
}

void lsp_position(const char *text, size_t byte, int *line, int *col)
{
    size_t i = 0;
    *line = 0;
    *col = 0;
    while (text[i] && i < byte) {
        size_t break_length = line_break_length(text + i);
        int units;
        int length;
        if (break_length) {
            if (i + break_length > byte) {
                /* An offset between CR and LF belongs to the next line. */
                (*line)++;
                *col = 0;
                return;
            }
            (*line)++;
            *col = 0;
            i += break_length;
            continue;
        }
        length = rune((const unsigned char *)text + i, &units);
        if (i + (size_t)length > byte)
            break;
        *col += units;
        i += (size_t)length;
    }
}

int lsp_offset(const char *text, int line, int col, size_t *out)
{
    size_t i = 0;

    if (line < 0 || col < 0 || !out)
        return -1;
    while (line > 0) {
        size_t break_length;
        if (!text[i])
            return -1;
        break_length = line_break_length(text + i);
        if (break_length) {
            i += break_length;
            line--;
        } else {
            int units;
            i += (size_t)rune((const unsigned char *)text + i, &units);
        }
    }
    while (col > 0) {
        int units;
        int length;
        if (!text[i] || line_break_length(text + i))
            return -1;
        length = rune((const unsigned char *)text + i, &units);
        if (col < units)
            return -1;
        col -= units;
        i += (size_t)length;
    }
    *out = i;
    return 0;
}
static int send_msg(Lsp*l,const char*m,json_object*p,int id){json_object*j=obj();str(j,"jsonrpc","2.0");str(j,"method",m);if(id)num(j,"id",id);if(p)json_object_object_add(j,"params",p);const char*s=json_object_to_json_string_ext(j,JSON_C_TO_STRING_PLAIN);size_t n=strlen(s);char h[64];int k=snprintf(h,sizeof h,"Content-Length: %zu\r\n\r\n",n);size_t remain=l->tn-l->ts;if(remain+n+(size_t)k>LIMIT||reserve_buffer(&l->tx,&l->tx_cap,remain+n+(size_t)k)){json_object_put(j);return -1;}if(remain)memmove(l->tx,l->tx+l->ts,remain);l->ts=0;l->tn=remain;memcpy(l->tx+l->tn,h,k);l->tn+=k;memcpy(l->tx+l->tn,s,n);l->tn+=n;json_object_put(j);return 0;}
void lsp_stop(Lsp*l){if(l->pid>0){close(l->in);close(l->out);kill(l->pid,SIGKILL);while(waitpid(l->pid,NULL,0)<0&&errno==EINTR){}}for(int i=0;i<l->doc_count;i++)free(l->docs[i].diag);free(l->rx);free(l->tx);for(int i=0;i<l->result_count;i++)json_object_put(l->results[i].message);if(l->semantic_legend)json_object_put(l->semantic_legend);memset(l,0,sizeof *l);}
static void fail(Lsp*l,const char*s){lsp_stop(l);snprintf(l->error,sizeof l->error,"%s",s);}
int lsp_start(Lsp*l,const char*tool,const char*root){lsp_stop(l);char uri[4096];if(lsp_uri(root,uri,sizeof uri))return -1;int a[2],b[2];if(pipe(a))return -1;if(pipe(b)){close(a[0]);close(a[1]);return -1;}l->rx=malloc(INITIAL_BUFFER);l->tx=malloc(INITIAL_BUFFER);l->rx_cap=l->tx_cap=INITIAL_BUFFER;if(!l->rx||!l->tx){close(a[0]);close(a[1]);close(b[0]);close(b[1]);lsp_stop(l);return -1;}pid_t pid=fork();if(pid==0){dup2(a[0],0);dup2(b[1],1);close(a[0]);close(a[1]);close(b[0]);close(b[1]);int f=open("/dev/null",O_WRONLY);if(f>=0){dup2(f,2);close(f);}if(chdir(root))_exit(126);if(!strcmp(tool,"typescript-language-server")||!strncmp(tool,"vscode-",7))execlp(tool,tool,"--stdio",(char*)NULL);else execlp(tool,tool,(char*)NULL);_exit(127);}close(a[0]);close(b[1]);if(pid<0){close(a[1]);close(b[0]);lsp_stop(l);return -1;}l->pid=pid;l->in=a[1];l->out=b[0];signal(SIGPIPE,SIG_IGN);fcntl(l->in,F_SETFD,FD_CLOEXEC);fcntl(l->out,F_SETFD,FD_CLOEXEC);if(fcntl(l->in,F_SETFL,O_NONBLOCK)<0||fcntl(l->out,F_SETFL,O_NONBLOCK)<0){fail(l,"Pipe setup failed");return -1;}snprintf(l->tool,sizeof l->tool,"%s",tool);snprintf(l->root,sizeof l->root,"%s",root);json_object*p=obj();num(p,"processId",getpid());str(p,"rootUri",uri);json_object*c=obj(),*td=obj(),*co=obj(),*ci=obj();json_object_object_add(ci,"snippetSupport",json_object_new_boolean(false));json_object_object_add(co,"completionItem",ci);json_object_object_add(td,"completion",co);json_object *sem=obj(),*req=obj(),*types=json_object_new_array(),*mods=json_object_new_array(),*formats=json_object_new_array();const char*names[]={"namespace","type","class","enum","interface","struct","typeParameter","parameter","variable","property","enumMember","event","function","method","macro","keyword","modifier","comment","string","number","regexp","operator","decorator"};for(size_t i=0;i<sizeof names/sizeof *names;i++)json_object_array_add(types,json_object_new_string(names[i]));json_object_array_add(formats,json_object_new_string("relative"));json_object_object_add(req,"full",json_object_new_boolean(true));json_object_object_add(sem,"requests",req);json_object_object_add(sem,"tokenTypes",types);json_object_object_add(sem,"tokenModifiers",mods);json_object_object_add(sem,"formats",formats);json_object_object_add(td,"semanticTokens",sem);json_object_object_add(c,"textDocument",td);json_object_object_add(p,"capabilities",c);l->init_id=++l->next_id;if(send_msg(l,"initialize",p,l->init_id)){fail(l,"Initialize queue failed");return -1;}return 0;}
static LspDocument *find_doc(Lsp*l,const char*uri){for(int i=0;i<l->doc_count;i++)if(!strcmp(l->docs[i].uri,uri))return &l->docs[i];return NULL;}
static void activate_doc(Lsp*l,LspDocument*d){if(!d){l->uri[0]=l->language[0]=0;l->count=l->version=0;return;}strcpy(l->uri,d->uri);strcpy(l->language,d->language);l->version=d->version;l->count=d->count;if(d->count)memcpy(l->diag,d->diag,(size_t)d->count*sizeof(Diagnostic));}
static int queue_result(Lsp *l, int id, json_object *message)
{
    for (int i = 0; i < l->result_count; i++) {
        if (l->results[i].id == id)
            return -1; /* duplicate response */
    }
    if (l->result_count == LSP_RESULTS) {
        /* A late response to a timed-out request must not block routing.
         * Evict the oldest queued response to keep memory bounded. */
        json_object_put(l->results[0].message);
        memmove(&l->results[0], &l->results[1],
                (LSP_RESULTS - 1) * sizeof l->results[0]);
        l->result_count--;
    }
    l->results[l->result_count].id = id;
    l->results[l->result_count].message = json_object_get(message);
    l->result_count++;
    return 0;
}

int lsp_route_message(Lsp *l, json_object *j)
{
    json_object *id;
    json_object *method;
    json_object *params;

    if (!l || !j || !json_object_is_type(j, json_type_object))
        return -1;
    id = get(j, "id");
    method = get(j, "method");
    params = get(j, "params");

    if (method) {
        const char *name;
        if (!json_object_is_type(method, json_type_string))
            return -1;
        name = json_object_get_string(method);
        if (!strcmp(name, "textDocument/publishDiagnostics")) {
            json_object *uri = get(params, "uri");
            json_object *version = get(params, "version");
            json_object *diagnostics = get(params, "diagnostics");
            LspDocument *doc;
            if (!uri || !json_object_is_type(uri, json_type_string) ||
                !diagnostics ||
                !json_object_is_type(diagnostics, json_type_array) ||
                (version && !json_object_is_type(version, json_type_int)))
                return -1;
            doc = find_doc(l, json_object_get_string(uri));
            if (!doc || (version &&
                         json_object_get_int(version) != doc->version))
                return 0;
            doc->count = 0;
            if (!doc->diag) {
                doc->diag = calloc(LSP_DIAGNOSTICS, sizeof(Diagnostic));
                if (!doc->diag)
                    return -1;
            }
            for (size_t i = 0;
                 i < json_object_array_length(diagnostics) &&
                 i < LSP_DIAGNOSTICS;
                 i++) {
                json_object *item = json_object_array_get_idx(diagnostics, i);
                json_object *range = get(item, "range");
                json_object *start = get(range, "start");
                json_object *end = get(range, "end");
                Diagnostic *diagnostic = &doc->diag[doc->count++];
                const char *text;
                diagnostic->line = json_object_get_int(get(start, "line"));
                diagnostic->col = json_object_get_int(get(start, "character"));
                diagnostic->end_line = json_object_get_int(get(end, "line"));
                diagnostic->end_col =
                    json_object_get_int(get(end, "character"));
                diagnostic->severity =
                    json_object_get_int(get(item, "severity"));
                text = json_object_get_string(get(item, "message"));
                snprintf(diagnostic->text, sizeof diagnostic->text, "%s",
                         text ? text : "");
            }
            if (!strcmp(doc->uri, l->uri))
                activate_doc(l, doc);
        } else if (id) {
            /* Respond to unsupported server requests. */
            json_object *response = obj();
            json_object *error = obj();
            const char *text;
            char header[64];
            int header_length;
            str(response, "jsonrpc", "2.0");
            json_object_object_add(response, "id", json_object_get(id));
            num(error, "code", -32601);
            str(error, "message", "Not implemented");
            json_object_object_add(response, "error", error);
            text = json_object_to_json_string_ext(response,
                                                  JSON_C_TO_STRING_PLAIN);
            header_length = snprintf(header, sizeof header,
                                     "Content-Length: %zu\r\n\r\n",
                                     strlen(text));
            if (l->tn + strlen(text) + (size_t)header_length < LIMIT &&
                !reserve_buffer(&l->tx, &l->tx_cap,
                                l->tn + strlen(text) +
                                    (size_t)header_length)) {
                memcpy(l->tx + l->tn, header, (size_t)header_length);
                l->tn += (size_t)header_length;
                memcpy(l->tx + l->tn, text, strlen(text));
                l->tn += strlen(text);
            }
            json_object_put(response);
        }
        return 0;
    }

    if (!id || !json_object_is_type(id, json_type_int))
        return -1;
    {
        int response_id = json_object_get_int(id);
        json_object *result = NULL;
        json_object *error = NULL;
        bool has_result = json_object_object_get_ex(j, "result", &result);
        bool has_error = json_object_object_get_ex(j, "error", &error);
        if (response_id <= 0 || (!has_result && !has_error) ||
            (error && !json_object_is_type(error, json_type_object)))
            return -1;
        if (response_id == l->init_id) {
            json_object *provider;
            json_object *legend;
            json_object *full;
            if (has_error || !has_result || !result ||
                !json_object_is_type(result, json_type_object))
                return -1;
            provider = get(get(result, "capabilities"),
                           "semanticTokensProvider");
            legend = get(get(provider, "legend"), "tokenTypes");
            full = get(provider, "full");
            if (legend && full &&
                (json_object_is_type(full, json_type_object) ||
                 json_object_get_boolean(full)))
                l->semantic_legend = json_object_get(legend);
            l->ready = true;
            return send_msg(l, "initialized", obj(), 0);
        }
        return queue_result(l, response_id, j);
    }
}

void lsp_poll(Lsp*l){if(!l->pid)return;for(int budget=0;budget<8&&l->ts<l->tn;budget++){size_t chunk=l->tn-l->ts;if(chunk>16384)chunk=16384;ssize_t n=write(l->in,l->tx+l->ts,chunk);if(n>0)l->ts+=n;else if(n<0&&errno==EINTR)continue;else if(n<0&&(errno==EAGAIN||errno==EWOULDBLOCK))break;else{fail(l,"Language server disconnected");return;}}if(l->ts==l->tn){l->ts=l->tn=0;shrink_buffer(&l->tx,&l->tx_cap);}for(int i=0;i<8&&l->rn<LIMIT;i++){size_t chunk=LIMIT-l->rn;if(chunk>16384)chunk=16384;if(reserve_buffer(&l->rx,&l->rx_cap,l->rn+chunk+1)){fail(l,"LSP receive allocation failed");return;}ssize_t n=read(l->out,l->rx+l->rn,chunk);if(n>0)l->rn+=n;else if(n<0&&errno==EINTR)continue;else if(n<0&&(errno==EAGAIN||errno==EWOULDBLOCK))break;else{fail(l,"Language server exited (check installation)");return;}if(l->rn==LIMIT)break;}for(int budget=0;budget<8&&l->rn;budget++){l->rx[l->rn]=0;char*e=strstr(l->rx,"\r\n\r\n");if(!e){if(l->rn>8192)fail(l,"Invalid LSP header");return;}size_t head=(size_t)(e-l->rx)+4;char*h=strstr(l->rx,"Content-Length:");if(!h||h>=e){fail(l,"Missing Content-Length");return;}char*end;unsigned long n=strtoul(h+15,&end,10);while(end<e&&(*end==' '||*end=='\t'))end++;if(end==h+15||end>=e||*end!='\r'||n==0||n>LIMIT-head){fail(l,"Invalid LSP length");return;}if(l->rn<head+n)return;json_tokener*t=json_tokener_new();json_object*j=json_tokener_parse_ex(t,l->rx+head,(int)n);enum json_tokener_error parse_error=json_tokener_get_error(t);size_t consumed=(size_t)json_tokener_get_parse_end(t);bool trailing=false;for(size_t q=consumed;q<n;q++)if(l->rx[head+q]!=' '&&l->rx[head+q]!='\t'&&l->rx[head+q]!='\r'&&l->rx[head+q]!='\n')trailing=true;if(!j||parse_error!=json_tokener_success||trailing){if(j)json_object_put(j);json_tokener_free(t);fail(l,"Malformed LSP message");l->protocol_failed=true;return;}if(lsp_route_message(l,j)!=0){json_object_put(j);json_tokener_free(t);fail(l,"LSP protocol error");l->protocol_failed=true;return;}json_object_put(j);json_tokener_free(t);memmove(l->rx,l->rx+head+n,l->rn-head-n);l->rn-=head+n;}if(!l->rn&&l->rx_cap>65536){char*q=realloc(l->rx,32768);if(q){l->rx=q;l->rx_cap=32768;}}}
static unsigned long long fingerprint(const char*s,size_t n){unsigned long long h=1469598103934665603ULL;for(size_t i=0;i<n;i++){h^=(unsigned char)s[i];h*=1099511628211ULL;}return h;}
int lsp_activate(Lsp*l,const char*path){char uri[4096];if(lsp_uri(path,uri,sizeof uri))return -1;LspDocument*d=find_doc(l,uri);if(!d)return -1;activate_doc(l,d);return 0;}
int lsp_close_document(Lsp*l,const char*path){char uri[4096];if(lsp_uri(path,uri,sizeof uri))return -1;LspDocument*d=find_doc(l,uri);if(!d)return 0;json_object*p=obj(),*td=obj();str(td,"uri",uri);json_object_object_add(p,"textDocument",td);if(send_msg(l,"textDocument/didClose",p,0))return -1;if(!strcmp(l->uri,uri))activate_doc(l,NULL);free(d->diag);int i=(int)(d-l->docs);memmove(d,d+1,(size_t)(l->doc_count-i-1)*sizeof *d);l->doc_count--;return 0;}
int lsp_sync_document(Lsp*l,const char*path,const char*lang,const char*text,bool activate){if(!l->ready||strlen(lang)>=sizeof l->language)return -1;char uri[4096];if(lsp_uri(path,uri,sizeof uri))return -1;LspDocument*doc=find_doc(l,uri);if(doc&&strcmp(doc->language,lang)){if(lsp_close_document(l,path))return -1;doc=NULL;}bool fresh=!doc;if(fresh&&l->doc_count==LSP_DOCUMENTS)return -1;size_t len=strlen(text);unsigned long long hash=fingerprint(text,len);if(!fresh&&len==doc->length&&hash==doc->hash){if(activate)activate_doc(l,doc);return 0;}int version=l->revision_serial+1;json_object*p=obj(),*d=obj();str(d,"uri",uri);num(d,"version",version);json_object_object_add(p,"textDocument",d);if(fresh){str(d,"languageId",lang);str(d,"text",text);}else{json_object*a=json_object_new_array(),*c=obj();str(c,"text",text);json_object_array_add(a,c);json_object_object_add(p,"contentChanges",a);}if(send_msg(l,fresh?"textDocument/didOpen":"textDocument/didChange",p,0))return -1;l->revision_serial=version;if(fresh){doc=&l->docs[l->doc_count++];memset(doc,0,sizeof *doc);strcpy(doc->uri,uri);strcpy(doc->language,lang);}doc->version=version;doc->length=len;doc->hash=hash;doc->count=0;if(activate||!strcmp(doc->uri,l->uri))activate_doc(l,doc);return 0;}
int lsp_sync(Lsp*l,const char*path,const char*lang,const char*text,bool changed){(void)changed;return lsp_sync_document(l,path,lang,text,true);}
int lsp_request_ex(Lsp*l,const char*m,int line,int col,const char*new_name){if(!l->ready||!*l->uri)return -1;json_object*p=obj(),*d=obj(),*pos=obj();str(d,"uri",l->uri);num(pos,"line",line);num(pos,"character",col);json_object_object_add(p,"textDocument",d);if(!strcmp(m,"textDocument/semanticTokens/full"))json_object_put(pos);else json_object_object_add(p,"position",pos);if(!strcmp(m,"textDocument/references")){json_object*c=obj();json_object_object_add(c,"includeDeclaration",json_object_new_boolean(true));json_object_object_add(p,"context",c);}if(new_name)str(p,"newName",new_name);int id=++l->next_id;return send_msg(l,m,p,id)?-1:id;}
int lsp_request(Lsp*l,const char*m,int line,int col){return lsp_request_ex(l,m,line,col,NULL);}
json_object *lsp_take(Lsp *l, int id)
{
    for (int i = 0; i < l->result_count; i++) {
        if (l->results[i].id == id) {
            json_object *message = l->results[i].message;
            memmove(&l->results[i], &l->results[i + 1],
                    (size_t)(l->result_count - i - 1) * sizeof l->results[0]);
            l->result_count--;
            return message;
        }
    }
    return NULL;
}

void lsp_discard(Lsp *l, int id)
{
    json_object *message = lsp_take(l, id);
    if (message)
        json_object_put(message);
}

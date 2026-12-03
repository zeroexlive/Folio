#ifndef FOLIO_LSP_EDIT_H
#define FOLIO_LSP_EDIT_H
#include <stddef.h>
#include <json-c/json.h>
/* All edits refer to the original text. Returns a newly allocated NUL-terminated
 * result on success, NULL on invalid ranges, overlap, allocation or size limit. */
char *lsp_apply_edits(const char *text,json_object *edits,size_t cap);
#endif

#ifndef FOLIO_RESULT_TAG_H
#define FOLIO_RESULT_TAG_H

#include <stdbool.h>

#define FOLIO_RESULT_TAG_CAP 1024

typedef struct {
    unsigned long generation;
    char context[FOLIO_RESULT_TAG_CAP];
} FolioResultTag;

/* Tag an asynchronous result with its generation and context (for example,
 * a repository root, or root plus commit hash). */
void folio_result_tag_begin(FolioResultTag *tag, unsigned long generation,
                            const char *context);

/* True only when the tag belongs to the current generation and context. */
bool folio_result_tag_matches(const FolioResultTag *tag,
                              unsigned long generation, const char *context);

#endif

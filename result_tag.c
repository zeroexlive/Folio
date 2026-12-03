#include "result_tag.h"

#include <stdio.h>
#include <string.h>

void folio_result_tag_begin(FolioResultTag *tag, unsigned long generation,
                            const char *context)
{
    if (!tag)
        return;
    tag->generation = generation;
    snprintf(tag->context, sizeof tag->context, "%s", context ? context : "");
}

bool folio_result_tag_matches(const FolioResultTag *tag,
                              unsigned long generation, const char *context)
{
    return tag && generation != 0 && tag->generation == generation &&
           strcmp(tag->context, context ? context : "") == 0;
}

#include "../result_tag.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    FolioResultTag tag = {0, ""};

    assert(!folio_result_tag_matches(&tag, 0, "/repo-a"));
    assert(!folio_result_tag_matches(&tag, 1, "/repo-a"));

    folio_result_tag_begin(&tag, 1, "/repo-a");
    assert(folio_result_tag_matches(&tag, 1, "/repo-a"));
    assert(!folio_result_tag_matches(&tag, 1, "/repo-b"));
    assert(!folio_result_tag_matches(&tag, 2, "/repo-a"));

    /* Returning to the same root does not revive an older generation. */
    folio_result_tag_begin(&tag, 2, "/repo-b");
    assert(!folio_result_tag_matches(&tag, 1, "/repo-a"));
    assert(folio_result_tag_matches(&tag, 2, "/repo-b"));
    folio_result_tag_begin(&tag, 3, "/repo-a");
    assert(!folio_result_tag_matches(&tag, 1, "/repo-a"));
    assert(folio_result_tag_matches(&tag, 3, "/repo-a"));

    /* Commit-detail context distinguishes root and hash. */
    folio_result_tag_begin(&tag, 4, "/repo-a\nabc123");
    assert(folio_result_tag_matches(&tag, 4, "/repo-a\nabc123"));
    assert(!folio_result_tag_matches(&tag, 4, "/repo-a\ndef456"));
    assert(!folio_result_tag_matches(&tag, 4, "/repo-b\nabc123"));

    puts("Result tag tests passed");
    return 0;
}

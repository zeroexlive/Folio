#include "../theme.h"
#include "../ui_tokens.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

/* Regression test for the reference-workbench tokens and the Folio
 * Reference theme (FOLIO-UI-IMPLEMENTATION.md §1-2). Asserts the
 * measured reference metrics/colours, not the current rendered geometry:
 * layout phases switch TAB_HEIGHT / MINIMAP_WIDTH / EXPLORER_ROW_HEIGHT
 * to the _REF targets separately. */

static double channel(unsigned value)
{
    double c = value / 255.0;
    return c <= 0.03928 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}

static double luminance(uint32_t color)
{
    return 0.2126 * channel((color >> 16) & 0xff) +
           0.7152 * channel((color >> 8) & 0xff) +
           0.0722 * channel(color & 0xff);
}

static double contrast(uint32_t a, uint32_t b)
{
    double x = luminance(a), y = luminance(b);
    if (x < y) { double tmp = x; x = y; y = tmp; }
    return (x + 0.05) / (y + 0.05);
}

int main(void)
{
    /* Reference metrics at 1330x929 logical (contract §1). */
    assert(FOLIO_UI_HEADER_HEIGHT == 64);
    assert(FOLIO_UI_STATUS_HEIGHT == 41);
    assert(FOLIO_UI_RAIL_WIDTH == 52);
    assert(FOLIO_UI_RAIL_WIDTH_EXPANDED == 100);
    assert(FOLIO_UI_RAIL_ITEM_EXPANDED == 76);
    assert(FOLIO_UI_TAB_HEIGHT == 52);
    assert(FOLIO_UI_MINIMAP_WIDTH == 112);
    assert(FOLIO_UI_EXPLORER_ROW_HEIGHT == 28);
    assert(FOLIO_UI_EXPLORER_INDENT == 18);
    assert(FOLIO_UI_SIDEBAR_DEFAULT == 276);
    assert(FOLIO_UI_SIDEBAR_MIN == 240);
    assert(FOLIO_UI_SIDEBAR_MAX == 420);
    assert(FOLIO_UI_COMMAND_WIDTH == 220);
    assert(FOLIO_UI_AI_WIDTH == 485);
    assert(FOLIO_UI_AI_HEIGHT == 119);
    assert(FOLIO_UI_AI_RIGHT_OFFSET == 18);
    assert(FOLIO_UI_AI_ABOVE_STATUS == 16);
    assert(FOLIO_UI_RADIUS_FLOATING == 16);
    assert(FOLIO_TYPE_BODY_REF == 14);
    assert(FOLIO_TYPE_EDITOR_REF == 15);

    /* Folio Reference theme: 8th builtin, index 7. */
    assert(FOLIO_THEME_BUILTIN_COUNT == 8);
    Theme theme;
    theme_builtin(&theme, 7);
    assert(strcmp(theme.name, "Folio Reference") == 0);
    assert(theme.dark);
    assert(theme.c[TH_BG] == 0x191a2b);
    assert(theme.c[TH_FG] == 0xf3f1f1);
    assert(theme.c[TH_SIDE] == 0x222136);
    assert(theme.c[TH_RAIL] == 0x2c314c);
    assert(theme.c[TH_RAISED] == 0x27263e);
    assert(theme.c[TH_SECONDARY] == 0xa5a0ba);
    assert(theme.c[TH_BORDER] == 0x454159);
    assert(theme.c[TH_ACCENT] == 0x916bfb);
    assert(theme.c[TH_ACTIVE] == 0x4a417e);
    /* TH_HEADER is filled for every builtin, not just Folio Reference. */
    Theme aurora, light;
    theme_builtin(&aurora, 0);
    theme_builtin(&light, 1);
    assert(aurora.c[TH_HEADER] == 0x1a1733);
    assert(light.c[TH_HEADER] == 0xffffff);
    assert(theme.c[TH_HEADER] == 0x4b4773);
    /* Muted is lightened from the sampled gutter #827D96 so muted text
     * keeps WCAG AA 4.5:1; see theme.c. */
    assert(theme.c[TH_MUTED] == 0x9a94b8);

    /* WCAG AA: normal text on every dark surface, accent 3:1 floor. */
    const uint32_t surfaces[] = {TH_BG, TH_SIDE, TH_RAISED};
    const uint32_t texts[] = {TH_FG, TH_SECONDARY, TH_MUTED};
    for (size_t s = 0; s < sizeof surfaces / sizeof *surfaces; s++) {
        for (size_t t = 0; t < sizeof texts / sizeof *texts; t++) {
            double ratio = contrast(theme.c[surfaces[s]], theme.c[texts[t]]);
            if (ratio < 4.5)
                fprintf(stderr, "Folio Reference surface %u text %u ratio %.2f\n",
                        surfaces[s], texts[t], ratio);
            assert(ratio >= 4.5);
        }
    }
    assert(contrast(theme.c[TH_BG], theme.c[TH_ACCENT]) >= 3.0);
    assert(contrast(theme.c[TH_HEADER], theme.c[TH_FG]) >= 4.5);

    /* Out-of-range builtin index still falls back to the first theme. */
    Theme fallback;
    theme_builtin(&fallback, 99);
    assert(strcmp(fallback.name, "Folio Aurora") == 0);
    return 0;
}

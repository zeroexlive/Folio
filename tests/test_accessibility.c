#include "../theme.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>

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
    int i;
    /* WCAG AA normal-text floor for foreground, secondary, and muted text
     * on every built-in theme background/sidebar/raised surface. Focus and
     * accent colors are non-text indicators with a 3:1 floor. */
    for (i = 0; i < 6; i++) {
        Theme theme;
        int surface, text;
        theme_builtin(&theme, i);
        for (surface = 0; surface < 3; surface++) {
            uint32_t bg = theme.c[surface == 0 ? TH_BG :
                                  surface == 1 ? TH_SIDE : TH_RAISED];
            for (text = 0; text < 3; text++) {
                uint32_t fg = theme.c[text == 0 ? TH_FG :
                                      text == 1 ? TH_SECONDARY : TH_MUTED];
                double ratio = contrast(bg, fg);
                if (ratio < 4.5)
                    fprintf(stderr, "%s surface %d text %d ratio %.2f\n",
                            theme.name, surface, text, ratio);
                assert(ratio >= 4.5);
            }
        }
        assert(contrast(theme.c[TH_BG], theme.c[TH_ACCENT]) >= 3.0);
    }
    return 0;
}

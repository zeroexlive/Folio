/* libvterm integration: the same calls terminal_ui.c makes, verified
 * headlessly (screen contents, colors, resize, alt screen, keyboard
 * encoding, paste bracketing). */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <vterm.h>

static char output[4096];
static size_t output_len;
static void output_cb(const char *s, size_t len, void *user)
{
    (void)user;
    assert(output_len + len < sizeof output);
    memcpy(output + output_len, s, len);
    output_len += len;
    output[output_len] = 0;
}

static void feed(VTerm *vt, const char *s)
{
    vterm_input_write(vt, s, strlen(s));
    vterm_screen_flush_damage(vterm_obtain_screen(vt));
}

static uint32_t cell_char(VTermScreen *screen, int row, int col)
{
    VTermScreenCell cell = {0};
    assert(vterm_screen_get_cell(screen, (VTermPos){row, col}, &cell));
    return cell.chars[0];
}

int main(void)
{
    VTerm *vt = vterm_new(24, 80);
    assert(vt);
    vterm_set_utf8(vt, 1);
    VTermScreen *screen = vterm_obtain_screen(vt);
    vterm_screen_enable_altscreen(screen, 1);
    vterm_screen_reset(screen, 1);
    vterm_output_set_callback(vt, output_cb, NULL);

    feed(vt, "hello");
    assert(cell_char(screen, 0, 0) == 'h');
    assert(cell_char(screen, 0, 4) == 'o');

    /* SGR color + bold land on the cell. */
    feed(vt, "\r\n\x1b[1;31mred\x1b[0m plain");
    VTermScreenCell cell = {0};
    assert(vterm_screen_get_cell(screen, (VTermPos){1, 0}, &cell));
    assert(cell.chars[0] == 'r' && cell.attrs.bold);
    VTermColor fg = cell.fg;
    vterm_screen_convert_color_to_rgb(screen, &fg);
    assert(fg.rgb.red > fg.rgb.green && fg.rgb.red > fg.rgb.blue);

    /* UTF-8 wide char occupies a cell with width 2. */
    feed(vt, "\r\n\xe4\xb8\x96"); /* U+4E16 */
    assert(vterm_screen_get_cell(screen, (VTermPos){2, 0}, &cell));
    assert(cell.chars[0] == 0x4e16 && cell.width == 2);

    /* Cursor position tracking. */
    VTermPos cur;
    vterm_state_get_cursorpos(vterm_obtain_state(vt), &cur);
    assert(cur.row == 2 && cur.col == 2);

    /* Alt screen: content switches away and back. */
    feed(vt, "\x1b[?1049h\x1b[HALT");
    assert(cell_char(screen, 0, 0) == 'A');
    feed(vt, "\x1b[?1049l");
    assert(cell_char(screen, 0, 0) == 'h');

    /* Resize keeps the top-left content. */
    vterm_set_size(vt, 10, 40);
    vterm_screen_flush_damage(screen);
    assert(cell_char(screen, 0, 0) == 'h');
    vterm_set_size(vt, 24, 80);

    /* Keyboard encoding: Enter, arrows, Ctrl-C, paste bracketing. */
    output_len = 0;
    output[0] = 0;
    vterm_keyboard_key(vt, VTERM_KEY_ENTER, VTERM_MOD_NONE);
    vterm_keyboard_key(vt, VTERM_KEY_UP, VTERM_MOD_NONE);
    vterm_keyboard_unichar(vt, 'c', VTERM_MOD_CTRL);
    assert(output_len >= 5);
    assert(output[0] == '\r');
    assert(memmem(output, output_len, "\x1b[A", 3));
    assert(memchr(output, 3, output_len)); /* ETX for Ctrl-C */

    output_len = 0;
    output[0] = 0;
    feed(vt, "\x1b[?2004h"); /* enable bracketed paste */
    vterm_keyboard_start_paste(vt);
    vterm_keyboard_end_paste(vt);
    assert(strstr(output, "\x1b[200~") && strstr(output, "\x1b[201~"));

    vterm_free(vt);
    puts("libvterm screen, color, resize, alt-screen and keyboard tests passed");
    return 0;
}

#ifndef FOLIO_SYNTAX_H
#define FOLIO_SYNTAX_H

#include <stddef.h>
#include <stdint.h>

enum {
    SYN_TEXT,
    SYN_KEYWORD,
    SYN_STRING,
    SYN_COMMENT,
    SYN_NUMBER,
    SYN_TYPE,
    SYN_FUNCTION,
    SYN_OPERATOR,
    SYN_PREPROCESSOR,
    SYN_COUNT
};

typedef struct {
    uint32_t start, end;
    uint8_t kind;
} SynToken;

/*
 * Language mode numbers are stable Folio language IDs.  IDs 0..20 retain
 * their historical meanings (0=Auto, 1=C, 3=Python, 20=Plain text).
 * Built-in languages added later use sequential IDs; user-defined
 * languages use IDs derived from their definition ID so a saved session
 * keeps pointing at the same custom language after a restart.
 *
 * syntax_line() tokenizes one line.  `state` is the lexical state entering
 * the line (for example, inside a block comment or a multiline string);
 * the returned value is the state entering the next line.
 */
uint8_t syntax_line(int mode, const char *text, size_t len, uint8_t state,
                    SynToken *out, size_t cap, size_t *count);

/* Registry introspection.  Index order is the language-picker order and
 * includes Auto first, then built-ins, then custom languages. */
int syntax_language_count(void);
int syntax_language_mode_at(int index);
const char *syntax_language_name(int mode);
const char *syntax_language_id(int mode);
int syntax_language_is_custom(int mode);
int syntax_language_is_plain(int mode);

/*
 * The classic CUI editor only understands a small set of language names.
 * This returns the closest exact/compatible CUI name, or NULL when Folio's
 * own tokenizer should be used (through the advanced editor surface) so
 * the language is not silently shown without highlighting.
 */
const char *syntax_classic_language(int mode);

/* Detect from filename/extension and, when supplied, the first line
 * (shebang and a few content signatures).  Unknown code-like files use
 * the Generic definition instead of no highlighting. */
int syntax_detect_language(const char *filename, const char *first_line);

/*
 * Custom language definitions are JSON files.  syntax_load_custom_languages()
 * replaces the in-memory custom registry with every valid *.json file in
 * `directory` (a missing directory is not an error).  It returns the number
 * loaded, or -1 when the directory exists but cannot be read.  Invalid
 * files are skipped and counted through `invalid_count` when non-NULL.
 *
 * syntax_validate_custom_language() checks one file without registering it.
 * syntax_custom_language_directory() resolves FOLIO_LANGUAGES_DIR, then
 * $XDG_CONFIG_HOME/folio/languages, then ~/.config/folio/languages.
 */
int syntax_load_custom_languages(const char *directory, int *invalid_count);
int syntax_validate_custom_language(const char *path, char *error, size_t error_cap);
int syntax_custom_language_directory(char *out, size_t cap);
int syntax_custom_language_count(void);

#endif

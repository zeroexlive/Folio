#define _POSIX_C_SOURCE 200809L

#include "../syntax.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int kind_of(int mode, const char *line, const char *needle) {
    SynToken tokens[128];
    size_t count = 0, i;
    const char *at = strstr(line, needle);
    assert(at != NULL);
    syntax_line(mode, line, strlen(line), 0, tokens, 128, &count);
    for (i = 0; i < count; i++) {
        if (tokens[i].start <= (size_t)(at - line) &&
            tokens[i].end >= (size_t)(at - line) + strlen(needle))
            return tokens[i].kind;
    }
    return SYN_TEXT;
}

static void write_file(const char *path, const char *text) {
    FILE *file = fopen(path, "wb");
    assert(file != NULL);
    assert(fwrite(text, 1, strlen(text), file) == strlen(text));
    assert(fclose(file) == 0);
}

int main(void) {
    int c = syntax_detect_language("main.c", NULL);
    int python = syntax_detect_language("tool.py", NULL);
    int html = syntax_detect_language("index.html", NULL);
    int css = syntax_detect_language("site.css", NULL);
    int json = syntax_detect_language("data.json", NULL);
    int yaml = syntax_detect_language("config.yaml", NULL);
    int sql = syntax_detect_language("query.sql", NULL);
    int rust = syntax_detect_language("main.rs", NULL);
    int go = syntax_detect_language("main.go", NULL);
    SynToken tokens[128];
    size_t count = 0;
    uint8_t state;
    char dir_template[] = "/tmp/folio-syntax-test-XXXXXX";
    char *dir;
    char path[512], bad_path[512], error[160];
    int invalid = 0, custom;

    assert(syntax_language_count() > 130);
    assert(c == 1 && python == 3 && html == 10 && css == 11);
    assert(!strcmp(syntax_language_name(c), "C"));
    assert(!strcmp(syntax_language_id(python), "python"));
    assert(syntax_detect_language("Dockerfile", NULL) ==
           syntax_detect_language("app.dockerfile", NULL));
    assert(syntax_detect_language("CMakeLists.txt", NULL) !=
           syntax_detect_language("notes.txt", NULL));
    assert(syntax_detect_language("script", "#!/usr/bin/env python3.12\n") == python);
    assert(syntax_detect_language("script", "#!/bin/sh\n") ==
           syntax_detect_language("run.sh", NULL));
    assert(syntax_detect_language("unknown.zzz", NULL) ==
           syntax_detect_language("unknown.qqq", NULL));
    assert(syntax_language_is_plain(syntax_detect_language("notes.txt", NULL)));
    assert(syntax_classic_language(c) != NULL);
    assert(syntax_classic_language(html) == NULL);

    assert(kind_of(c, "#include <stdio.h>", "#include") == SYN_PREPROCESSOR);
    assert(kind_of(c, "int main(void) { return 0; }", "int") == SYN_TYPE);
    assert(kind_of(c, "int main(void) { return 0; }", "main") == SYN_FUNCTION);
    assert(kind_of(c, "const char *s = \"hi\"; // note", "\"hi\"") == SYN_STRING);
    assert(kind_of(c, "const char *s = \"hi\"; // note", "// note") == SYN_COMMENT);
    assert(kind_of(python, "def run(): return True", "def") == SYN_KEYWORD);
    assert(kind_of(html, "<a href=\"x\">Home</a>", "a") == SYN_KEYWORD);
    assert(kind_of(html, "<a href=\"x\">Home</a>", "href") == SYN_TYPE);
    assert(kind_of(html, "<a href=\"x\">Home</a>", "\"x\"") == SYN_STRING);
    assert(kind_of(css, ".card { color: #fff; margin: 1px; }", "color") ==
           SYN_FUNCTION);
    assert(kind_of(json, "{\"name\": true}", "\"name\"") == SYN_FUNCTION);
    assert(kind_of(yaml, "name: Folio", "name") == SYN_FUNCTION);
    assert(kind_of(sql, "SELECT * FROM users WHERE id = 1", "SELECT") ==
           SYN_KEYWORD);
    assert(kind_of(rust, "let x: &'static str = \"hi\";", "'static") == SYN_TEXT);
    assert(kind_of(rust, "let c = 'x';", "'x'") == SYN_STRING);
    assert(kind_of(syntax_detect_language("README.md", NULL), "# Title", "# Title") ==
           SYN_KEYWORD);
    assert(kind_of(syntax_detect_language("change.diff", NULL), "+added", "+added") ==
           SYN_STRING);

    state = syntax_line(python, "s = \"\"\"one", 11, 0, tokens, 128, &count);
    assert(state != 0);
    state = syntax_line(python, "two\"\"\"", 6, state, tokens, 128, &count);
    assert(state == 0);
    state = syntax_line(go, "s := `one", 9, 0, tokens, 128, &count);
    assert(state != 0);
    state = syntax_line(go, "two`", 4, state, tokens, 128, &count);
    assert(state == 0);

    dir = mkdtemp(dir_template);
    assert(dir != NULL);
    snprintf(path, sizeof path, "%s/nova.json", dir);
    write_file(path,
               "{\n"
               "  \"name\": \"NovaLang\",\n"
               "  \"id\": \"novalang\",\n"
               "  \"extensions\": [\"nova\", \"py\"],\n"
               "  \"filenames\": [\"Novafile\"],\n"
               "  \"keywords\": [\"orbit\", \"launch\"],\n"
               "  \"types\": [\"Rocket\"],\n"
               "  \"constants\": [\"ready\"],\n"
               "  \"lineComments\": [\"--\"],\n"
               "  \"blockComments\": [[\"{-\" , \"-}\"]],\n"
               "  \"strings\": [[\"\\\"\", \"\\\"\"], [\"'\", \"'\"]],\n"
               "  \"annotations\": true\n"
               "}\n");
    snprintf(bad_path, sizeof bad_path, "%s/broken.json", dir);
    write_file(bad_path, "{\"name\": 42}\n");

    assert(syntax_validate_custom_language(path, error, sizeof error) == 0);
    assert(syntax_validate_custom_language(bad_path, error, sizeof error) != 0);
    assert(error[0] != 0);
    assert(syntax_load_custom_languages(dir, &invalid) == 1);
    assert(invalid == 1);
    assert(syntax_custom_language_count() == 1);
    custom = syntax_detect_language("main.nova", NULL);
    assert(syntax_language_is_custom(custom));
    assert(!strcmp(syntax_language_name(custom), "NovaLang"));
    assert(syntax_detect_language("Novafile", NULL) == custom);
    /* Custom definitions override built-in extension detection. */
    assert(syntax_detect_language("tool.py", NULL) == custom);
    assert(kind_of(custom, "orbit Rocket ready -- go", "orbit") == SYN_KEYWORD);
    assert(kind_of(custom, "orbit Rocket ready -- go", "Rocket") == SYN_TYPE);
    assert(kind_of(custom, "orbit Rocket ready -- go", "-- go") == SYN_COMMENT);
    assert(kind_of(custom, "launch \"now\"", "\"now\"") == SYN_STRING);

    assert(syntax_load_custom_languages("/tmp/folio-syntax-no-such-dir", &invalid) == 0);
    assert(invalid == 0);
    assert(syntax_custom_language_count() == 0);
    assert(syntax_detect_language("tool.py", NULL) == python);

    unlink(path);
    unlink(bad_path);
    rmdir(dir);
    return 0;
}

#define _POSIX_C_SOURCE 200809L

#include "session_store.h"
#include "core.h"

#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define SESSION_FILE_CAP (64 * 1024)
#define RECOVERY_NAME_CAP 128

static int ensure_dir_tree(const char *path)
{
    char copy[FOLIO_SESSION_PATH_CAP];
    size_t length;
    struct stat st;

    if (!path || !*path || strlen(path) >= sizeof copy) {
        errno = ENAMETOOLONG;
        return -1;
    }
    strcpy(copy, path);
    length = strlen(copy);
    while (length > 1 && copy[length - 1] == '/')
        copy[--length] = '\0';

    for (char *p = copy + 1; *p; p++) {
        if (*p != '/')
            continue;
        *p = '\0';
        if (mkdir(copy, 0700) != 0 && errno != EEXIST)
            return -1;
        *p = '/';
    }
    if (mkdir(copy, 0700) != 0 && errno != EEXIST)
        return -1;
    if (stat(copy, &st) != 0)
        return -1;
    if (!S_ISDIR(st.st_mode)) {
        errno = ENOTDIR;
        return -1;
    }
    return 0;
}

static int ensure_parent_dir(const char *path)
{
    const char *slash = strrchr(path, '/');
    char parent[FOLIO_SESSION_PATH_CAP];
    size_t length;

    if (!slash)
        return 0;
    length = slash == path ? 1 : (size_t)(slash - path);
    if (length >= sizeof parent) {
        errno = ENAMETOOLONG;
        return -1;
    }
    memcpy(parent, path, length);
    parent[length] = '\0';
    return ensure_dir_tree(parent);
}

static unsigned long long text_hash(const char *text)
{
    unsigned long long hash = 1469598103934665603ULL;
    const unsigned char *p = (const unsigned char *)text;
    while (*p) {
        hash ^= *p++;
        hash *= 1099511628211ULL;
    }
    return hash;
}

static bool valid_recovery_name(const char *name)
{
    size_t length = strlen(name);
    if (length < 14 || length >= RECOVERY_NAME_CAP)
        return false;
    if (strncmp(name, "recovery-", 9) != 0)
        return false;
    if (strcmp(name + length - 4, ".txt") != 0)
        return false;
    for (size_t i = 9; i + 4 < length; i++) {
        char c = name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '-' || c == '_'))
            return false;
    }
    return true;
}

static int validate_session(const FolioSession *session)
{
    bool active_found = session->active_id == 0;

    if (!session || session->count < 0 ||
        session->count > FOLIO_SESSION_MAX_DOCS ||
        strlen(session->root) >= FOLIO_SESSION_PATH_CAP) {
        errno = EINVAL;
        return -1;
    }
    for (int i = 0; i < session->count; i++) {
        const FolioSessionDoc *doc = &session->docs[i];
        if (doc->id <= 0 || doc->mode < 0 || doc->mode > 100 ||
            doc->cursor < 0 ||
            strlen(doc->path) >= FOLIO_SESSION_PATH_CAP ||
            strlen(doc->name) >= FOLIO_SESSION_NAME_CAP ||
            (doc->untitled && doc->path[0]) ||
            (!doc->untitled && !doc->path[0]) ||
            ((doc->dirty || doc->untitled) && !doc->text) ||
            (doc->text && strlen(doc->text) >= FOLIO_SESSION_TEXT_CAP)) {
            errno = EINVAL;
            return -1;
        }
        if (doc->id == session->active_id)
            active_found = true;
        for (int j = 0; j < i; j++) {
            if (session->docs[j].id == doc->id) {
                errno = EINVAL;
                return -1;
            }
        }
    }
    if (!active_found) {
        errno = EINVAL;
        return -1;
    }
    return 0;
}

static void cleanup_recovery(const char *recovery_dir,
                             char names[][RECOVERY_NAME_CAP], int count)
{
    DIR *dir = opendir(recovery_dir);
    struct dirent *entry;

    if (!dir)
        return;
    while ((entry = readdir(dir)) != NULL) {
        bool referenced = false;
        char path[FOLIO_SESSION_PATH_CAP];
        int written;

        if (!valid_recovery_name(entry->d_name))
            continue;
        for (int i = 0; i < count; i++) {
            if (names[i][0] && strcmp(names[i], entry->d_name) == 0)
                referenced = true;
        }
        if (referenced)
            continue;
        written = snprintf(path, sizeof path, "%s/%s", recovery_dir,
                           entry->d_name);
        if (written >= 0 && (size_t)written < sizeof path)
            unlink(path);
    }
    closedir(dir);
}

int folio_session_save(const char *session_path, const char *recovery_dir,
                       const FolioSession *session)
{
    char recovery_names[FOLIO_SESSION_MAX_DOCS][RECOVERY_NAME_CAP] = {{0}};
    char *buffer;
    size_t length = 0;
    int written;

    if (!session_path || !recovery_dir || validate_session(session) != 0)
        return -1;
    if (ensure_parent_dir(session_path) != 0 ||
        ensure_dir_tree(recovery_dir) != 0)
        return -1;
    if (chmod(recovery_dir, 0700) != 0)
        return -1;

    for (int i = 0; i < session->count; i++) {
        const FolioSessionDoc *doc = &session->docs[i];
        char path[FOLIO_SESSION_PATH_CAP];

        if (!doc->dirty && !doc->untitled)
            continue;
        written = snprintf(recovery_names[i], RECOVERY_NAME_CAP,
                           "recovery-%d-%016llx.txt", doc->id,
                           text_hash(doc->text));
        if (written < 0 || written >= RECOVERY_NAME_CAP) {
            errno = ENAMETOOLONG;
            return -1;
        }
        written = snprintf(path, sizeof path, "%s/%s", recovery_dir,
                           recovery_names[i]);
        if (written < 0 || (size_t)written >= sizeof path) {
            errno = ENAMETOOLONG;
            return -1;
        }
        if (atomic_save_mode(path, doc->text, 0600, NULL) != 0)
            return -1;
    }

    buffer = malloc(SESSION_FILE_CAP);
    if (!buffer)
        return -1;

#define APPEND(...)                                                        \
    do {                                                                   \
        written = snprintf(buffer + length, SESSION_FILE_CAP - length,    \
                           __VA_ARGS__);                                   \
        if (written < 0 ||                                                 \
            (size_t)written >= SESSION_FILE_CAP - length) {                \
            free(buffer);                                                  \
            errno = ENAMETOOLONG;                                          \
            return -1;                                                     \
        }                                                                  \
        length += (size_t)written;                                         \
    } while (0)

    APPEND("FOLIO2\n");
    APPEND("root %zu\n%s\n", strlen(session->root), session->root);
    APPEND("active %d\n", session->active_id);
    APPEND("count %d\n", session->count);
    for (int i = 0; i < session->count; i++) {
        const FolioSessionDoc *doc = &session->docs[i];
        APPEND("doc %d %d %d %d %d %d %lld %lld %lld %lld %lld %zu %zu %zu\n",
               doc->id, doc->mode, doc->cursor, doc->dirty ? 1 : 0,
               doc->untitled ? 1 : 0, doc->has_stamp ? 1 : 0,
               doc->stamp_dev, doc->stamp_ino, doc->stamp_size,
               doc->stamp_mtime_sec, doc->stamp_mtime_nsec,
               strlen(doc->path), strlen(doc->name),
               strlen(recovery_names[i]));
        APPEND("%s\n%s\n%s\n", doc->path, doc->name, recovery_names[i]);
    }
#undef APPEND

    if (atomic_save_mode(session_path, buffer, 0600, NULL) != 0) {
        int saved = errno;
        free(buffer);
        errno = saved;
        return -1;
    }
    free(buffer);
    cleanup_recovery(recovery_dir, recovery_names, session->count);
    return 0;
}

typedef struct {
    const char *cursor;
    const char *end;
} Parser;

static bool parser_literal(Parser *parser, const char *literal)
{
    size_t length = strlen(literal);
    if ((size_t)(parser->end - parser->cursor) < length ||
        memcmp(parser->cursor, literal, length) != 0)
        return false;
    parser->cursor += length;
    return true;
}

static bool parser_long_long(Parser *parser, long long *out)
{
    char *end;
    long long value;

    if (parser->cursor >= parser->end)
        return false;
    errno = 0;
    value = strtoll(parser->cursor, &end, 10);
    if (errno || end == parser->cursor || end > parser->end)
        return false;
    parser->cursor = end;
    *out = value;
    return true;
}

static bool parser_space(Parser *parser)
{
    if (parser->cursor >= parser->end || *parser->cursor != ' ')
        return false;
    parser->cursor++;
    return true;
}

static bool parser_newline(Parser *parser)
{
    if (parser->cursor >= parser->end || *parser->cursor != '\n')
        return false;
    parser->cursor++;
    return true;
}

static bool parser_field(Parser *parser, long long length, char *out,
                         size_t cap)
{
    if (length < 0 || (size_t)length >= cap ||
        (size_t)(parser->end - parser->cursor) < (size_t)length + 1)
        return false;
    memcpy(out, parser->cursor, (size_t)length);
    out[length] = '\0';
    if (memchr(out, '\0', (size_t)length))
        return false;
    parser->cursor += length;
    return parser_newline(parser);
}

static int load_legacy(const char *buffer, FolioSession *out)
{
    char *copy = strdup(buffer);
    char *state = NULL;
    char *line;
    long long active;
    char *end;

    if (!copy)
        return -1;
    line = strtok_r(copy, "\n", &state);
    if (!line || strcmp(line, "FOLIO1") != 0)
        goto fail;
    line = strtok_r(NULL, "\n", &state);
    if (!line || strlen(line) >= sizeof out->root)
        goto fail;
    strcpy(out->root, line);
    line = strtok_r(NULL, "\n", &state);
    if (!line)
        goto fail;
    errno = 0;
    active = strtoll(line, &end, 10);
    if (errno || end == line || *end)
        goto fail;
    while ((line = strtok_r(NULL, "\n", &state)) != NULL) {
        FolioSessionDoc *doc;
        const char *name;
        if (!*line)
            continue;
        if (out->count >= FOLIO_SESSION_MAX_DOCS ||
            strlen(line) >= FOLIO_SESSION_PATH_CAP)
            goto fail;
        doc = &out->docs[out->count];
        memset(doc, 0, sizeof *doc);
        doc->id = out->count + 1;
        strcpy(doc->path, line);
        name = strrchr(line, '/');
        name = name ? name + 1 : line;
        snprintf(doc->name, sizeof doc->name, "%s", name);
        out->count++;
    }
    if (out->count > 0) {
        if (active < 0)
            active = 0;
        if (active >= out->count)
            active = out->count - 1;
        out->active_id = out->docs[active].id;
    }
    free(copy);
    return 0;

fail:
    free(copy);
    errno = EINVAL;
    return -1;
}

int folio_session_load(const char *session_path, const char *recovery_dir,
                       FolioSession *out)
{
    char *buffer;
    Parser parser;
    long long root_length;
    long long active_id;
    long long count;

    if (!session_path || !recovery_dir || !out) {
        errno = EINVAL;
        return -1;
    }
    memset(out, 0, sizeof *out);
    buffer = malloc(SESSION_FILE_CAP);
    if (!buffer)
        return -1;
    if (read_text(session_path, buffer, SESSION_FILE_CAP) != 0) {
        int saved = errno;
        free(buffer);
        memset(out, 0, sizeof *out);
        errno = saved;
        return -1;
    }
    if (strncmp(buffer, "FOLIO1\n", 7) == 0) {
        int result = load_legacy(buffer, out);
        int saved = errno;
        free(buffer);
        if (result != 0)
            memset(out, 0, sizeof *out);
        errno = saved;
        return result;
    }

    parser.cursor = buffer;
    parser.end = buffer + strlen(buffer);
    if (!parser_literal(&parser, "FOLIO2\n") ||
        !parser_literal(&parser, "root ") ||
        !parser_long_long(&parser, &root_length) ||
        !parser_newline(&parser) ||
        !parser_field(&parser, root_length, out->root, sizeof out->root) ||
        !parser_literal(&parser, "active ") ||
        !parser_long_long(&parser, &active_id) ||
        !parser_newline(&parser) ||
        !parser_literal(&parser, "count ") ||
        !parser_long_long(&parser, &count) ||
        !parser_newline(&parser) ||
        active_id < 0 || active_id > INT_MAX ||
        count < 0 || count > FOLIO_SESSION_MAX_DOCS)
        goto invalid;
    out->active_id = (int)active_id;
    out->count = (int)count;

    for (int i = 0; i < out->count; i++) {
        FolioSessionDoc *doc = &out->docs[i];
        long long id, mode, cursor, dirty, untitled, has_stamp;
        long long path_length, name_length, recovery_length;
        char recovery_name[RECOVERY_NAME_CAP];

        memset(doc, 0, sizeof *doc);
        if (!parser_literal(&parser, "doc ") ||
            !parser_long_long(&parser, &id) || !parser_space(&parser) ||
            !parser_long_long(&parser, &mode) || !parser_space(&parser) ||
            !parser_long_long(&parser, &cursor) || !parser_space(&parser) ||
            !parser_long_long(&parser, &dirty) || !parser_space(&parser) ||
            !parser_long_long(&parser, &untitled) || !parser_space(&parser) ||
            !parser_long_long(&parser, &has_stamp) || !parser_space(&parser) ||
            !parser_long_long(&parser, &doc->stamp_dev) ||
            !parser_space(&parser) ||
            !parser_long_long(&parser, &doc->stamp_ino) ||
            !parser_space(&parser) ||
            !parser_long_long(&parser, &doc->stamp_size) ||
            !parser_space(&parser) ||
            !parser_long_long(&parser, &doc->stamp_mtime_sec) ||
            !parser_space(&parser) ||
            !parser_long_long(&parser, &doc->stamp_mtime_nsec) ||
            !parser_space(&parser) ||
            !parser_long_long(&parser, &path_length) ||
            !parser_space(&parser) ||
            !parser_long_long(&parser, &name_length) ||
            !parser_space(&parser) ||
            !parser_long_long(&parser, &recovery_length) ||
            !parser_newline(&parser) ||
            !parser_field(&parser, path_length, doc->path, sizeof doc->path) ||
            !parser_field(&parser, name_length, doc->name, sizeof doc->name) ||
            !parser_field(&parser, recovery_length, recovery_name,
                          sizeof recovery_name))
            goto invalid;

        if (id <= 0 || id > INT_MAX || mode < 0 || mode > 100 ||
            cursor < 0 || cursor > INT_MAX ||
            (dirty != 0 && dirty != 1) ||
            (untitled != 0 && untitled != 1) ||
            (has_stamp != 0 && has_stamp != 1))
            goto invalid;
        doc->id = (int)id;
        doc->mode = (int)mode;
        doc->cursor = (int)cursor;
        doc->dirty = dirty != 0;
        doc->untitled = untitled != 0;
        doc->has_stamp = has_stamp != 0;

        if (doc->dirty || doc->untitled) {
            char recovery_path[FOLIO_SESSION_PATH_CAP];
            int written;
            if (!valid_recovery_name(recovery_name))
                goto invalid;
            written = snprintf(recovery_path, sizeof recovery_path, "%s/%s",
                               recovery_dir, recovery_name);
            if (written < 0 || (size_t)written >= sizeof recovery_path)
                goto invalid;
            doc->text = malloc(FOLIO_SESSION_TEXT_CAP);
            if (!doc->text)
                goto fail;
            if (read_text(recovery_path, doc->text,
                          FOLIO_SESSION_TEXT_CAP) != 0)
                goto fail;
        } else if (recovery_name[0] != '\0') {
            goto invalid;
        }
    }
    if (parser.cursor != parser.end || validate_session(out) != 0)
        goto invalid;

    free(buffer);
    return 0;

invalid:
    errno = EINVAL;
fail:
    {
        int saved = errno ? errno : EINVAL;
        folio_session_free(out);
        free(buffer);
        errno = saved;
        return -1;
    }
}

void folio_session_free(FolioSession *session)
{
    if (!session)
        return;
    for (int i = 0; i < FOLIO_SESSION_MAX_DOCS; i++) {
        free(session->docs[i].text);
        session->docs[i].text = NULL;
    }
    memset(session, 0, sizeof *session);
}

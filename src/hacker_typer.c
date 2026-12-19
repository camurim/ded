#include <assert.h>
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "./hacker_typer.h"

#define ARRAY_LEN(xs) (sizeof(xs) / sizeof((xs)[0]))

static const char *const ignored_dirs[] = {
    ".", "..", ".git", ".hg", ".svn", ".idea", ".vscode", ".cache",
    ".next", ".nuxt", ".gradle", ".pytest_cache", ".mypy_cache", ".tox",
    ".venv", "venv", "env", "node_modules", "target", "dist", "build",
    "out", "bin", "obj", "__pycache__", "vendor", "coverage",
};

static const char *const binary_exts[] = {
    "png", "jpg", "jpeg", "gif", "bmp", "ico", "webp", "tiff", "psd",
    "mp3", "mp4", "wav", "ogg", "flac", "avi", "mkv", "mov", "webm",
    "pdf", "zip", "tar", "gz", "bz2", "xz", "7z", "rar",
    "exe", "dll", "so", "dylib", "a", "o", "obj", "lib", "class",
    "pyc", "pyo", "wasm", "ttf", "otf", "woff", "woff2", "eot",
    "db", "sqlite", "sqlite3", "bin", "dat", "pack", "idx", "lock",
};

static char *ht_strdup(const char *s)
{
    size_t n = strlen(s);
    char *copy = malloc(n + 1);
    assert(copy != NULL && "Buy more RAM lol");
    memcpy(copy, s, n + 1);
    return copy;
}

static bool str_eq_ci(const char *a, const char *b)
{
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

bool ht_is_ignored_dir_name(const char *name)
{
    if (!name || name[0] == '\0') return true;
    for (size_t i = 0; i < ARRAY_LEN(ignored_dirs); ++i) {
        if (strcmp(name, ignored_dirs[i]) == 0) return true;
    }
    return false;
}

bool ht_is_binary_extension(const char *file_path)
{
    if (!file_path) return true;
    const char *base = file_path;
    for (const char *p = file_path; *p != '\0'; ++p) {
        if (*p == '/' || *p == '\\') base = p + 1;
    }
    const char *dot = strrchr(base, '.');
    if (!dot || dot[1] == '\0') return false;
    const char *ext = dot + 1;

    for (size_t i = 0; i < ARRAY_LEN(binary_exts); ++i) {
        if (str_eq_ci(ext, binary_exts[i])) return true;
    }
    return false;
}

bool ht_buffer_looks_binary(const char *buf, size_t len)
{
    if (!buf || len == 0) return false;
    size_t probe = len < 512 ? len : 512;
    size_t suspicious = 0;
    for (size_t i = 0; i < probe; ++i) {
        unsigned char c = (unsigned char)buf[i];
        if (c == 0) return true;
        if (c < 0x09 || (c > 0x0D && c < 0x20)) {
            suspicious += 1;
        }
    }
    return (suspicious * 10 > probe * 3); // > 30% non-printable control bytes
}

static bool ht_file_is_readable_text(const char *file_path)
{
    if (ht_is_binary_extension(file_path)) return false;

    FILE *f = fopen(file_path, "rb");
    if (!f) return false;

    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return false;
    }
    long sz = ftell(f);
    if (sz <= 0 || (size_t)sz > HT_MAX_FILE_BYTES) {
        fclose(f);
        return false;
    }
    if (fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return false;
    }

    char sample[512];
    size_t n = fread(sample, 1, sizeof(sample), f);
    fclose(f);

    return !ht_buffer_looks_binary(sample, n);
}

static void ht_queue_clear(Ht_File_Queue *q)
{
    for (size_t i = 0; i < q->count; ++i) {
        free(q->items[i]);
    }
    q->count = 0;
}

static int ht_path_cmp(const void *a, const void *b)
{
    const char *pa = *(const char *const *)a;
    const char *pb = *(const char *const *)b;
    return strcmp(pa, pb);
}

void ht_init(Hacker_Typer *ht)
{
    memset(ht, 0, sizeof(*ht));
    ht->chunk_size = HT_DEFAULT_CHUNK_SIZE;
}

void ht_free(Hacker_Typer *ht)
{
    ht_queue_clear(&ht->queue);
    free(ht->queue.items);
    free(ht->source.items);
    memset(ht, 0, sizeof(*ht));
}

void ht_set_chunk_size(Hacker_Typer *ht, size_t chunk_size)
{
    if (chunk_size < HT_MIN_CHUNK_SIZE) chunk_size = HT_MIN_CHUNK_SIZE;
    if (chunk_size > HT_MAX_CHUNK_SIZE) chunk_size = HT_MAX_CHUNK_SIZE;
    ht->chunk_size = chunk_size;
}

void ht_adjust_chunk_size(Hacker_Typer *ht, int delta)
{
    int next = (int)ht->chunk_size + delta;
    if (next < HT_MIN_CHUNK_SIZE) next = HT_MIN_CHUNK_SIZE;
    if (next > HT_MAX_CHUNK_SIZE) next = HT_MAX_CHUNK_SIZE;
    ht->chunk_size = (size_t)next;
}

static void ht_join_path(const char *dir, const char *name, String_Builder *out)
{
    out->count = 0;
    size_t dlen = strlen(dir);
    sb_append_buf(out, dir, dlen);
    if (dlen > 0 && dir[dlen - 1] != '/' && dir[dlen - 1] != '\\') {
        sb_append_cstr(out, "/");
    }
    sb_append_cstr(out, name);
    sb_append_null(out);
}

static Errno ht_scan_dir_rec(Hacker_Typer *ht, const char *dir_path, int depth)
{
    if (depth > 32) return 0; // Guard against symlink loops

    Files entries = {0};
    Errno err = read_entire_dir(dir_path, &entries);
    if (err != 0) {
        free(entries.items);
        return err;
    }

    String_Builder full_path = {0};

    for (size_t i = 0; i < entries.count; ++i) {
        const char *name = entries.items[i];
        if (!name || name[0] == '\0') continue;

        ht_join_path(dir_path, name, &full_path);

        File_Type ft = FT_OTHER;
        if (type_of_file(full_path.items, &ft) != 0) {
            continue;
        }

        if (ft == FT_DIRECTORY) {
            if (ht_is_ignored_dir_name(name)) continue;
            ht_scan_dir_rec(ht, full_path.items, depth + 1);
        } else if (ft == FT_REGULAR) {
            if (name[0] == '.' && strcmp(name, ".env.example") != 0 &&
                strcmp(name, ".gitignore") != 0 && strcmp(name, ".bashrc") != 0 &&
                strcmp(name, ".zshrc") != 0) {
                continue;
            }
            if (!ht_file_is_readable_text(full_path.items)) continue;
            da_append(&ht->queue, ht_strdup(full_path.items));
        }
    }

    free(full_path.items);
    free(entries.items);
    return 0;
}

Errno ht_load_current_file(Hacker_Typer *ht)
{
    if (ht->queue.count == 0) return ENOENT;
    if (ht->current_file_index >= ht->queue.count) {
        ht->current_file_index = 0;
    }

    const char *path = ht->queue.items[ht->current_file_index];
    ht->source.count = 0;
    ht->source_cursor = 0;

    Errno err = read_entire_file(path, &ht->source);
    if (err != 0) return err;

    return 0;
}

Errno ht_load_file(Hacker_Typer *ht, const char *file_path)
{
    File_Type ft = FT_OTHER;
    Errno err = type_of_file(file_path, &ft);
    if (err != 0) return err;
    if (ft != FT_REGULAR) return EINVAL;

    ht_queue_clear(&ht->queue);
    da_append(&ht->queue, ht_strdup(file_path));
    ht->current_file_index = 0;
    ht->initialized = true;
    return ht_load_current_file(ht);
}

Errno ht_load_dir(Hacker_Typer *ht, const char *dir_path)
{
    File_Type ft = FT_OTHER;
    Errno err = type_of_file(dir_path, &ft);
    if (err != 0) return err;
    if (ft != FT_DIRECTORY) return ENOTDIR;

    ht_queue_clear(&ht->queue);
    err = ht_scan_dir_rec(ht, dir_path, 0);
    if (err != 0) return err;

    if (ht->queue.count == 0) return ENOENT;

    qsort(ht->queue.items, ht->queue.count, sizeof(*ht->queue.items), ht_path_cmp);
    ht->current_file_index = 0;
    ht->initialized = true;
    return ht_load_current_file(ht);
}

Errno ht_next_file(Hacker_Typer *ht)
{
    if (ht->queue.count == 0) return ENOENT;
    ht->current_file_index = (ht->current_file_index + 1) % ht->queue.count;
    return ht_load_current_file(ht);
}

Errno ht_prev_file(Hacker_Typer *ht)
{
    if (ht->queue.count == 0) return ENOENT;
    ht->current_file_index = (ht->current_file_index + ht->queue.count - 1) % ht->queue.count;
    return ht_load_current_file(ht);
}

const char *ht_current_path(const Hacker_Typer *ht)
{
    if (ht->queue.count == 0 || ht->current_file_index >= ht->queue.count) {
        return NULL;
    }
    return ht->queue.items[ht->current_file_index];
}

bool ht_at_file_end(const Hacker_Typer *ht)
{
    return ht->source_cursor >= ht->source.count;
}

size_t ht_next_chunk(Hacker_Typer *ht, char *out_buf, size_t out_cap, bool *out_has_newline)
{
    if (out_has_newline) *out_has_newline = false;
    if (!out_buf || out_cap == 0 || ht->source_cursor >= ht->source.count) {
        return 0;
    }

    size_t written = 0;
    size_t chars_emitted = 0;
    size_t target = ht->chunk_size;
    if (target < HT_MIN_CHUNK_SIZE) target = HT_MIN_CHUNK_SIZE;

    while (ht->source_cursor < ht->source.count && chars_emitted < target && written < out_cap) {
        char c = ht->source.items[ht->source_cursor];
        if (c == '\r') {
            ht->source_cursor++;
            continue; // Normalize CRLF -> LF
        }

        size_t step = utf8_decode(&ht->source.items[ht->source_cursor],
                                  ht->source.count - ht->source_cursor, NULL);
        if (step == 0) step = 1;
        if (written + step > out_cap) break;

        for (size_t k = 0; k < step; ++k) {
            out_buf[written++] = ht->source.items[ht->source_cursor++];
        }
        chars_emitted += 1;

        if (c == '\n') {
            if (out_has_newline) *out_has_newline = true;
            // Automatically include leading indentation on the new line for smooth pacing
            while (ht->source_cursor < ht->source.count && written < out_cap) {
                char next_c = ht->source.items[ht->source_cursor];
                if (next_c == ' ' || next_c == '\t') {
                    out_buf[written++] = next_c;
                    ht->source_cursor++;
                } else {
                    break;
                }
            }
            break;
        }
    }

    return written;
}

void ht_step_back(Hacker_Typer *ht)
{
    if (ht->source_cursor > 0) {
        ht->source_cursor = utf8_prev_offset(ht->source.items, ht->source_cursor);
    }
}

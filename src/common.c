#ifndef _WIN32
#    ifndef _POSIX_C_SOURCE
#        define _POSIX_C_SOURCE 200809L
#    endif
#endif

#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

#ifdef _WIN32
#    define WIN32_LEAN_AND_MEAN
#    include <windows.h>
#    define MINIRENT_IMPLEMENTATION
#    include "./minirent.h"
#else
#    include <dirent.h>
#    include <sys/types.h>
#    include <sys/stat.h>
#    include <unistd.h>
#    ifdef __APPLE__
#        include <mach-o/dyld.h>
#    endif
#endif // _WIN32

#include "common.h"
#define ARENA_IMPLEMENTATION
#include "./arena.h"
#define SV_IMPLEMENTATION
#include "sv.h"

static Arena temporary_arena = {0};

char *temp_strdup(const char *s)
{
    size_t n = strlen(s);
    char *ds = arena_alloc(&temporary_arena, n + 1);
    memcpy(ds, s, n);
    ds[n] = '\0';
    return ds;
}

void temp_reset(void)
{
    arena_reset(&temporary_arena);
}

Errno read_entire_dir(const char *dir_path, Files *files)
{
    Errno result = 0;
    DIR *dir = NULL;

    dir = opendir(dir_path);
    if (dir == NULL) {
        return_defer(errno);
    }

    errno = 0;
    struct dirent *ent = readdir(dir);
    while (ent != NULL) {
        da_append(files, temp_strdup(ent->d_name));
        ent = readdir(dir);
    }

    if (errno != 0) {
        return_defer(errno);
    }

defer:
    if (dir) closedir(dir);
    return result;
}

Errno write_entire_file(const char *file_path, const char *buf, size_t buf_size)
{
    Errno result = 0;
    FILE *f = NULL;

    f = fopen(file_path, "wb");
    if (f == NULL) return_defer(errno);

    fwrite(buf, 1, buf_size, f);
    if (ferror(f)) return_defer(errno);

defer:
    if (f) fclose(f);
    return result;
}

static Errno file_size(FILE *file, size_t *size)
{
    long saved = ftell(file);
    if (saved < 0) return errno;
    if (fseek(file, 0, SEEK_END) < 0) return errno;
    long result = ftell(file);
    if (result < 0) return errno;
    if (fseek(file, saved, SEEK_SET) < 0) return errno;
    *size = (size_t) result;
    return 0;
}

Errno read_entire_file(const char *file_path, String_Builder *sb)
{
    Errno result = 0;
    FILE *f = NULL;

    f = fopen(file_path, "r");
    if (f == NULL) return_defer(errno);

    size_t size;
    Errno err = file_size(f, &size);
    if (err != 0) return_defer(err);

    if (sb->capacity < size) {
        sb->capacity = size;
        sb->items = realloc(sb->items, sb->capacity*sizeof(*sb->items));
        assert(sb->items != NULL && "Buy more RAM lol");
    }

    fread(sb->items, size, 1, f);
    if (ferror(f)) return_defer(errno);
    sb->count = size;

defer:
    if (f) fclose(f);
    return result;
}

Vec4f hex_to_vec4f(uint32_t color)
{
    Vec4f result;
    uint32_t r = (color>>(3*8))&0xFF;
    uint32_t g = (color>>(2*8))&0xFF;
    uint32_t b = (color>>(1*8))&0xFF;
    uint32_t a = (color>>(0*8))&0xFF;
    result.x = r/255.0f;
    result.y = g/255.0f;
    result.z = b/255.0f;
    result.w = a/255.0f;
    return result;
}

Errno type_of_file(const char *file_path, File_Type *ft)
{
#ifdef _WIN32
    DWORD attrs = GetFileAttributesA(file_path);
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        return ENOENT;
    }
    if (attrs & FILE_ATTRIBUTE_DIRECTORY) {
        *ft = FT_DIRECTORY;
    } else {
        *ft = FT_REGULAR;
    }
#else
    struct stat sb = {0};
    if (stat(file_path, &sb) < 0) return errno;
    if (S_ISREG(sb.st_mode)) {
        *ft = FT_REGULAR;
    } else if (S_ISDIR(sb.st_mode)) {
        *ft = FT_DIRECTORY;
    } else {
        *ft = FT_OTHER;
    }
#endif
    return 0;
}

static bool file_exists_regular(const char *path)
{
    File_Type ft = FT_OTHER;
    return type_of_file(path, &ft) == 0 && ft == FT_REGULAR;
}

static bool get_executable_dir(char *out_buf, size_t out_cap)
{
    if (!out_buf || out_cap == 0) return false;
#if defined(_WIN32)
    DWORD len = GetModuleFileNameA(NULL, out_buf, (DWORD)out_cap);
    if (len == 0 || len >= (DWORD)out_cap) return false;
    out_buf[len] = '\0';
    char *slash = NULL;
    for (char *p = out_buf; *p != '\0'; ++p) {
        if (*p == '\\' || *p == '/') slash = p;
    }
    if (!slash) return false;
    *slash = '\0';
    return true;
#elif defined(__linux__)
    ssize_t len = readlink("/proc/self/exe", out_buf, out_cap - 1);
    if (len <= 0) return false;
    out_buf[len] = '\0';
#elif defined(__APPLE__)
    uint32_t size = (uint32_t)out_cap;
    if (_NSGetExecutablePath(out_buf, &size) != 0) return false;
#else
    return false;
#endif
#if !defined(_WIN32)
    char *slash = strrchr(out_buf, '/');
    if (!slash) return false;
    if (slash == out_buf) {
        out_buf[1] = '\0';
    } else {
        *slash = '\0';
    }
    return true;
#endif
}

static bool try_candidate(const char *base_dir, const char *sub_dir, const char *rel_path,
                          char *out_buf, size_t out_cap)
{
    if (!base_dir || base_dir[0] == '\0') return false;
    int n = 0;
    if (sub_dir && sub_dir[0] != '\0') {
        n = snprintf(out_buf, out_cap, "%s/%s/%s", base_dir, sub_dir, rel_path);
    } else {
        n = snprintf(out_buf, out_cap, "%s/%s", base_dir, rel_path);
    }
    if (n <= 0 || (size_t)n >= out_cap) return false;
    return file_exists_regular(out_buf);
}

bool resolve_asset_path(const char *rel_path, char *out_buf, size_t out_cap)
{
    if (!rel_path || !out_buf || out_cap == 0) return false;

    // Strip optional leading "./"
    while (rel_path[0] == '.' && rel_path[1] == '/') {
        rel_path += 2;
    }

    // 1. Explicit environment override (DED_DATA_DIR)
    const char *env_dir = getenv("DED_DATA_DIR");
    if (try_candidate(env_dir, NULL, rel_path, out_buf, out_cap)) {
        return true;
    }

    // 2. Current working directory (ideal for development & F5 shader hot-reload)
    if (try_candidate(".", NULL, rel_path, out_buf, out_cap)) {
        return true;
    }

    // 3. Relative to the executable itself (<exe_dir>/<rel> and <exe_dir>/../share/ded/<rel>)
    char exe_dir[1024];
    if (get_executable_dir(exe_dir, sizeof(exe_dir))) {
        if (try_candidate(exe_dir, NULL, rel_path, out_buf, out_cap)) {
            return true;
        }
        if (try_candidate(exe_dir, "../share/ded", rel_path, out_buf, out_cap)) {
            return true;
        }
    }

    // 4. Compile-time configured data directory (if provided via -DDED_DATA_DIR="...")
#ifdef DED_DATA_DIR
    if (try_candidate(DED_DATA_DIR, NULL, rel_path, out_buf, out_cap)) {
        return true;
    }
#endif

    // 5. User-level XDG data directory (~/.local/share/ded)
    const char *xdg_data = getenv("XDG_DATA_HOME");
    if (try_candidate(xdg_data, "ded", rel_path, out_buf, out_cap)) {
        return true;
    }
    const char *home = getenv("HOME");
    if (try_candidate(home, ".local/share/ded", rel_path, out_buf, out_cap)) {
        return true;
    }

    // 6. System-level standard directories
    if (try_candidate("/usr/local/share/ded", NULL, rel_path, out_buf, out_cap)) {
        return true;
    }
    if (try_candidate("/usr/share/ded", NULL, rel_path, out_buf, out_cap)) {
        return true;
    }

    // Fallback: return original relative path so error messages remain informative
    snprintf(out_buf, out_cap, "%s", rel_path);
    return false;
}

size_t utf8_decode(const char *buf, size_t len, uint32_t *out_codepoint)
{
    if (!buf || len == 0) {
        if (out_codepoint) *out_codepoint = 0;
        return 0;
    }

    unsigned char c0 = (unsigned char)buf[0];
    if (c0 < 0x80) {
        if (out_codepoint) *out_codepoint = c0;
        return 1;
    }
    if ((c0 & 0xE0) == 0xC0 && len >= 2) {
        unsigned char c1 = (unsigned char)buf[1];
        if ((c1 & 0xC0) == 0x80) {
            if (out_codepoint) *out_codepoint = ((uint32_t)(c0 & 0x1F) << 6) | (uint32_t)(c1 & 0x3F);
            return 2;
        }
    }
    if ((c0 & 0xF0) == 0xE0 && len >= 3) {
        unsigned char c1 = (unsigned char)buf[1];
        unsigned char c2 = (unsigned char)buf[2];
        if ((c1 & 0xC0) == 0x80 && (c2 & 0xC0) == 0x80) {
            if (out_codepoint) {
                *out_codepoint = ((uint32_t)(c0 & 0x0F) << 12) |
                                 ((uint32_t)(c1 & 0x3F) << 6)  |
                                 (uint32_t)(c2 & 0x3F);
            }
            return 3;
        }
    }
    if ((c0 & 0xF8) == 0xF0 && len >= 4) {
        unsigned char c1 = (unsigned char)buf[1];
        unsigned char c2 = (unsigned char)buf[2];
        unsigned char c3 = (unsigned char)buf[3];
        if ((c1 & 0xC0) == 0x80 && (c2 & 0xC0) == 0x80 && (c3 & 0xC0) == 0x80) {
            if (out_codepoint) {
                *out_codepoint = ((uint32_t)(c0 & 0x07) << 18) |
                                 ((uint32_t)(c1 & 0x3F) << 12) |
                                 ((uint32_t)(c2 & 0x3F) << 6)  |
                                 (uint32_t)(c3 & 0x3F);
            }
            return 4;
        }
    }

    // Invalid UTF-8 byte: advance 1 byte and emit replacement '?'
    if (out_codepoint) *out_codepoint = '?';
    return 1;
}

size_t utf8_prev_offset(const char *buf, size_t cursor)
{
    if (!buf || cursor == 0) return 0;
    size_t pos = cursor - 1;
    while (pos > 0 && (((unsigned char)buf[pos]) & 0xC0) == 0x80) {
        pos -= 1;
    }
    return pos;
}

size_t utf8_next_offset(const char *buf, size_t len, size_t cursor)
{
    if (!buf || cursor >= len) return len;
    size_t step = utf8_decode(buf + cursor, len - cursor, NULL);
    return cursor + (step > 0 ? step : 1);
}

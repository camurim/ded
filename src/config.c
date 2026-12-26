#ifndef _WIN32
#    ifndef _POSIX_C_SOURCE
#        define _POSIX_C_SOURCE 200809L
#    endif
#endif

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#    include <direct.h>
#else
#    include <sys/stat.h>
#    include <sys/types.h>
#endif

#include "./config.h"
#include "./hacker_typer.h"

void config_defaults(App_Config *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    cfg->fx_mask       = FX_CURSOR_PULSE | FX_DECRYPT;
    cfg->fx_intensity  = 1.0f;
    cfg->sound_enabled = false;
    cfg->spell_mode    = SPELL_MODE_OFF;
    cfg->word_wrap     = false;
    cfg->wrap_cols     = 80;
    cfg->show_hidden   = false;
    cfg->hacker_chunk  = HT_DEFAULT_CHUNK_SIZE;
    cfg->fullscreen    = false;
}

bool config_get_path(char *out_buf, size_t out_cap, bool create_dir)
{
    if (!out_buf || out_cap == 0) return false;
    char dir[1024] = {0};
#ifdef _WIN32
    const char *appdata = getenv("APPDATA");
    if (!appdata || appdata[0] == '\0') return false;
    snprintf(dir, sizeof(dir), "%s\\ded", appdata);
    if (create_dir) _mkdir(dir);
    snprintf(out_buf, out_cap, "%s\\config.ini", dir);
#else
    const char *xdg = getenv("XDG_CONFIG_HOME");
    if (xdg && xdg[0] != '\0') {
        if (create_dir) mkdir(xdg, 0755);
        snprintf(dir, sizeof(dir), "%s/ded", xdg);
    } else {
        const char *home = getenv("HOME");
        if (!home || home[0] == '\0') return false;
        char cfg_root[1024];
        snprintf(cfg_root, sizeof(cfg_root), "%s/.config", home);
        if (create_dir) mkdir(cfg_root, 0755);
        snprintf(dir, sizeof(dir), "%s/.config/ded", home);
    }
    if (create_dir) mkdir(dir, 0755);
    snprintf(out_buf, out_cap, "%s/config.ini", dir);
#endif
    return true;
}

static void trim_inplace(char *s)
{
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1])) {
        s[--len] = '\0';
    }
    char *start = s;
    while (*start && isspace((unsigned char)*start)) start++;
    if (start != s) {
        memmove(s, start, strlen(start) + 1);
    }
}

bool config_load(App_Config *cfg)
{
    config_defaults(cfg);

    char path[1024];
    if (!config_get_path(path, sizeof(path), false)) return false;

    FILE *f = fopen(path, "r");
    if (!f) return false;

    char line[256];
    while (fgets(line, sizeof(line), f)) {
        trim_inplace(line);
        if (line[0] == '\0' || line[0] == '#' || line[0] == ';') continue;

        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        char *key = line;
        char *val = eq + 1;
        trim_inplace(key);
        trim_inplace(val);

        if (strcmp(key, "fx_mask") == 0) {
            cfg->fx_mask = (uint32_t)strtoul(val, NULL, 10) & FX_ALL;
        } else if (strcmp(key, "fx_intensity") == 0) {
            float v = (float)atof(val);
            if (v < 0.25f) v = 0.25f;
            if (v > 2.0f)  v = 2.0f;
            cfg->fx_intensity = v;
        } else if (strcmp(key, "sound") == 0) {
            cfg->sound_enabled = (atoi(val) != 0);
        } else if (strcmp(key, "spell") == 0) {
            Spell_Mode m = SPELL_MODE_OFF;
            if (spell_parse_mode(val, &m)) cfg->spell_mode = m;
        } else if (strcmp(key, "word_wrap") == 0) {
            cfg->word_wrap = (atoi(val) != 0);
        } else if (strcmp(key, "wrap_cols") == 0) {
            int c = atoi(val);
            if (c < 20)  c = 20;
            if (c > 240) c = 240;
            cfg->wrap_cols = (size_t)c;
        } else if (strcmp(key, "show_hidden") == 0) {
            cfg->show_hidden = (atoi(val) != 0);
        } else if (strcmp(key, "hacker_chunk") == 0) {
            int ch = atoi(val);
            if (ch < HT_MIN_CHUNK_SIZE) ch = HT_MIN_CHUNK_SIZE;
            if (ch > HT_MAX_CHUNK_SIZE) ch = HT_MAX_CHUNK_SIZE;
            cfg->hacker_chunk = (size_t)ch;
        } else if (strcmp(key, "fullscreen") == 0) {
            cfg->fullscreen = (atoi(val) != 0);
        }
    }

    fclose(f);
    return true;
}

bool config_save(const App_Config *cfg)
{
    char path[1024];
    if (!config_get_path(path, sizeof(path), true)) return false;

    FILE *f = fopen(path, "w");
    if (!f) return false;

    fprintf(f, "# ded - Dramatic Editor configuration\n");
    fprintf(f, "fx_mask=%u\n", (unsigned)(cfg->fx_mask & FX_ALL));
    fprintf(f, "fx_intensity=%.2f\n", cfg->fx_intensity);
    fprintf(f, "sound=%d\n", cfg->sound_enabled ? 1 : 0);
    fprintf(f, "spell=%s\n", spell_mode_name(cfg->spell_mode));
    fprintf(f, "word_wrap=%d\n", cfg->word_wrap ? 1 : 0);
    fprintf(f, "wrap_cols=%zu\n", cfg->wrap_cols);
    fprintf(f, "show_hidden=%d\n", cfg->show_hidden ? 1 : 0);
    fprintf(f, "hacker_chunk=%zu\n", cfg->hacker_chunk);
    fprintf(f, "fullscreen=%d\n", cfg->fullscreen ? 1 : 0);

    fclose(f);
    return true;
}

bool config_reset(App_Config *cfg)
{
    config_defaults(cfg);
    return config_save(cfg);
}

#ifndef _WIN32
#    ifndef _POSIX_C_SOURCE
#        define _POSIX_C_SOURCE 200809L
#    endif
#endif

#include <assert.h>
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#    include <direct.h>
#else
#    include <sys/stat.h>
#    include <sys/types.h>
#endif

#include "./spell.h"

// ============================================================================
// UTF-8 Latin-1 helpers
// ============================================================================

static bool cp_is_alpha(uint32_t cp)
{
    if ((cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z')) return true;
    if (cp >= 0xC0 && cp <= 0xFF && cp != 0xD7 && cp != 0xF7) return true;
    return false;
}

static bool cp_is_upper(uint32_t cp)
{
    if (cp >= 'A' && cp <= 'Z') return true;
    if (cp >= 0xC0 && cp <= 0xDE && cp != 0xD7) return true;
    return false;
}

static uint32_t cp_tolower(uint32_t cp)
{
    if (cp >= 'A' && cp <= 'Z') return cp + 32;
    if (cp >= 0xC0 && cp <= 0xDE && cp != 0xD7) return cp + 32;
    return cp;
}

static uint32_t cp_toupper(uint32_t cp)
{
    if (cp >= 'a' && cp <= 'z') return cp - 32;
    if (cp >= 0xE0 && cp <= 0xFE && cp != 0xF7) return cp - 32;
    return cp;
}

static size_t utf8_encode_cp(uint32_t cp, char *out, size_t out_cap)
{
    if (cp < 0x80) {
        if (out_cap < 1) return 0;
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        if (out_cap < 2) return 0;
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    return 0;
}

static size_t word_to_lower_utf8(const char *src, size_t len, char *dst, size_t dst_cap)
{
    size_t i = 0, w = 0;
    while (i < len && w + 2 < dst_cap) {
        uint32_t cp = 0;
        size_t step = utf8_decode(src + i, len - i, &cp);
        if (step == 0) break;
        cp = cp_tolower(cp);
        size_t enc = utf8_encode_cp(cp, dst + w, dst_cap - 1 - w);
        if (enc == 0) {
            if (w + step >= dst_cap) break;
            memcpy(dst + w, src + i, step);
            w += step;
        } else {
            w += enc;
        }
        i += step;
    }
    if (dst_cap > 0) dst[w] = '\0';
    return w;
}

static uint64_t fnv1a_hash(const char *s, size_t len)
{
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; ++i) {
        h ^= (unsigned char)s[i];
        h *= 1099511628211ULL;
    }
    return h;
}

// ============================================================================
// Dictionary loading & O(1) lookup
// ============================================================================

static void spell_dict_free(Spell_Dict *d)
{
    free(d->blob);
    free(d->slots);
    memset(d, 0, sizeof(*d));
}

static bool spell_dict_load(Spell_Dict *d, const char *rel_asset_path)
{
    if (d->loaded) return true;

    char resolved[1024];
    if (!resolve_asset_path(rel_asset_path, resolved, sizeof(resolved))) {
        fprintf(stderr, "WARNING: Could not find dictionary `%s`\n", rel_asset_path);
        return false;
    }

    String_Builder sb = {0};
    Errno err = read_entire_file(resolved, &sb);
    if (err != 0 || sb.count == 0) {
        free(sb.items);
        fprintf(stderr, "WARNING: Could not read dictionary `%s`: %s\n", resolved, strerror(err));
        return false;
    }
    sb_append_null(&sb);

    // Count words and null-terminate each line in-place inside the contiguous blob
    size_t word_count = 0;
    for (size_t i = 0; i < sb.count - 1; ++i) {
        if (sb.items[i] == '\r' || sb.items[i] == '\n') {
            sb.items[i] = '\0';
        }
    }
    for (size_t i = 0; i < sb.count - 1; ) {
        while (i < sb.count - 1 && sb.items[i] == '\0') i++;
        if (i >= sb.count - 1) break;
        word_count++;
        while (i < sb.count - 1 && sb.items[i] != '\0') i++;
    }

    size_t cap = 1024;
    while (cap < word_count * 2) cap <<= 1;

    uint32_t *slots = calloc(cap, sizeof(uint32_t));
    if (!slots) {
        free(sb.items);
        return false;
    }

    size_t mask = cap - 1;
    for (size_t i = 0; i < sb.count - 1; ) {
        while (i < sb.count - 1 && sb.items[i] == '\0') i++;
        if (i >= sb.count - 1) break;
        size_t start = i;
        while (i < sb.count - 1 && sb.items[i] != '\0') i++;
        size_t wlen = i - start;
        if (wlen == 0) continue;

        uint64_t h = fnv1a_hash(sb.items + start, wlen);
        size_t idx = (size_t)(h & mask);
        while (slots[idx] != 0) {
            const char *existing = sb.items + (slots[idx] - 1);
            if (strncmp(existing, sb.items + start, wlen) == 0 && existing[wlen] == '\0') {
                break;
            }
            idx = (idx + 1) & mask;
        }
        if (slots[idx] == 0) {
            slots[idx] = (uint32_t)(start + 1);
        }
    }

    d->blob = sb.items;
    d->blob_len = sb.count;
    d->slots = slots;
    d->slots_cap = cap;
    d->word_count = word_count;
    d->loaded = true;
    printf("Spell dictionary loaded: %s (%zu words)\n", resolved, word_count);
    return true;
}

static bool spell_dict_contains(const Spell_Dict *d, const char *lower_word, size_t len)
{
    if (!d->loaded || d->slots_cap == 0 || len == 0) return false;
    size_t mask = d->slots_cap - 1;
    size_t idx = (size_t)(fnv1a_hash(lower_word, len) & mask);
    while (d->slots[idx] != 0) {
        const char *entry = d->blob + (d->slots[idx] - 1);
        if (strncmp(entry, lower_word, len) == 0 && entry[len] == '\0') {
            return true;
        }
        idx = (idx + 1) & mask;
    }
    return false;
}

// ============================================================================
// User & ignored word lists
// ============================================================================

static void word_list_free(Spell_Word_List *wl)
{
    for (size_t i = 0; i < wl->count; ++i) free(wl->items[i]);
    free(wl->items);
    memset(wl, 0, sizeof(*wl));
}

static bool word_list_contains(const Spell_Word_List *wl, const char *lower_word, size_t len)
{
    for (size_t i = 0; i < wl->count; ++i) {
        if (strncmp(wl->items[i], lower_word, len) == 0 && wl->items[i][len] == '\0') {
            return true;
        }
    }
    return false;
}

static void word_list_add(Spell_Word_List *wl, const char *lower_word, size_t len)
{
    if (len == 0 || word_list_contains(wl, lower_word, len)) return;
    char *copy = malloc(len + 1);
    if (!copy) return;
    memcpy(copy, lower_word, len);
    copy[len] = '\0';
    da_append(wl, copy);
}

static bool get_user_dict_path(char *out_buf, size_t out_cap, bool create_dir)
{
    char dir[1024] = {0};
#ifdef _WIN32
    const char *appdata = getenv("APPDATA");
    if (!appdata || appdata[0] == '\0') return false;
    snprintf(dir, sizeof(dir), "%s\\ded", appdata);
    if (create_dir) _mkdir(dir);
    snprintf(out_buf, out_cap, "%s\\user.dic", dir);
#else
    const char *xdg = getenv("XDG_CONFIG_HOME");
    if (xdg && xdg[0] != '\0') {
        snprintf(dir, sizeof(dir), "%s/ded", xdg);
    } else {
        const char *home = getenv("HOME");
        if (!home || home[0] == '\0') return false;
        char cfg[1024];
        snprintf(cfg, sizeof(cfg), "%s/.config", home);
        if (create_dir) mkdir(cfg, 0755);
        snprintf(dir, sizeof(dir), "%s/.config/ded", home);
    }
    if (create_dir) mkdir(dir, 0755);
    snprintf(out_buf, out_cap, "%s/user.dic", dir);
#endif
    return true;
}

static void load_user_dict_once(Spell_Checker *sc)
{
    if (sc->user_dict_loaded) return;
    sc->user_dict_loaded = true;

    char path[1024];
    if (!get_user_dict_path(path, sizeof(path), false)) return;

    FILE *f = fopen(path, "r");
    if (!f) return;

    char line[128];
    while (fgets(line, sizeof(line), f)) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r' || line[len - 1] == ' ')) {
            len--;
        }
        if (len > 0) {
            char lower[SPELL_MAX_WORD_BYTES];
            size_t llen = word_to_lower_utf8(line, len, lower, sizeof(lower));
            word_list_add(&sc->user_words, lower, llen);
        }
    }
    fclose(f);
}

static void ensure_dicts_for_mode(Spell_Checker *sc)
{
    if (sc->mode == SPELL_MODE_OFF) return;
    load_user_dict_once(sc);
    if (sc->mode == SPELL_MODE_PT_BR || sc->mode == SPELL_MODE_BOTH) {
        spell_dict_load(&sc->pt_br, "dicts/pt_BR.txt");
    }
    if (sc->mode == SPELL_MODE_EN_US || sc->mode == SPELL_MODE_BOTH) {
        spell_dict_load(&sc->en_us, "dicts/en_US.txt");
    }
}

// ============================================================================
// Public lifecycle & mode API
// ============================================================================

void spell_init(Spell_Checker *sc)
{
    memset(sc, 0, sizeof(*sc));
    sc->mode = SPELL_MODE_OFF;
}

void spell_free(Spell_Checker *sc)
{
    spell_dict_free(&sc->pt_br);
    spell_dict_free(&sc->en_us);
    word_list_free(&sc->user_words);
    word_list_free(&sc->ignored_words);
    free(sc->spans.items);
    memset(sc, 0, sizeof(*sc));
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

bool spell_parse_mode(const char *str, Spell_Mode *out_mode)
{
    if (!str || !out_mode) return false;
    if (str_eq_ci(str, "off") || str_eq_ci(str, "none")) {
        *out_mode = SPELL_MODE_OFF;
        return true;
    }
    if (str_eq_ci(str, "pt") || str_eq_ci(str, "pt_br") || str_eq_ci(str, "pt-br") || str_eq_ci(str, "ptbr")) {
        *out_mode = SPELL_MODE_PT_BR;
        return true;
    }
    if (str_eq_ci(str, "en") || str_eq_ci(str, "en_us") || str_eq_ci(str, "en-us") || str_eq_ci(str, "enus")) {
        *out_mode = SPELL_MODE_EN_US;
        return true;
    }
    if (str_eq_ci(str, "both") || str_eq_ci(str, "all") || str_eq_ci(str, "pt+en")) {
        *out_mode = SPELL_MODE_BOTH;
        return true;
    }
    return false;
}

const char *spell_mode_name(Spell_Mode mode)
{
    switch (mode) {
    case SPELL_MODE_OFF:   return "OFF";
    case SPELL_MODE_PT_BR: return "PT-BR";
    case SPELL_MODE_EN_US: return "EN-US";
    case SPELL_MODE_BOTH:  return "PT+EN";
    default:               return "OFF";
    }
}

void spell_set_mode(Spell_Checker *sc, Spell_Mode mode)
{
    sc->mode = mode;
    if (mode == SPELL_MODE_OFF) {
        sc->spans.count = 0;
        sc->needs_recheck = false;
    } else {
        ensure_dicts_for_mode(sc);
        sc->needs_recheck = true;
    }
}

void spell_cycle_mode(Spell_Checker *sc)
{
    Spell_Mode next = (Spell_Mode)((sc->mode + 1) % SPELL_MODE_COUNT);
    spell_set_mode(sc, next);
}

bool spell_is_active(const Spell_Checker *sc)
{
    return sc->mode != SPELL_MODE_OFF;
}

static bool spell_check_lower(const Spell_Checker *sc, const char *lower, size_t len)
{
    if (word_list_contains(&sc->user_words, lower, len)) return true;
    if (word_list_contains(&sc->ignored_words, lower, len)) return true;

    if ((sc->mode == SPELL_MODE_PT_BR || sc->mode == SPELL_MODE_BOTH) &&
        spell_dict_contains(&sc->pt_br, lower, len)) {
        return true;
    }
    if ((sc->mode == SPELL_MODE_EN_US || sc->mode == SPELL_MODE_BOTH) &&
        spell_dict_contains(&sc->en_us, lower, len)) {
        return true;
    }
    return false;
}

bool spell_check_word(const Spell_Checker *sc, const char *word, size_t len)
{
    if (sc->mode == SPELL_MODE_OFF || len == 0) return true;
    if (len >= SPELL_MAX_WORD_BYTES) return true;

    // If no dictionary loaded for current mode, don't flag everything red
    bool any_loaded =
        ((sc->mode == SPELL_MODE_PT_BR || sc->mode == SPELL_MODE_BOTH) && sc->pt_br.loaded) ||
        ((sc->mode == SPELL_MODE_EN_US || sc->mode == SPELL_MODE_BOTH) && sc->en_us.loaded);
    if (!any_loaded) return true;

    char lower[SPELL_MAX_WORD_BYTES];
    size_t llen = word_to_lower_utf8(word, len, lower, sizeof(lower));
    if (llen == 0) return true;

    if (spell_check_lower(sc, lower, llen)) return true;

    // For hyphenated words (e.g. "guarda-chuva" or "fazer-se"), check parts if compound not listed
    const char *dash = strchr(lower, '-');
    if (dash != NULL) {
        bool all_ok = true;
        const char *p = lower;
        while (*p != '\0') {
            const char *q = strchr(p, '-');
            size_t part_len = q ? (size_t)(q - p) : strlen(p);
            if (part_len >= 2 && !spell_check_lower(sc, p, part_len)) {
                all_ok = false;
                break;
            }
            if (!q) break;
            p = q + 1;
        }
        if (all_ok) return true;
    }

    return false;
}

void spell_add_user_word(Spell_Checker *sc, const char *word, size_t len)
{
    if (len == 0 || len >= SPELL_MAX_WORD_BYTES) return;
    char lower[SPELL_MAX_WORD_BYTES];
    size_t llen = word_to_lower_utf8(word, len, lower, sizeof(lower));
    if (llen == 0 || word_list_contains(&sc->user_words, lower, llen)) return;

    word_list_add(&sc->user_words, lower, llen);
    sc->needs_recheck = true;

    char path[1024];
    if (get_user_dict_path(path, sizeof(path), true)) {
        FILE *f = fopen(path, "a");
        if (f) {
            fprintf(f, "%s\n", lower);
            fclose(f);
        }
    }
}

void spell_ignore_word(Spell_Checker *sc, const char *word, size_t len)
{
    if (len == 0 || len >= SPELL_MAX_WORD_BYTES) return;
    char lower[SPELL_MAX_WORD_BYTES];
    size_t llen = word_to_lower_utf8(word, len, lower, sizeof(lower));
    word_list_add(&sc->ignored_words, lower, llen);
    sc->needs_recheck = true;
}

// ============================================================================
// Suggestion engine (Norvig 1-edit + fast 2-edit Damerau-Levenshtein fallback)
// ============================================================================

static const uint32_t SPELL_ALPHABET[] = {
    'a','b','c','d','e','f','g','h','i','j','k','l','m',
    'n','o','p','q','r','s','t','u','v','w','x','y','z',
    0xE1, 0xE0, 0xE2, 0xE3, // á à â ã
    0xE9, 0xEA,             // é ê
    0xED,                   // í
    0xF3, 0xF4, 0xF5,       // ó ô õ
    0xFA, 0xFC,             // ú ü
    0xE7,                   // ç
};

static size_t encode_cps(const uint32_t *cps, size_t n, char *out, size_t out_cap)
{
    size_t w = 0;
    for (size_t i = 0; i < n && w + 2 < out_cap; ++i) {
        w += utf8_encode_cp(cps[i], out + w, out_cap - 1 - w);
    }
    out[w] = '\0';
    return w;
}

static void add_suggestion(
    char out[SPELL_MAX_SUGGESTIONS][SPELL_MAX_WORD_BYTES],
    size_t *count,
    const char *candidate,
    bool capitalize_first)
{
    if (*count >= SPELL_MAX_SUGGESTIONS) return;

    char formatted[SPELL_MAX_WORD_BYTES];
    if (capitalize_first) {
        uint32_t first_cp = 0;
        size_t step = utf8_decode(candidate, strlen(candidate), &first_cp);
        size_t w = utf8_encode_cp(cp_toupper(first_cp), formatted, sizeof(formatted) - 1);
        size_t rest_len = strlen(candidate + step);
        if (w + rest_len >= sizeof(formatted)) rest_len = sizeof(formatted) - 1 - w;
        memcpy(formatted + w, candidate + step, rest_len);
        formatted[w + rest_len] = '\0';
    } else {
        snprintf(formatted, sizeof(formatted), "%s", candidate);
    }

    for (size_t i = 0; i < *count; ++i) {
        if (strcmp(out[i], formatted) == 0) return;
    }
    snprintf(out[*count], SPELL_MAX_WORD_BYTES, "%s", formatted);
    *count += 1;
}

static size_t decode_to_cps(const char *s, size_t len, uint32_t *cps, size_t max_cps)
{
    size_t i = 0, n = 0;
    while (i < len && n < max_cps) {
        uint32_t cp = 0;
        size_t step = utf8_decode(s + i, len - i, &cp);
        if (step == 0) break;
        cps[n++] = cp_tolower(cp);
        i += step;
    }
    return n;
}

static int damerau_levenshtein_2(const uint32_t *a, size_t na, const uint32_t *b, size_t nb)
{
    if (na > 32 || nb > 32) return 99;
    int diff = (int)na - (int)nb;
    if (diff < -2 || diff > 2) return 99;

    int dp[34][34];
    for (size_t i = 0; i <= na; ++i) dp[i][0] = (int)i;
    for (size_t j = 0; j <= nb; ++j) dp[0][j] = (int)j;

    for (size_t i = 1; i <= na; ++i) {
        int row_min = 99;
        for (size_t j = 1; j <= nb; ++j) {
            int cost = (a[i - 1] == b[j - 1]) ? 0 : 1;
            int v = dp[i - 1][j] + 1;
            int ins = dp[i][j - 1] + 1;
            int sub = dp[i - 1][j - 1] + cost;
            if (ins < v) v = ins;
            if (sub < v) v = sub;
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) {
                int trans = dp[i - 2][j - 2] + cost;
                if (trans < v) v = trans;
            }
            dp[i][j] = v;
            if (v < row_min) row_min = v;
        }
        if (row_min > 2) return 99; // Early exit
    }
    return dp[na][nb];
}

static void suggest_from_dict_edit2(
    const Spell_Dict *d,
    const uint32_t *target_cps,
    size_t target_len,
    bool cap_first,
    char out[SPELL_MAX_SUGGESTIONS][SPELL_MAX_WORD_BYTES],
    size_t *count)
{
    if (!d->loaded || *count >= SPELL_MAX_SUGGESTIONS || target_len < 3) return;

    uint32_t first_cp = target_cps[0];
    uint32_t word_cps[36];

    for (size_t i = 0; i < d->blob_len - 1 && *count < SPELL_MAX_SUGGESTIONS; ) {
        while (i < d->blob_len - 1 && d->blob[i] == '\0') i++;
        if (i >= d->blob_len - 1) break;
        const char *w = d->blob + i;
        size_t wbytes = strlen(w);
        i += wbytes;

        // Fast pre-filter on first codepoint & byte length
        uint32_t w0 = 0;
        utf8_decode(w, wbytes, &w0);
        if (w0 != first_cp) continue;
        if (wbytes + 4 < target_len || wbytes > target_len * 2 + 4) continue;

        size_t wlen = decode_to_cps(w, wbytes, word_cps, 34);
        if (damerau_levenshtein_2(target_cps, target_len, word_cps, wlen) <= 2) {
            add_suggestion(out, count, w, cap_first);
        }
    }
}

static const uint32_t *accent_variants_for(uint32_t cp, size_t *out_n)
{
    static const uint32_t va[] = { 0xE1, 0xE0, 0xE2, 0xE3 }; // á à â ã
    static const uint32_t ve[] = { 0xE9, 0xEA };             // é ê
    static const uint32_t vi[] = { 0xED };                   // í
    static const uint32_t vo[] = { 0xF3, 0xF4, 0xF5 };       // ó ô õ
    static const uint32_t vu[] = { 0xFA, 0xFC };             // ú ü
    static const uint32_t vc[] = { 0xE7 };                   // ç

    switch (cp) {
    case 'a': *out_n = 4; return va;
    case 'e': *out_n = 2; return ve;
    case 'i': *out_n = 1; return vi;
    case 'o': *out_n = 3; return vo;
    case 'u': *out_n = 2; return vu;
    case 'c': *out_n = 1; return vc;
    default:  *out_n = 0; return NULL;
    }
}

size_t spell_suggest(const Spell_Checker *sc, const char *word, size_t len,
                     char out[SPELL_MAX_SUGGESTIONS][SPELL_MAX_WORD_BYTES])
{
    size_t count = 0;
    if (sc->mode == SPELL_MODE_OFF || len == 0 || len >= SPELL_MAX_WORD_BYTES) return 0;

    uint32_t first_raw = 0;
    utf8_decode(word, len, &first_raw);
    bool cap_first = cp_is_upper(first_raw);

    uint32_t cps[36];
    size_t n = decode_to_cps(word, len, cps, 32);
    if (n == 0) return 0;

    uint32_t tmp[36];
    char cand[SPELL_MAX_WORD_BYTES];
    const size_t alpha_n = sizeof(SPELL_ALPHABET) / sizeof(SPELL_ALPHABET[0]);

    // 0a. Single-diacritic accenting (nao->não, codigo->código, voce->você)
    for (size_t i = 0; i < n && count < SPELL_MAX_SUGGESTIONS; ++i) {
        size_t vn = 0;
        const uint32_t *vars = accent_variants_for(cps[i], &vn);
        if (!vars) continue;
        memcpy(tmp, cps, n * sizeof(uint32_t));
        for (size_t v = 0; v < vn && count < SPELL_MAX_SUGGESTIONS; ++v) {
            tmp[i] = vars[v];
            size_t clen = encode_cps(tmp, n, cand, sizeof(cand));
            if (spell_check_lower(sc, cand, clen)) {
                add_suggestion(out, &count, cand, cap_first);
            }
        }
    }

    // 0b. Double-diacritic accenting (coracao->coração, funcao->função, programacao->programação)
    for (size_t i = 0; i < n && count < SPELL_MAX_SUGGESTIONS; ++i) {
        size_t vni = 0;
        const uint32_t *vi = accent_variants_for(cps[i], &vni);
        if (!vi) continue;
        for (size_t j = i + 1; j < n && count < SPELL_MAX_SUGGESTIONS; ++j) {
            size_t vnj = 0;
            const uint32_t *vj = accent_variants_for(cps[j], &vnj);
            if (!vj) continue;
            memcpy(tmp, cps, n * sizeof(uint32_t));
            for (size_t a = 0; a < vni && count < SPELL_MAX_SUGGESTIONS; ++a) {
                tmp[i] = vi[a];
                for (size_t b = 0; b < vnj && count < SPELL_MAX_SUGGESTIONS; ++b) {
                    tmp[j] = vj[b];
                    size_t clen = encode_cps(tmp, n, cand, sizeof(cand));
                    if (spell_check_lower(sc, cand, clen)) {
                        add_suggestion(out, &count, cand, cap_first);
                    }
                }
            }
        }
    }

    // 1. Substitutions
    for (size_t i = 0; i < n && count < SPELL_MAX_SUGGESTIONS; ++i) {
        memcpy(tmp, cps, n * sizeof(uint32_t));
        for (size_t a = 0; a < alpha_n && count < SPELL_MAX_SUGGESTIONS; ++a) {
            if (SPELL_ALPHABET[a] == cps[i]) continue;
            tmp[i] = SPELL_ALPHABET[a];
            size_t clen = encode_cps(tmp, n, cand, sizeof(cand));
            if (spell_check_lower(sc, cand, clen)) {
                add_suggestion(out, &count, cand, cap_first);
            }
        }
    }

    // 2. Adjacent transpositions (teh -> the, fazeer)
    for (size_t i = 0; i + 1 < n && count < SPELL_MAX_SUGGESTIONS; ++i) {
        memcpy(tmp, cps, n * sizeof(uint32_t));
        uint32_t sw = tmp[i];
        tmp[i] = tmp[i + 1];
        tmp[i + 1] = sw;
        size_t clen = encode_cps(tmp, n, cand, sizeof(cand));
        if (spell_check_lower(sc, cand, clen)) {
            add_suggestion(out, &count, cand, cap_first);
        }
    }

    // 3. Single deletions (extra letter typed)
    if (n > 2) {
        for (size_t i = 0; i < n && count < SPELL_MAX_SUGGESTIONS; ++i) {
            memcpy(tmp, cps, i * sizeof(uint32_t));
            memcpy(tmp + i, cps + i + 1, (n - i - 1) * sizeof(uint32_t));
            size_t clen = encode_cps(tmp, n - 1, cand, sizeof(cand));
            if (spell_check_lower(sc, cand, clen)) {
                add_suggestion(out, &count, cand, cap_first);
            }
        }
    }

    // 4. Single insertions (missing letter)
    if (n < 32) {
        for (size_t i = 0; i <= n && count < SPELL_MAX_SUGGESTIONS; ++i) {
            memcpy(tmp, cps, i * sizeof(uint32_t));
            memcpy(tmp + i + 1, cps + i, (n - i) * sizeof(uint32_t));
            for (size_t a = 0; a < alpha_n && count < SPELL_MAX_SUGGESTIONS; ++a) {
                tmp[i] = SPELL_ALPHABET[a];
                size_t clen = encode_cps(tmp, n + 1, cand, sizeof(cand));
                if (spell_check_lower(sc, cand, clen)) {
                    add_suggestion(out, &count, cand, cap_first);
                }
            }
        }
    }

    // 5. Fallback: 2-edit distance (catches e.g. progamacao -> programação)
    if (count < SPELL_MAX_SUGGESTIONS) {
        if (sc->mode == SPELL_MODE_PT_BR || sc->mode == SPELL_MODE_BOTH) {
            suggest_from_dict_edit2(&sc->pt_br, cps, n, cap_first, out, &count);
        }
        if (sc->mode == SPELL_MODE_EN_US || sc->mode == SPELL_MODE_BOTH) {
            suggest_from_dict_edit2(&sc->en_us, cps, n, cap_first, out, &count);
        }
    }

    return count;
}

// ============================================================================
// Document scanning & wavy underline rendering
// ============================================================================

static bool should_skip_word(const char *w, size_t len, bool is_plain_text)
{
    size_t i = 0, cp_count = 0, upper_count = 0;
    bool has_lower = false;
    bool has_internal_upper = false;

    while (i < len) {
        uint32_t cp = 0;
        size_t step = utf8_decode(w + i, len - i, &cp);
        if (step == 0) break;
        if (cp >= '0' && cp <= '9') return true;
        if (cp_is_upper(cp)) {
            upper_count++;
            if (cp_count > 0 && has_lower) has_internal_upper = true;
        } else if (cp_is_alpha(cp)) {
            has_lower = true;
        }
        cp_count++;
        i += step;
    }

    if (cp_count < 2) return true;
    if (upper_count == cp_count) return true; // ALL-CAPS acronym (TODO, SDL, HTTP)
    if (!is_plain_text && has_internal_upper) return true; // camelCase identifier in comments
    return false;
}

void spell_recheck_tokens(
    Spell_Checker *sc,
    const char *doc_data,
    size_t doc_len,
    const Token *tokens,
    size_t tokens_count,
    bool is_plain_text,
    Free_Glyph_Atlas *atlas)
{
    sc->spans.count = 0;
    sc->needs_recheck = false;

    if (sc->mode == SPELL_MODE_OFF || !doc_data || doc_len == 0) return;

    for (size_t t = 0; t < tokens_count; ++t) {
        const Token *tok = &tokens[t];
        if (!is_plain_text && tok->kind != TOKEN_COMMENT && tok->kind != TOKEN_STRING) {
            continue;
        }
        if (tok->text < doc_data || tok->text >= doc_data + doc_len) continue;
        size_t tok_offset = (size_t)(tok->text - doc_data);

        // Scan words inside this token
        size_t i = 0;
        while (i < tok->text_len) {
            uint32_t cp = 0;
            size_t step = utf8_decode(tok->text + i, tok->text_len - i, &cp);
            if (step == 0) break;

            if (!cp_is_alpha(cp)) {
                // Skip escape sequences like \n, \t inside strings
                if (cp == '\\' && i + 1 < tok->text_len) {
                    i += 2;
                } else {
                    i += step;
                }
                continue;
            }

            size_t wstart = i;
            bool touched_code_punct = (wstart > 0 && (tok->text[wstart - 1] == '_' ||
                                                      tok->text[wstart - 1] == '/' ||
                                                      tok->text[wstart - 1] == '.' ||
                                                      tok->text[wstart - 1] == '@' ||
                                                      tok->text[wstart - 1] == '%'));
            while (i < tok->text_len) {
                uint32_t c2 = 0;
                size_t s2 = utf8_decode(tok->text + i, tok->text_len - i, &c2);
                if (s2 == 0) break;
                if (cp_is_alpha(c2)) {
                    i += s2;
                } else if (c2 == '-' && i + 1 < tok->text_len) {
                    uint32_t c3 = 0;
                    utf8_decode(tok->text + i + 1, tok->text_len - i - 1, &c3);
                    if (cp_is_alpha(c3)) {
                        i += 1;
                    } else {
                        break;
                    }
                } else {
                    break;
                }
            }
            size_t wend = i;
            size_t wlen = wend - wstart;

            // Skip snake_case / paths / URLs (e.g. foo_bar, http://...)
            if (wend < tok->text_len && (tok->text[wend] == '_' || tok->text[wend] == '/' ||
                                         (tok->text[wend] == ':' && wend + 1 < tok->text_len && tok->text[wend + 1] == '/'))) {
                touched_code_punct = true;
            }
            if (!is_plain_text && touched_code_punct) continue;
            if (should_skip_word(tok->text + wstart, wlen, is_plain_text)) continue;

            if (!spell_check_word(sc, tok->text + wstart, wlen)) {
                Vec2f p_start = tok->position;
                if (atlas && wstart > 0) {
                    free_glyph_atlas_measure_line_sized(atlas, tok->text, wstart, &p_start);
                }
                Vec2f p_end = p_start;
                if (atlas) {
                    free_glyph_atlas_measure_line_sized(atlas, tok->text + wstart, wlen, &p_end);
                }

                Spell_Span span = {0};
                span.begin = tok_offset + wstart;
                span.end   = tok_offset + wend;
                span.pos   = p_start;
                span.width = p_end.x - p_start.x;
                da_append(&sc->spans, span);
            }
        }
    }
}

const Spell_Span *spell_span_at(const Spell_Checker *sc, size_t cursor)
{
    for (size_t i = 0; i < sc->spans.count; ++i) {
        if (cursor >= sc->spans.items[i].begin && cursor <= sc->spans.items[i].end) {
            return &sc->spans.items[i];
        }
    }
    return NULL;
}

const Spell_Span *spell_next_span(const Spell_Checker *sc, size_t cursor)
{
    if (sc->spans.count == 0) return NULL;
    for (size_t i = 0; i < sc->spans.count; ++i) {
        if (sc->spans.items[i].begin > cursor) {
            return &sc->spans.items[i];
        }
    }
    return &sc->spans.items[0]; // Wrap around
}

void spell_render_underlines(
    const Spell_Checker *sc,
    Simple_Renderer *sr,
    float view_min_y,
    float view_max_y)
{
    if (sc->mode == SPELL_MODE_OFF || sc->spans.count == 0) return;

    simple_renderer_set_shader(sr, SHADER_FOR_COLOR);
    Vec4f red = hex_to_vec4f(0xFF4B4BE8);
    const float wave_step = 10.0f;
    const float thickness = 4.0f;
    const float amp = 2.5f;

    for (size_t i = 0; i < sc->spans.count; ++i) {
        const Spell_Span *sp = &sc->spans.items[i];
        if (sp->pos.y > view_max_y) continue;
        if (sp->pos.y < view_min_y) break;
        if (sp->width <= 0.0f) continue;

        float base_y = sp->pos.y - 10.0f;
        float x = sp->pos.x;
        float end_x = sp->pos.x + sp->width;
        int phase = 0;
        while (x < end_x) {
            float seg_w = (x + wave_step <= end_x) ? wave_step : (end_x - x);
            float y = base_y + ((phase & 1) ? amp : -amp);
            simple_renderer_solid_rect(sr, vec2f(x, y), vec2f(seg_w, thickness), red);
            x += wave_step;
            phase += 1;
        }
    }

    simple_renderer_flush(sr);
}

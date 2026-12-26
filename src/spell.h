#ifndef SPELL_H_
#define SPELL_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "./common.h"
#include "./la.h"
#include "./free_glyph.h"
#include "./simple_renderer.h"
#include "./lexer.h"

typedef enum {
    SPELL_MODE_OFF = 0,
    SPELL_MODE_PT_BR,
    SPELL_MODE_EN_US,
    SPELL_MODE_BOTH,
    SPELL_MODE_COUNT,
} Spell_Mode;

#define SPELL_MAX_SUGGESTIONS 5
#define SPELL_MAX_WORD_BYTES  64

typedef struct {
    size_t begin; // byte offset in editor->data
    size_t end;   // exclusive byte offset in editor->data
    Vec2f pos;    // world-space top/baseline position of the word
    float width;  // world-space pixel width of the word
} Spell_Span;

typedef struct {
    Spell_Span *items;
    size_t count;
    size_t capacity;
} Spell_Spans;

typedef struct {
    char *blob;
    size_t blob_len;
    uint32_t *slots;     // 0 = empty, otherwise (offset + 1) into blob
    size_t slots_cap;    // power of 2
    size_t word_count;
    bool loaded;
} Spell_Dict;

typedef struct {
    char **items;
    size_t count;
    size_t capacity;
} Spell_Word_List;

typedef struct {
    Spell_Mode mode;
    Spell_Dict pt_br;
    Spell_Dict en_us;
    Spell_Word_List user_words;
    Spell_Word_List ignored_words;
    bool user_dict_loaded;

    Spell_Spans spans;
    bool needs_recheck;
    uint32_t dirty_since_ms;
} Spell_Checker;

void spell_init(Spell_Checker *sc);
void spell_free(Spell_Checker *sc);

bool spell_parse_mode(const char *str, Spell_Mode *out_mode);
const char *spell_mode_name(Spell_Mode mode);
void spell_set_mode(Spell_Checker *sc, Spell_Mode mode);
void spell_cycle_mode(Spell_Checker *sc);
bool spell_is_active(const Spell_Checker *sc);

// Check whether a UTF-8 word is valid in the active dictionary/dictionaries
bool spell_check_word(const Spell_Checker *sc, const char *word, size_t len);

// Add word to personal dictionary (persisted) or ignore for current session
void spell_add_user_word(Spell_Checker *sc, const char *word, size_t len);
void spell_ignore_word(Spell_Checker *sc, const char *word, size_t len);

// Generate up to SPELL_MAX_SUGGESTIONS UTF-8 suggestions for a misspelled word
size_t spell_suggest(const Spell_Checker *sc, const char *word, size_t len,
                     char out[SPELL_MAX_SUGGESTIONS][SPELL_MAX_WORD_BYTES]);

// Recompute misspelled spans across the given token stream
void spell_recheck_tokens(
    Spell_Checker *sc,
    const char *doc_data,
    size_t doc_len,
    const Token *tokens,
    size_t tokens_count,
    bool is_plain_text,
    Free_Glyph_Atlas *atlas);

// Find misspelled span covering `cursor` (or NULL if none)
const Spell_Span *spell_span_at(const Spell_Checker *sc, size_t cursor);

// Find next misspelled span after `cursor` (wraps around to first span)
const Spell_Span *spell_next_span(const Spell_Checker *sc, size_t cursor);

// Render red wavy underlines for visible misspelled spans
void spell_render_underlines(
    const Spell_Checker *sc,
    Simple_Renderer *sr,
    float view_min_y,
    float view_max_y);

#endif // SPELL_H_

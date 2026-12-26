#ifndef EDITOR_H_
#define EDITOR_H_

#include <stdlib.h>
#include "common.h"
#include "free_glyph.h"
#include "simple_renderer.h"
#include "lexer.h"
#include "language.h"
#include "effects.h"
#include "spell.h"

#include <SDL2/SDL.h>

typedef struct {
    size_t begin;
    size_t end;
} Line;

typedef struct {
    Line *items;
    size_t count;
    size_t capacity;
} Lines;

typedef struct {
    Token *items;
    size_t count;
    size_t capacity;
} Tokens;

typedef enum {
    EDIT_INSERT,
    EDIT_DELETE,
} Edit_Kind;

// A single reversible change to the text buffer.
// Ops sharing the same `group` are undone/redone together (e.g. "replace selection").
typedef struct {
    Edit_Kind kind;
    size_t pos;
    String_Builder text;
    size_t cursor_before;
    size_t cursor_after;
    bool selection_before;
    size_t select_begin_before;
    Uint32 time;
    size_t group;
} Edit_Op;

typedef struct {
    Edit_Op *items;
    size_t count;
    size_t capacity;
} Edit_Ops;

typedef struct {
    Free_Glyph_Atlas *atlas;

    String_Builder data;
    Lines lines;
    Lines visual_lines;
    Tokens tokens;
    String_Builder file_path;

    bool word_wrap;
    size_t wrap_cols;

    const Language_Spec *lang;
    bool lang_override;

    bool searching;
    bool search_replace_mode;
    bool search_focus_replace;
    bool search_case_sensitive;
    String_Builder search;
    String_Builder replace;
    size_t search_matches_count;
    size_t search_current_match;

    bool selection;
    size_t select_begin;
    size_t cursor;

    Uint32 last_stroke;

    String_Builder clipboard;

    // Undo/redo history
    Edit_Ops undo;
    Edit_Ops redo;
    size_t action_id;
    bool undo_disabled; // e.g. while streaming code in Hacker Typer mode

    bool dirty;      // unsaved changes
    uint64_t edit_version; // incremented on every retokenize
    float scroll_y;  // manual vertical camera offset (mouse wheel), in world units
} Editor;

Errno editor_save_as(Editor *editor, const char *file_path);
Errno editor_save(Editor *editor);
Errno editor_load_from_file(Editor *editor, const char *file_path);
void editor_reset_for_stream(Editor *editor, const char *file_path);

void editor_backspace(Editor *editor);
void editor_delete(Editor *editor);
void editor_delete_word_left(Editor *e);
void editor_delete_word_right(Editor *e);
void editor_delete_selection(Editor *e);
void editor_insert_newline(Editor *e);
void editor_indent_lines(Editor *e, bool unindent);
void editor_insert_indent(Editor *e);
bool editor_selection_spans_lines(const Editor *e);

bool editor_has_selection(const Editor *e);
void editor_selection_range(const Editor *e, size_t *begin, size_t *end);
bool editor_collapse_selection(Editor *e, int direction);
void editor_select_all(Editor *e);
void editor_select_word_at(Editor *e, size_t pos);
void editor_select_line_at(Editor *e, size_t pos);
size_t editor_position_from_screen(const Editor *e, const Free_Glyph_Atlas *atlas,
                                   const Simple_Renderer *sr, float mouse_x, float mouse_y);

void editor_undo(Editor *e);
void editor_redo(Editor *e);
void editor_clear_history(Editor *e);
size_t editor_cursor_row(const Editor *e);

void editor_move_line_up(Editor *e);
void editor_move_line_down(Editor *e);
void editor_move_char_left(Editor *e);
void editor_move_char_right(Editor *e);
void editor_move_word_left(Editor *e);
void editor_move_word_right(Editor *e);

void editor_move_to_begin(Editor *e);
void editor_move_to_end(Editor *e);
void editor_move_to_line_begin(Editor *e);
void editor_move_to_line_end(Editor *e);

void editor_move_paragraph_up(Editor *e);
void editor_move_paragraph_down(Editor *e);

void editor_insert_char(Editor *e, char x);
void editor_insert_buf(Editor *e, char *buf, size_t buf_len);
void editor_set_language(Editor *e, const Language_Spec *lang, bool is_override);
void editor_set_word_wrap(Editor *e, bool enabled, size_t cols);
void editor_toggle_word_wrap(Editor *e);
void editor_retokenize(Editor *e);
Vec2f editor_cursor_world_pos(const Editor *editor, const Free_Glyph_Atlas *atlas);
void editor_render(SDL_Window *window, Free_Glyph_Atlas *atlas, Simple_Renderer *sr, Editor *editor, const Effects_System *fx, const Spell_Checker *spell);
void editor_update_selection(Editor *e, bool shift);
void editor_clipboard_copy(Editor *e);
void editor_clipboard_paste(Editor *e);
void editor_clipboard_cut(Editor *e);
void editor_start_search(Editor *e);
void editor_open_find(Editor *e, bool with_replace);
void editor_stop_search(Editor *e);
bool editor_search_matches_at(const Editor *e, size_t pos);
void editor_search_update_stats(Editor *e);
bool editor_find_next(Editor *e, bool forward);
bool editor_replace_current(Editor *e);
size_t editor_replace_all(Editor *e);

#endif // EDITOR_H_

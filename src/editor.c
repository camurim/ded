#include <assert.h>
#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <errno.h>
#include <string.h>
#include "./editor.h"
#include "./common.h"

#define EDITOR_UNDO_MERGE_MS 1000
#define EDITOR_UNDO_LIMIT    10000
#define EDITOR_INDENT_WIDTH  4

// ============================================================================
// Low-level buffer primitives (no undo, no retokenize)
// ============================================================================

static void editor_reserve(Editor *e, size_t extra)
{
    size_t needed = e->data.count + extra;
    if (needed <= e->data.capacity) return;
    size_t cap = e->data.capacity ? e->data.capacity : DA_INIT_CAP;
    while (cap < needed) cap *= 2;
    e->data.items = realloc(e->data.items, cap);
    assert(e->data.items != NULL && "Buy more RAM lol");
    e->data.capacity = cap;
}

static void raw_insert(Editor *e, size_t pos, const char *buf, size_t len)
{
    if (len == 0) return;
    if (pos > e->data.count) pos = e->data.count;
    editor_reserve(e, len);
    memmove(&e->data.items[pos + len], &e->data.items[pos], e->data.count - pos);
    memcpy(&e->data.items[pos], buf, len);
    e->data.count += len;
}

static void raw_delete(Editor *e, size_t pos, size_t len)
{
    if (pos >= e->data.count || len == 0) return;
    if (pos + len > e->data.count) len = e->data.count - pos;
    memmove(&e->data.items[pos], &e->data.items[pos + len], e->data.count - pos - len);
    e->data.count -= len;
}

static bool is_word_byte(char c)
{
    unsigned char u = (unsigned char)c;
    return isalnum(u) || u == '_' || u >= 0x80;
}

static bool is_blank(char c)
{
    return c == ' ' || c == '\t';
}

// ============================================================================
// Undo / redo history
// ============================================================================

static void edit_ops_clear(Edit_Ops *ops)
{
    for (size_t i = 0; i < ops->count; ++i) {
        free(ops->items[i].text.items);
    }
    ops->count = 0;
}

void editor_clear_history(Editor *e)
{
    edit_ops_clear(&e->undo);
    edit_ops_clear(&e->redo);
}

// Every user-facing mutating command starts a new action; all ops recorded
// during the same action are undone together.
static void editor_begin_action(Editor *e)
{
    e->action_id += 1;
}

static void editor_record(Editor *e, Edit_Kind kind, size_t pos, const char *text, size_t len,
                          size_t cursor_before, bool sel_before, size_t sel_begin_before,
                          bool allow_merge)
{
    e->dirty = true;
    if (e->undo_disabled || len == 0) return;

    edit_ops_clear(&e->redo);
    Uint32 now = SDL_GetTicks();

    // Merge continuous typing / continuous backspacing into one undo step
    if (allow_merge && e->undo.count > 0) {
        Edit_Op *top = &e->undo.items[e->undo.count - 1];
        bool recent = (now - top->time) <= EDITOR_UNDO_MERGE_MS;
        bool has_newline = memchr(text, '\n', len) != NULL;
        if (recent && top->kind == kind && !has_newline) {
            if (kind == EDIT_INSERT && pos == top->pos + top->text.count) {
                bool word_break = is_blank(text[0]) && top->text.count > 0 &&
                                  !is_blank(top->text.items[top->text.count - 1]);
                if (!word_break) {
                    sb_append_buf(&top->text, text, len);
                    top->cursor_after = e->cursor;
                    top->time = now;
                    return;
                }
            } else if (kind == EDIT_DELETE && pos + len == top->pos) {
                // Backspace: prepend deleted text
                String_Builder merged = {0};
                sb_append_buf(&merged, text, len);
                sb_append_buf(&merged, top->text.items, top->text.count);
                free(top->text.items);
                top->text = merged;
                top->pos = pos;
                top->cursor_after = e->cursor;
                top->time = now;
                return;
            } else if (kind == EDIT_DELETE && pos == top->pos) {
                // Delete key: append deleted text
                sb_append_buf(&top->text, text, len);
                top->cursor_after = e->cursor;
                top->time = now;
                return;
            }
        }
    }

    if (e->undo.count >= EDITOR_UNDO_LIMIT) {
        free(e->undo.items[0].text.items);
        memmove(&e->undo.items[0], &e->undo.items[1], (e->undo.count - 1) * sizeof(Edit_Op));
        e->undo.count -= 1;
    }

    Edit_Op op = {0};
    op.kind = kind;
    op.pos = pos;
    sb_append_buf(&op.text, text, len);
    op.cursor_before = cursor_before;
    op.cursor_after = e->cursor;
    op.selection_before = sel_before;
    op.select_begin_before = sel_begin_before;
    op.time = now;
    op.group = e->action_id;
    da_append(&e->undo, op);
}

static void editor_do_insert(Editor *e, size_t pos, const char *buf, size_t len, bool merge)
{
    if (len == 0) return;
    size_t cursor_before = e->cursor;
    bool sel_before = e->selection;
    size_t sel_begin_before = e->select_begin;

    raw_insert(e, pos, buf, len);
    e->cursor = pos + len;
    e->selection = false;
    editor_record(e, EDIT_INSERT, pos, buf, len, cursor_before, sel_before, sel_begin_before, merge);
}

static void editor_do_delete(Editor *e, size_t pos, size_t len, bool merge)
{
    if (pos >= e->data.count || len == 0) return;
    if (pos + len > e->data.count) len = e->data.count - pos;

    size_t cursor_before = e->cursor;
    bool sel_before = e->selection;
    size_t sel_begin_before = e->select_begin;

    String_Builder removed = {0};
    sb_append_buf(&removed, &e->data.items[pos], len);

    raw_delete(e, pos, len);
    e->cursor = pos;
    e->selection = false;
    editor_record(e, EDIT_DELETE, pos, removed.items, len, cursor_before, sel_before, sel_begin_before, merge);
    free(removed.items);
}

static void editor_set_top_cursor_after(Editor *e)
{
    if (!e->undo_disabled && e->undo.count > 0) {
        e->undo.items[e->undo.count - 1].cursor_after = e->cursor;
    }
}

void editor_undo(Editor *e)
{
    if (e->searching || e->undo.count == 0) return;

    size_t group = e->undo.items[e->undo.count - 1].group;
    while (e->undo.count > 0 && e->undo.items[e->undo.count - 1].group == group) {
        Edit_Op op = e->undo.items[--e->undo.count];
        if (op.kind == EDIT_INSERT) {
            raw_delete(e, op.pos, op.text.count);
        } else {
            raw_insert(e, op.pos, op.text.items, op.text.count);
        }
        e->cursor = op.cursor_before;
        e->selection = op.selection_before;
        e->select_begin = op.select_begin_before;
        da_append(&e->redo, op);
    }

    if (e->cursor > e->data.count) e->cursor = e->data.count;
    if (e->select_begin > e->data.count) e->select_begin = e->data.count;
    e->dirty = true;
    editor_retokenize(e);
}

void editor_redo(Editor *e)
{
    if (e->searching || e->redo.count == 0) return;

    size_t group = e->redo.items[e->redo.count - 1].group;
    while (e->redo.count > 0 && e->redo.items[e->redo.count - 1].group == group) {
        Edit_Op op = e->redo.items[--e->redo.count];
        if (op.kind == EDIT_INSERT) {
            raw_insert(e, op.pos, op.text.items, op.text.count);
        } else {
            raw_delete(e, op.pos, op.text.count);
        }
        e->cursor = op.cursor_after;
        e->selection = false;
        op.time = 0; // never merge new typing into a redone op
        da_append(&e->undo, op);
    }

    if (e->cursor > e->data.count) e->cursor = e->data.count;
    e->dirty = true;
    editor_retokenize(e);
}

// ============================================================================
// Selection helpers
// ============================================================================

bool editor_has_selection(const Editor *e)
{
    return e->selection && e->select_begin != e->cursor;
}

void editor_selection_range(const Editor *e, size_t *begin, size_t *end)
{
    size_t b = e->select_begin;
    size_t en = e->cursor;
    if (b > en) SWAP(size_t, b, en);
    if (en > e->data.count) en = e->data.count;
    if (b > en) b = en;
    *begin = b;
    *end = en;
}

// Deletes the selected text inside the current action. Returns true if something was deleted.
static bool editor_delete_selection_internal(Editor *e)
{
    if (!editor_has_selection(e)) {
        e->selection = false;
        return false;
    }
    size_t b, en;
    editor_selection_range(e, &b, &en);
    editor_do_delete(e, b, en - b, false);
    return true;
}

void editor_delete_selection(Editor *e)
{
    if (e->searching) return;
    editor_begin_action(e);
    if (editor_delete_selection_internal(e)) {
        editor_retokenize(e);
    }
}

bool editor_collapse_selection(Editor *e, int direction)
{
    if (!editor_has_selection(e)) return false;
    size_t b, en;
    editor_selection_range(e, &b, &en);
    e->cursor = (direction < 0) ? b : en;
    e->selection = false;
    return true;
}

void editor_select_all(Editor *e)
{
    editor_stop_search(e);
    e->selection = true;
    e->select_begin = 0;
    e->cursor = e->data.count;
}

void editor_select_word_at(Editor *e, size_t pos)
{
    if (pos > e->data.count) pos = e->data.count;
    size_t b = pos;
    size_t en = pos;

    if (pos < e->data.count && is_word_byte(e->data.items[pos])) {
        while (b > 0 && is_word_byte(e->data.items[b - 1])) b--;
        while (en < e->data.count && is_word_byte(e->data.items[en])) en++;
    } else if (pos < e->data.count && is_blank(e->data.items[pos])) {
        while (b > 0 && is_blank(e->data.items[b - 1])) b--;
        while (en < e->data.count && is_blank(e->data.items[en])) en++;
    } else if (pos < e->data.count && e->data.items[pos] != '\n') {
        en = utf8_next_offset(e->data.items, e->data.count, pos);
    } else if (pos > 0 && is_word_byte(e->data.items[pos - 1])) {
        // Clicked right after the end of a word (e.g. end of line)
        while (b > 0 && is_word_byte(e->data.items[b - 1])) b--;
    }

    e->select_begin = b;
    e->cursor = en;
    e->selection = (b != en);
}

void editor_select_line_at(Editor *e, size_t pos)
{
    size_t saved = e->cursor;
    e->cursor = pos;
    size_t row = editor_cursor_row(e);
    e->cursor = saved;

    Line line = e->lines.items[row];
    e->select_begin = line.begin;
    e->cursor = (line.end < e->data.count) ? line.end + 1 : line.end;
    e->selection = (e->select_begin != e->cursor);
}

bool editor_selection_spans_lines(const Editor *e)
{
    if (!editor_has_selection(e)) return false;
    size_t b, en;
    editor_selection_range(e, &b, &en);
    return memchr(&e->data.items[b], '\n', en - b) != NULL;
}

// ============================================================================
// Text editing commands
// ============================================================================

void editor_backspace(Editor *e)
{
    if (e->searching) {
        if (e->search.count > 0) {
            e->search.count = utf8_prev_offset(e->search.items, e->search.count);
        }
        return;
    }

    if (e->cursor > e->data.count) e->cursor = e->data.count;

    editor_begin_action(e);
    if (editor_delete_selection_internal(e)) {
        editor_retokenize(e);
        return;
    }
    if (e->cursor == 0) return;

    // Inside leading indentation made of spaces: remove back to the previous tab stop
    size_t row = editor_cursor_row(e);
    Line line = e->lines.items[row];
    size_t col = e->cursor - line.begin;
    bool only_spaces = col > 0;
    for (size_t i = line.begin; i < e->cursor; ++i) {
        if (e->data.items[i] != ' ') {
            only_spaces = false;
            break;
        }
    }

    size_t prev;
    if (only_spaces) {
        size_t n = col % EDITOR_INDENT_WIDTH;
        if (n == 0) n = EDITOR_INDENT_WIDTH;
        prev = e->cursor - n;
    } else {
        prev = utf8_prev_offset(e->data.items, e->cursor);
    }

    editor_do_delete(e, prev, e->cursor - prev, true);
    editor_retokenize(e);
}

void editor_delete(Editor *e)
{
    if (e->searching) return;

    editor_begin_action(e);
    if (editor_delete_selection_internal(e)) {
        editor_retokenize(e);
        return;
    }
    if (e->cursor >= e->data.count) return;

    size_t next = utf8_next_offset(e->data.items, e->data.count, e->cursor);
    editor_do_delete(e, e->cursor, next - e->cursor, true);
    editor_retokenize(e);
}

static size_t editor_word_left_pos(const Editor *e, size_t pos)
{
    while (pos > 0 && is_blank(e->data.items[pos - 1])) pos--;
    if (pos > 0 && is_word_byte(e->data.items[pos - 1])) {
        while (pos > 0 && is_word_byte(e->data.items[pos - 1])) pos--;
    } else if (pos > 0) {
        char c = e->data.items[pos - 1];
        if (c == '\n') return pos - 1;
        while (pos > 0 && !is_word_byte(e->data.items[pos - 1]) &&
               !is_blank(e->data.items[pos - 1]) && e->data.items[pos - 1] != '\n') {
            pos--;
        }
    }
    return pos;
}

static size_t editor_word_right_pos(const Editor *e, size_t pos)
{
    size_t n = e->data.count;
    while (pos < n && is_blank(e->data.items[pos])) pos++;
    if (pos < n && is_word_byte(e->data.items[pos])) {
        while (pos < n && is_word_byte(e->data.items[pos])) pos++;
    } else if (pos < n) {
        if (e->data.items[pos] == '\n') return pos + 1;
        while (pos < n && !is_word_byte(e->data.items[pos]) &&
               !is_blank(e->data.items[pos]) && e->data.items[pos] != '\n') {
            pos++;
        }
    }
    return pos;
}

void editor_delete_word_left(Editor *e)
{
    if (e->searching) {
        editor_backspace(e);
        return;
    }
    editor_begin_action(e);
    if (editor_delete_selection_internal(e)) {
        editor_retokenize(e);
        return;
    }
    size_t target = editor_word_left_pos(e, e->cursor);
    if (target < e->cursor) {
        editor_do_delete(e, target, e->cursor - target, false);
        editor_retokenize(e);
    }
}

void editor_delete_word_right(Editor *e)
{
    if (e->searching) return;
    editor_begin_action(e);
    if (editor_delete_selection_internal(e)) {
        editor_retokenize(e);
        return;
    }
    size_t target = editor_word_right_pos(e, e->cursor);
    if (target > e->cursor) {
        editor_do_delete(e, e->cursor, target - e->cursor, false);
        editor_retokenize(e);
    }
}

void editor_insert_char(Editor *e, char x)
{
    editor_insert_buf(e, &x, 1);
}

void editor_insert_buf(Editor *e, char *buf, size_t buf_len)
{
    if (buf_len == 0) return;

    if (e->searching) {
        sb_append_buf(&e->search, buf, buf_len);
        bool matched = false;
        for (size_t pos = e->cursor; pos < e->data.count; ++pos) {
            if (editor_search_matches_at(e, pos)) {
                e->cursor = pos;
                matched = true;
                break;
            }
        }
        if (!matched) e->search.count -= buf_len;
        return;
    }

    if (e->cursor > e->data.count) e->cursor = e->data.count;

    editor_begin_action(e);
    editor_delete_selection_internal(e); // typing replaces the selection
    editor_do_insert(e, e->cursor, buf, buf_len, true);
    editor_retokenize(e);
}

void editor_insert_newline(Editor *e)
{
    if (e->searching) return;
    if (e->cursor > e->data.count) e->cursor = e->data.count;

    editor_begin_action(e);
    editor_delete_selection_internal(e);

    size_t row = editor_cursor_row(e);
    Line line = e->lines.items[row];

    // Copy the current line's indentation
    size_t indent_end = line.begin;
    while (indent_end < e->cursor && is_blank(e->data.items[indent_end])) indent_end++;
    size_t indent_len = indent_end - line.begin;

    // Look at the last non-blank char before the cursor to decide on extra indentation
    size_t k = e->cursor;
    while (k > line.begin && is_blank(e->data.items[k - 1])) k--;
    char before = (k > line.begin) ? e->data.items[k - 1] : '\0';
    char after = (e->cursor < e->data.count) ? e->data.items[e->cursor] : '\0';

    bool is_python = e->lang && strcmp(e->lang->id, "python") == 0;
    bool opens_block = before == '{' || before == '[' || before == '(' || (is_python && before == ':');
    bool closes_pair = (before == '{' && after == '}') ||
                       (before == '[' && after == ']') ||
                       (before == '(' && after == ')');

    String_Builder buf = {0};
    sb_append_buf(&buf, "\n", 1);
    sb_append_buf(&buf, &e->data.items[line.begin], indent_len);
    if (opens_block) {
        for (size_t i = 0; i < EDITOR_INDENT_WIDTH; ++i) sb_append_buf(&buf, " ", 1);
    }
    size_t caret_offset = buf.count;
    if (closes_pair) {
        // `{|}` + Enter  ->  "{\n    |\n}"
        sb_append_buf(&buf, "\n", 1);
        sb_append_buf(&buf, &e->data.items[line.begin], indent_len);
    }

    size_t pos = e->cursor;
    editor_do_insert(e, pos, buf.items, buf.count, false);
    e->cursor = pos + caret_offset;
    editor_set_top_cursor_after(e);
    free(buf.items);

    editor_retokenize(e);
}

void editor_insert_indent(Editor *e)
{
    if (e->searching) return;
    editor_begin_action(e);
    editor_delete_selection_internal(e);

    size_t row = editor_cursor_row(e);
    size_t col = e->cursor - e->lines.items[row].begin;
    size_t n = EDITOR_INDENT_WIDTH - (col % EDITOR_INDENT_WIDTH);
    char spaces[EDITOR_INDENT_WIDTH] = {' ', ' ', ' ', ' '};
    editor_do_insert(e, e->cursor, spaces, n, false);
    editor_retokenize(e);
}

static size_t editor_row_of(const Editor *e, size_t pos)
{
    for (size_t row = 0; row < e->lines.count; ++row) {
        Line line = e->lines.items[row];
        if (line.begin <= pos && pos <= line.end) return row;
    }
    return e->lines.count - 1;
}

void editor_indent_lines(Editor *e, bool unindent)
{
    if (e->searching || e->lines.count == 0) return;

    bool had_selection = editor_has_selection(e);
    size_t sel_b = e->cursor, sel_e = e->cursor;
    if (had_selection) editor_selection_range(e, &sel_b, &sel_e);

    size_t r0 = editor_row_of(e, sel_b);
    size_t r1 = editor_row_of(e, sel_e);
    // A selection ending at column 0 does not include that last line
    if (had_selection && r1 > r0 && sel_e == e->lines.items[r1].begin) r1 -= 1;

    size_t rows = r1 - r0 + 1;
    size_t *deltas = calloc(rows, sizeof(size_t));
    assert(deltas != NULL);

    size_t region_begin = e->lines.items[r0].begin;
    size_t region_end = e->lines.items[r1].end;

    String_Builder out = {0};
    bool changed = false;
    for (size_t r = r0; r <= r1; ++r) {
        Line line = e->lines.items[r];
        const char *text = &e->data.items[line.begin];
        size_t len = line.end - line.begin;
        if (!unindent) {
            if (len > 0) {
                sb_append_buf(&out, "    ", EDITOR_INDENT_WIDTH);
                deltas[r - r0] = EDITOR_INDENT_WIDTH;
                changed = true;
            }
            sb_append_buf(&out, text, len);
        } else {
            size_t rem = 0;
            if (len > 0 && text[0] == '\t') {
                rem = 1;
            } else {
                while (rem < EDITOR_INDENT_WIDTH && rem < len && text[rem] == ' ') rem++;
            }
            deltas[r - r0] = rem;
            if (rem > 0) changed = true;
            sb_append_buf(&out, text + rem, len - rem);
        }
        if (r < r1) sb_append_buf(&out, "\n", 1);
    }

    if (changed) {
        size_t old_cursor = e->cursor;
        size_t old_anchor = e->select_begin;

        // Map an old position to its new position after (un)indenting
        #define MAP_POS(p, result) do {                                         \
            size_t _p = (p);                                                    \
            long _shift = 0;                                                    \
            for (size_t _r = r0; _r <= r1; ++_r) {                              \
                size_t _b = e->lines.items[_r].begin;                           \
                if (_b >= _p) break;                                            \
                size_t _d = deltas[_r - r0];                                    \
                if (!unindent) _shift += (long)_d;                              \
                else _shift -= (long)((_p - _b) < _d ? (_p - _b) : _d);         \
            }                                                                   \
            (result) = (size_t)((long)_p + _shift);                             \
        } while (0)

        size_t new_cursor, new_anchor;
        MAP_POS(old_cursor, new_cursor);
        MAP_POS(old_anchor, new_anchor);
        #undef MAP_POS

        editor_begin_action(e);
        editor_do_delete(e, region_begin, region_end - region_begin, false);
        editor_do_insert(e, region_begin, out.items, out.count, false);

        e->cursor = new_cursor;
        e->select_begin = new_anchor;
        e->selection = had_selection;
        editor_set_top_cursor_after(e);
        editor_retokenize(e);
    }

    free(out.items);
    free(deltas);
}

// TODO: make sure that you always have new line at the end of the file while saving
// https://pubs.opengroup.org/onlinepubs/9699919799/basedefs/V1_chap03.html#tag_03_206

Errno editor_save_as(Editor *e, const char *file_path)
{
    printf("Saving as %s...\n", file_path);
    Errno err = write_entire_file(file_path, e->data.items, e->data.count);
    if (err != 0) return err;
    e->file_path.count = 0;
    sb_append_cstr(&e->file_path, file_path);
    sb_append_null(&e->file_path);
    e->dirty = false;
    if (!e->lang_override) {
        const Language_Spec *detected = language_detect_from_path(file_path);
        if (detected != e->lang) {
            e->lang = detected;
            editor_retokenize(e);
        }
    }
    return 0;
}

Errno editor_save(Editor *e)
{
    assert(e->file_path.count > 0);
    printf("Saving as %s...\n", e->file_path.items);
    Errno err = write_entire_file(e->file_path.items, e->data.items, e->data.count);
    if (err == 0) e->dirty = false;
    return err;
}

Errno editor_load_from_file(Editor *e, const char *file_path)
{
    printf("Loading %s\n", file_path);

    e->data.count = 0;
    Errno err = read_entire_file(file_path, &e->data);
    if (err != 0) return err;

    e->cursor = 0;
    e->selection = false;
    e->scroll_y = 0.0f;
    e->dirty = false;
    editor_clear_history(e);

    if (!e->lang_override) {
        e->lang = language_detect_from_path(file_path);
    }

    editor_retokenize(e);

    e->file_path.count = 0;
    sb_append_cstr(&e->file_path, file_path);
    sb_append_null(&e->file_path);

    return 0;
}

void editor_reset_for_stream(Editor *e, const char *file_path)
{
    e->data.count = 0;
    e->cursor = 0;
    e->selection = false;
    e->searching = false;
    e->search.count = 0;
    e->scroll_y = 0.0f;
    e->dirty = false;
    editor_clear_history(e);

    if (!e->lang_override) {
        e->lang = language_detect_from_path(file_path);
    }

    e->file_path.count = 0;
    if (file_path && file_path[0] != '\0') {
        sb_append_cstr(&e->file_path, file_path);
        sb_append_null(&e->file_path);
    }

    editor_retokenize(e);
}

void editor_set_language(Editor *e, const Language_Spec *lang, bool is_override)
{
    e->lang = lang ? lang : language_plain();
    e->lang_override = is_override;
    editor_retokenize(e);
}

void editor_set_word_wrap(Editor *e, bool enabled, size_t cols)
{
    if (cols == 0) cols = e->wrap_cols > 0 ? e->wrap_cols : 80;
    if (cols < 20) cols = 20;
    if (cols > 240) cols = 240;
    e->word_wrap = enabled;
    e->wrap_cols = cols;
    editor_retokenize(e);
}

void editor_toggle_word_wrap(Editor *e)
{
    editor_set_word_wrap(e, !e->word_wrap, e->wrap_cols > 0 ? e->wrap_cols : 80);
}

static size_t editor_visual_row_of(const Editor *e, size_t pos)
{
    if (e->visual_lines.count == 0) return 0;
    for (size_t row = 0; row < e->visual_lines.count; ++row) {
        Line vl = e->visual_lines.items[row];
        bool is_hard_end = (row + 1 == e->visual_lines.count) ||
                           (vl.end < e->visual_lines.items[row + 1].begin);
        if (pos >= vl.begin && (pos < vl.end || (is_hard_end && pos == vl.end))) {
            return row;
        }
    }
    return e->visual_lines.count - 1;
}

size_t editor_cursor_row(const Editor *e)
{
    assert(e->lines.count > 0);
    return editor_row_of(e, e->cursor);
}

size_t editor_position_from_screen(const Editor *e, const Free_Glyph_Atlas *atlas,
                                   const Simple_Renderer *sr, float mouse_x, float mouse_y)
{
    if (e->visual_lines.count == 0) return 0;

    float scale = sr->camera_scale > 0.05f ? sr->camera_scale : 0.05f;
    // Inverse of camera_project() in shaders/simple.vert (window y grows downwards)
    float world_x = (mouse_x - sr->resolution.x * 0.5f) / scale + sr->camera_pos.x;
    float world_y = (sr->resolution.y * 0.5f - mouse_y) / scale + sr->camera_pos.y;

    float row_f = (1.0f - CURSOR_OFFSET) - world_y / (float)FREE_GLYPH_FONT_SIZE;
    long row = row_f < 0.0f ? 0 : (long)row_f;
    if (row >= (long)e->visual_lines.count) row = (long)e->visual_lines.count - 1;

    Line line = e->visual_lines.items[row];
    bool is_hard_end = ((size_t)row + 1 == e->visual_lines.count) ||
                       (line.end < e->visual_lines.items[row + 1].begin);
    size_t pos = line.begin;
    float x = 0.0f;
    while (pos < line.end) {
        size_t next = utf8_next_offset(e->data.items, line.end, pos);
        Vec2f adv = vec2fs(0.0f);
        free_glyph_atlas_measure_line_sized((Free_Glyph_Atlas *)atlas, &e->data.items[pos], next - pos, &adv);
        if (world_x < x + adv.x * 0.5f) break;
        if (!is_hard_end && next >= line.end) break;
        x += adv.x;
        pos = next;
    }
    return pos;
}

void editor_move_line_up(Editor *e)
{
    editor_stop_search(e);
    if (e->visual_lines.count == 0) return;

    size_t cursor_row = editor_visual_row_of(e, e->cursor);
    size_t cursor_col = e->cursor - e->visual_lines.items[cursor_row].begin;
    if (cursor_row > 0) {
        Line next_line = e->visual_lines.items[cursor_row - 1];
        bool is_hard_end = (next_line.end < e->visual_lines.items[cursor_row].begin);
        size_t next_line_size = next_line.end - next_line.begin;
        if (cursor_col > next_line_size) cursor_col = next_line_size;
        if (!is_hard_end && cursor_col == next_line_size && next_line_size > 0) {
            e->cursor = utf8_prev_offset(e->data.items, next_line.end);
        } else {
            e->cursor = next_line.begin + cursor_col;
        }
        while (e->cursor > next_line.begin && (((unsigned char)e->data.items[e->cursor]) & 0xC0) == 0x80) {
            e->cursor -= 1;
        }
    } else {
        e->cursor = e->visual_lines.items[0].begin;
    }
}

void editor_move_line_down(Editor *e)
{
    editor_stop_search(e);
    if (e->visual_lines.count == 0) return;

    size_t cursor_row = editor_visual_row_of(e, e->cursor);
    size_t cursor_col = e->cursor - e->visual_lines.items[cursor_row].begin;
    if (cursor_row + 1 < e->visual_lines.count) {
        Line next_line = e->visual_lines.items[cursor_row + 1];
        bool is_hard_end = (cursor_row + 2 == e->visual_lines.count) ||
                           (next_line.end < e->visual_lines.items[cursor_row + 2].begin);
        size_t next_line_size = next_line.end - next_line.begin;
        if (cursor_col > next_line_size) cursor_col = next_line_size;
        if (!is_hard_end && cursor_col == next_line_size && next_line_size > 0) {
            e->cursor = utf8_prev_offset(e->data.items, next_line.end);
        } else {
            e->cursor = next_line.begin + cursor_col;
        }
        while (e->cursor > next_line.begin && (((unsigned char)e->data.items[e->cursor]) & 0xC0) == 0x80) {
            e->cursor -= 1;
        }
    } else {
        e->cursor = e->visual_lines.items[cursor_row].end;
    }
}

void editor_move_char_left(Editor *e)
{
    editor_stop_search(e);
    if (e->cursor > 0) {
        e->cursor = utf8_prev_offset(e->data.items, e->cursor);
    }
}

void editor_move_char_right(Editor *e)
{
    editor_stop_search(e);
    if (e->cursor < e->data.count) {
        e->cursor = utf8_next_offset(e->data.items, e->data.count, e->cursor);
    }
}

void editor_move_word_left(Editor *e)
{
    editor_stop_search(e);
    e->cursor = editor_word_left_pos(e, e->cursor);
}

void editor_move_word_right(Editor *e)
{
    editor_stop_search(e);
    e->cursor = editor_word_right_pos(e, e->cursor);
}

void editor_retokenize(Editor *e)
{
    e->edit_version += 1;
    // 1. Logical lines
    {
        e->lines.count = 0;

        Line line;
        line.begin = 0;

        for (size_t i = 0; i < e->data.count; ++i) {
            if (e->data.items[i] == '\n') {
                line.end = i;
                da_append(&e->lines, line);
                line.begin = i + 1;
            }
        }

        line.end = e->data.count;
        da_append(&e->lines, line);
    }

    // 2. Visual lines (soft word wrap)
    {
        e->visual_lines.count = 0;
        size_t wrap_cols = e->wrap_cols > 0 ? e->wrap_cols : 80;

        if (!e->word_wrap) {
            for (size_t r = 0; r < e->lines.count; ++r) {
                da_append(&e->visual_lines, e->lines.items[r]);
            }
        } else {
            for (size_t r = 0; r < e->lines.count; ++r) {
                Line line = e->lines.items[r];
                if (line.begin == line.end) {
                    da_append(&e->visual_lines, line);
                    continue;
                }

                size_t seg_begin = line.begin;
                while (seg_begin < line.end) {
                    size_t pos = seg_begin;
                    size_t col = 0;
                    size_t last_break = 0;

                    while (pos < line.end && col < wrap_cols) {
                        char c = e->data.items[pos];
                        size_t next = utf8_next_offset(e->data.items, line.end, pos);
                        pos = next;
                        col += 1;
                        if (c == ' ' || c == '\t') {
                            last_break = pos;
                        }
                    }

                    if (pos >= line.end) {
                        Line vl = { .begin = seg_begin, .end = line.end };
                        da_append(&e->visual_lines, vl);
                        break;
                    }

                    size_t seg_end = (last_break > seg_begin) ? last_break : pos;
                    Line vl = { .begin = seg_begin, .end = seg_end };
                    da_append(&e->visual_lines, vl);
                    seg_begin = seg_end;
                }
            }
        }
    }

    // 3. Syntax Highlighting (projected onto visual_lines when word_wrap is active)
    {
        if (e->lang == NULL) {
            e->lang = language_plain();
        }
        e->tokens.count = 0;
        Lexer l = lexer_new(e->atlas, e->data.items, e->data.count, e->lang);

        if (!e->word_wrap) {
            Token t = lexer_next(&l);
            while (t.kind != TOKEN_END) {
                da_append(&e->tokens, t);
                t = lexer_next(&l);
            }
        } else {
            size_t vrow = 0;
            size_t vrow_measured_pos = 0;
            float  vrow_measured_x   = 0.0f;
            if (e->visual_lines.count > 0) {
                vrow_measured_pos = e->visual_lines.items[0].begin;
            }

            Token t = lexer_next(&l);
            while (t.kind != TOKEN_END) {
                size_t tok_begin = (size_t)(t.text - e->data.items);
                size_t tok_end   = tok_begin + t.text_len;
                size_t cur       = tok_begin;

                while (cur < tok_end && vrow < e->visual_lines.count) {
                    while (vrow + 1 < e->visual_lines.count && e->visual_lines.items[vrow].end <= cur) {
                        vrow += 1;
                        vrow_measured_pos = e->visual_lines.items[vrow].begin;
                        vrow_measured_x   = 0.0f;
                    }

                    Line vl = e->visual_lines.items[vrow];
                    if (cur < vl.begin) cur = vl.begin;
                    if (cur >= tok_end) break;

                    size_t piece_end = tok_end <= vl.end ? tok_end : vl.end;
                    if (piece_end <= cur) {
                        if (vrow + 1 < e->visual_lines.count) {
                            vrow += 1;
                            vrow_measured_pos = e->visual_lines.items[vrow].begin;
                            vrow_measured_x   = 0.0f;
                            continue;
                        }
                        break;
                    }

                    // Incrementally measure x from vl.begin to cur (O(N) across entire file)
                    if (e->atlas && cur > vrow_measured_pos) {
                        Vec2f adv = vec2f(vrow_measured_x, 0.0f);
                        free_glyph_atlas_measure_line_sized(
                            e->atlas,
                            e->data.items + vrow_measured_pos,
                            cur - vrow_measured_pos,
                            &adv);
                        vrow_measured_pos = cur;
                        vrow_measured_x   = adv.x;
                    }

                    Token piece = {
                        .kind     = t.kind,
                        .text     = e->data.items + cur,
                        .text_len = piece_end - cur,
                        .position = vec2f(vrow_measured_x, -(float)vrow * FREE_GLYPH_FONT_SIZE),
                    };
                    da_append(&e->tokens, piece);

                    cur = piece_end;
                }

                t = lexer_next(&l);
            }
        }
    }
}

bool editor_line_starts_with(Editor *e, size_t row, size_t col, const char *prefix)
{
    size_t prefix_len = strlen(prefix);
    if (prefix_len == 0) {
        return true;
    }
    Line line = e->lines.items[row];
    if (col + prefix_len - 1 >= line.end) {
        return false;
    }
    for (size_t i = 0; i < prefix_len; ++i) {
        if (prefix[i] != e->data.items[line.begin + col + i]) {
            return false;
        }
    }
    return true;
}

const char *editor_line_starts_with_one_of(Editor *e, size_t row, size_t col, const char **prefixes, size_t prefixes_count)
{
    for (size_t i = 0; i < prefixes_count; ++i) {
        if (editor_line_starts_with(e, row, col, prefixes[i])) {
            return prefixes[i];
        }
    }
    return NULL;
}

Vec2f editor_cursor_world_pos(const Editor *editor, const Free_Glyph_Atlas *atlas)
{
    Vec2f cursor_pos = vec2fs(0.0f);
    if (editor->visual_lines.count == 0) return cursor_pos;

    size_t cursor_row = editor_visual_row_of(editor, editor->cursor);
    Line line = editor->visual_lines.items[cursor_row];
    size_t cursor_col = editor->cursor - line.begin;
    cursor_pos.y = -((float)cursor_row + CURSOR_OFFSET) * FREE_GLYPH_FONT_SIZE;
    cursor_pos.x = free_glyph_atlas_cursor_pos(
                       atlas,
                       editor->data.items + line.begin, line.end - line.begin,
                       vec2f(0.0f, cursor_pos.y),
                       cursor_col
                   );
    return cursor_pos;
}

void editor_render(SDL_Window *window, Free_Glyph_Atlas *atlas, Simple_Renderer *sr, Editor *editor, const Effects_System *fx, const Spell_Checker *spell)
{
    int w, h;
    SDL_GetWindowSize(window, &w, &h);

    float max_line_len = 0.0f;

    sr->resolution = vec2f(w, h);
    sr->time = (float) SDL_GetTicks() / 1000.0f;

    // Visible vertical world-space bounds for viewport culling
    float safe_scale = sr->camera_scale > 0.05f ? sr->camera_scale : 0.05f;
    float half_view_h = (float)h / (2.0f * safe_scale);
    float view_margin = 2.0f * FREE_GLYPH_FONT_SIZE;
    float view_min_y = sr->camera_pos.y - half_view_h - view_margin;
    float view_max_y = sr->camera_pos.y + half_view_h + view_margin;

    Vec2f cursor_pos = editor_cursor_world_pos(editor, atlas);

    // Background effects pass (active line glow, cursor impact wave)
    if (fx) {
        fx_render_behind_text(fx, sr, cursor_pos, FREE_GLYPH_FONT_SIZE);
    }

    // Render selection
    {
        simple_renderer_set_shader(sr, SHADER_FOR_COLOR);
        if (editor->selection) {
            for (size_t row = 0; row < editor->visual_lines.count; ++row) {
                float row_y = -((float)row + CURSOR_OFFSET) * FREE_GLYPH_FONT_SIZE;
                if (row_y > view_max_y) continue;
                if (row_y < view_min_y) break;

                size_t select_begin_chr = editor->select_begin;
                size_t select_end_chr = editor->cursor;
                if (select_begin_chr > select_end_chr) {
                    SWAP(size_t, select_begin_chr, select_end_chr);
                }

                Line line_chr = editor->visual_lines.items[row];

                if (select_begin_chr < line_chr.begin) {
                    select_begin_chr = line_chr.begin;
                }

                if (select_end_chr > line_chr.end) {
                    select_end_chr = line_chr.end;
                }

                if (select_begin_chr < select_end_chr) {
                    Vec2f select_begin_scr = vec2f(0, row_y);
                    free_glyph_atlas_measure_line_sized(
                        atlas, editor->data.items + line_chr.begin, select_begin_chr - line_chr.begin,
                        &select_begin_scr);

                    Vec2f select_end_scr = select_begin_scr;
                    free_glyph_atlas_measure_line_sized(
                        atlas, editor->data.items + select_begin_chr, select_end_chr - select_begin_chr,
                        &select_end_scr);

                    Vec4f selection_color = vec4f(.25, .25, .25, 1);
                    simple_renderer_solid_rect(sr, select_begin_scr, vec2f(select_end_scr.x - select_begin_scr.x, FREE_GLYPH_FONT_SIZE), selection_color);
                }
            }
        }
        simple_renderer_flush(sr);
    }

    // Render search matches (all visible matches with viewport culling)
    {
        if (editor->searching && editor->search.count > 0) {
            simple_renderer_set_shader(sr, SHADER_FOR_COLOR);
            Vec4f match_color  = hex_to_vec4f(0x5A4818CC);
            Vec4f active_color = hex_to_vec4f(0x9E7818EE);

            size_t active_b = 0, active_e = 0;
            bool has_active = editor_has_selection(editor);
            if (has_active) editor_selection_range(editor, &active_b, &active_e);

            for (size_t row = 0; row < editor->visual_lines.count; ++row) {
                float row_y = -((float)row + CURSOR_OFFSET) * FREE_GLYPH_FONT_SIZE;
                if (row_y > view_max_y) continue;
                if (row_y < view_min_y) break;

                Line vl = editor->visual_lines.items[row];
                size_t pos = vl.begin;
                while (pos < vl.end && pos + editor->search.count <= editor->data.count) {
                    if (editor_search_matches_at(editor, pos)) {
                        size_t m_end = pos + editor->search.count;
                        size_t draw_end = m_end <= vl.end ? m_end : vl.end;

                        Vec2f p1 = vec2f(0.0f, row_y);
                        free_glyph_atlas_measure_line_sized(
                            atlas, editor->data.items + vl.begin, pos - vl.begin, &p1);
                        Vec2f p2 = p1;
                        free_glyph_atlas_measure_line_sized(
                            atlas, editor->data.items + pos, draw_end - pos, &p2);

                        bool is_active = has_active && pos == active_b && m_end == active_e;
                        simple_renderer_solid_rect(
                            sr, p1, vec2f(p2.x - p1.x, FREE_GLYPH_FONT_SIZE),
                            is_active ? active_color : match_color);
                        pos = m_end;
                    } else {
                        pos = utf8_next_offset(editor->data.items, vl.end, pos);
                    }
                }
            }
            simple_renderer_flush(sr);
        }
    }

    // Render text (with vertical viewport culling)
    {
        simple_renderer_set_shader(sr, SHADER_FOR_TEXT);
        for (size_t i = 0; i < editor->tokens.count; ++i) {
            Token token = editor->tokens.items[i];
            if (token.position.y > view_max_y) continue;
            if (token.position.y < view_min_y) break;

            Vec2f pos = token.position;
            Vec4f color = hex_to_vec4f(0xE4E4EFFF);
            switch (token.kind) {
            case TOKEN_PREPROC:
                color = hex_to_vec4f(0x95A99FFF);
                break;
            case TOKEN_KEYWORD:
            case TOKEN_TAG:
                color = hex_to_vec4f(0xFFDD33FF);
                break;
            case TOKEN_TYPE:
                color = hex_to_vec4f(0x96A6C8FF);
                break;
            case TOKEN_NUMBER:
                color = hex_to_vec4f(0x9E95C7FF);
                break;
            case TOKEN_COMMENT:
                color = hex_to_vec4f(0xCC8C3CFF);
                break;
            case TOKEN_STRING:
                color = hex_to_vec4f(0x73C936FF);
                break;
            default:
            {}
            }
            char fx_scratch[1024];
            const char *render_text = fx
                ? fx_transform_token_text(fx, token.text, token.text_len, token.position.y,
                                          view_max_y, view_min_y, fx_scratch, sizeof(fx_scratch))
                : token.text;
            free_glyph_atlas_render_line_sized(atlas, sr, render_text, token.text_len, &pos, color);
            if (max_line_len < pos.x) max_line_len = pos.x;
        }
        simple_renderer_flush(sr);
    }

    // Render red wavy underlines for misspelled words
    if (spell) {
        spell_render_underlines(spell, sr, view_min_y, view_max_y);
    }

    // Render cursor
    simple_renderer_set_shader(sr, SHADER_FOR_COLOR);
    {
        float CURSOR_WIDTH = 5.0f;
        Uint32 CURSOR_BLINK_THRESHOLD = 500;
        Uint32 CURSOR_BLINK_PERIOD = 1000;
        Uint32 t = SDL_GetTicks() - editor->last_stroke;

        sr->verticies_count = 0;
        if (t < CURSOR_BLINK_THRESHOLD || t/CURSOR_BLINK_PERIOD%2 != 0) {
            simple_renderer_solid_rect(
                sr,
                cursor_pos, vec2f(CURSOR_WIDTH, FREE_GLYPH_FONT_SIZE),
                vec4fs(1));
        }

        simple_renderer_flush(sr);
    }

    // Foreground effects pass (cursor sparks / particles)
    if (fx) {
        fx_render_over_text(fx, sr);
    }

    // Update camera
    {
        if (max_line_len < 1.0f) {
            max_line_len = 1.0f;
        }
        if (max_line_len > 1000.0f) {
            max_line_len = 1000.0f;
        }

        float target_scale = w/3/(max_line_len*0.75);

        Vec2f target = cursor_pos;
        float offset = 0.0f;

        if (target_scale > 3.0f) {
            target_scale = 3.0f;
        } else {
            offset = cursor_pos.x - w/3/sr->camera_scale;
            if (offset < 0.0f) offset = 0.0f;
            target = vec2f(w/3/sr->camera_scale + offset, cursor_pos.y);
        }
        target.y += editor->scroll_y;

        sr->camera_vel = vec2f_mul(
                             vec2f_sub(target, sr->camera_pos),
                             vec2fs(2.0f));
        sr->camera_scale_vel = (target_scale - sr->camera_scale) * 2.0f;

        sr->camera_pos = vec2f_add(sr->camera_pos, vec2f_mul(sr->camera_vel, vec2fs(DELTA_TIME)));
        sr->camera_scale = sr->camera_scale + sr->camera_scale_vel * DELTA_TIME;
    }
}

void editor_update_selection(Editor *e, bool shift)
{
    if (e->searching) return;
    if (shift) {
        if (!e->selection) {
            e->selection = true;
            e->select_begin = e->cursor;
        }
    } else {
        if (e->selection) {
            e->selection = false;
        }
    }
}

void editor_clipboard_copy(Editor *e)
{
    if (e->searching) return;

    size_t begin, end;
    if (editor_has_selection(e)) {
        editor_selection_range(e, &begin, &end);
    } else {
        // No selection: copy the whole current line (like most code editors)
        Line line = e->lines.items[editor_cursor_row(e)];
        begin = line.begin;
        end = (line.end < e->data.count) ? line.end + 1 : line.end;
    }

    e->clipboard.count = 0;
    sb_append_buf(&e->clipboard, &e->data.items[begin], end - begin);
    sb_append_null(&e->clipboard);

    if (SDL_SetClipboardText(e->clipboard.items) < 0) {
        fprintf(stderr, "ERROR: SDL ERROR: %s\n", SDL_GetError());
    }
}

void editor_clipboard_cut(Editor *e)
{
    if (e->searching) return;
    editor_clipboard_copy(e);

    editor_begin_action(e);
    if (!editor_delete_selection_internal(e)) {
        Line line = e->lines.items[editor_cursor_row(e)];
        size_t begin = line.begin;
        size_t end = (line.end < e->data.count) ? line.end + 1 : line.end;
        if (end == begin && begin > 0) begin -= 1; // last empty line: remove preceding newline
        editor_do_delete(e, begin, end - begin, false);
    }
    editor_retokenize(e);
}

void editor_clipboard_paste(Editor *e)
{
    char *text = SDL_GetClipboardText();
    if (text == NULL) return;

    // Normalize CRLF/CR line endings coming from other applications
    size_t w = 0;
    for (size_t r = 0; text[r] != '\0'; ++r) {
        if (text[r] == '\r') {
            if (text[r + 1] != '\n') text[w++] = '\n';
        } else {
            text[w++] = text[r];
        }
    }
    text[w] = '\0';

    if (w > 0) {
        editor_insert_buf(e, text, w);
    }
    SDL_free(text);
}

static uint32_t search_fold_cp(uint32_t cp, bool case_sensitive)
{
    if (case_sensitive) return cp;
    if (cp >= 'A' && cp <= 'Z') return cp + 32;
    if (cp >= 0xC0 && cp <= 0xDE && cp != 0xD7) return cp + 32;
    return cp;
}

bool editor_search_matches_at(const Editor *e, size_t pos)
{
    if (e->search.count == 0 || pos > e->data.count) return false;
    if (e->data.count - pos < e->search.count) return false;

    if (e->search_case_sensitive) {
        return memcmp(e->data.items + pos, e->search.items, e->search.count) == 0;
    }

    size_t si = 0;
    size_t di = pos;
    while (si < e->search.count && di < e->data.count) {
        uint32_t sc = 0, dc = 0;
        size_t ss = utf8_decode(e->search.items + si, e->search.count - si, &sc);
        size_t ds = utf8_decode(e->data.items + di, e->data.count - di, &dc);
        if (ss == 0 || ds == 0) return false;
        if (search_fold_cp(sc, false) != search_fold_cp(dc, false)) return false;
        si += ss;
        di += ds;
    }
    return si == e->search.count;
}

void editor_search_update_stats(Editor *e)
{
    e->search_matches_count = 0;
    e->search_current_match = 0;
    if (e->search.count == 0 || e->data.count < e->search.count) return;

    size_t active_b = e->cursor;
    if (editor_has_selection(e)) {
        size_t active_e = 0;
        editor_selection_range(e, &active_b, &active_e);
    }

    size_t pos = 0;
    while (pos + e->search.count <= e->data.count) {
        if (editor_search_matches_at(e, pos)) {
            e->search_matches_count += 1;
            if (pos == active_b && e->search_current_match == 0) {
                e->search_current_match = e->search_matches_count;
            }
            pos += e->search.count;
        } else {
            pos = utf8_next_offset(e->data.items, e->data.count, pos);
        }
    }
}

bool editor_find_next(Editor *e, bool forward)
{
    if (e->search.count == 0 || e->data.count < e->search.count) {
        editor_search_update_stats(e);
        return false;
    }

    size_t sel_b = e->cursor, sel_e = e->cursor;
    if (editor_has_selection(e)) {
        editor_selection_range(e, &sel_b, &sel_e);
    }

    size_t found = (size_t)-1;

    if (forward) {
        size_t start = (editor_has_selection(e) && editor_search_matches_at(e, sel_b))
            ? sel_e
            : e->cursor;
        for (size_t pos = start; pos + e->search.count <= e->data.count; ) {
            if (editor_search_matches_at(e, pos)) {
                found = pos;
                break;
            }
            pos = utf8_next_offset(e->data.items, e->data.count, pos);
        }
        if (found == (size_t)-1) {
            // Wrap around from start of file
            for (size_t pos = 0; pos < start && pos + e->search.count <= e->data.count; ) {
                if (editor_search_matches_at(e, pos)) {
                    found = pos;
                    break;
                }
                pos = utf8_next_offset(e->data.items, e->data.count, pos);
            }
        }
    } else {
        size_t limit = sel_b;
        size_t last_before = (size_t)-1;
        size_t last_overall = (size_t)-1;
        for (size_t pos = 0; pos + e->search.count <= e->data.count; ) {
            if (editor_search_matches_at(e, pos)) {
                if (pos < limit) last_before = pos;
                last_overall = pos;
                pos += e->search.count;
            } else {
                pos = utf8_next_offset(e->data.items, e->data.count, pos);
            }
        }
        found = (last_before != (size_t)-1) ? last_before : last_overall;
    }

    if (found != (size_t)-1) {
        e->select_begin = found;
        e->cursor = found + e->search.count;
        e->selection = true;
        e->scroll_y = 0.0f;
        editor_search_update_stats(e);
        return true;
    }

    editor_search_update_stats(e);
    return false;
}

bool editor_replace_current(Editor *e)
{
    if (e->search.count == 0) return false;

    size_t b = 0, en = 0;
    bool on_match = false;
    if (editor_has_selection(e)) {
        editor_selection_range(e, &b, &en);
        if (en - b == e->search.count && editor_search_matches_at(e, b)) {
            on_match = true;
        }
    }

    if (!on_match) {
        return editor_find_next(e, true);
    }

    editor_begin_action(e);
    editor_do_delete(e, b, en - b, false);
    if (e->replace.count > 0) {
        editor_do_insert(e, b, e->replace.items, e->replace.count, false);
    }
    editor_retokenize(e);

    // Jump to next remaining match (if any)
    editor_find_next(e, true);
    return true;
}

size_t editor_replace_all(Editor *e)
{
    if (e->search.count == 0 || e->data.count < e->search.count) return 0;

    size_t count = 0;
    size_t pos = 0;
    bool action_started = false;

    while (pos + e->search.count <= e->data.count) {
        if (editor_search_matches_at(e, pos)) {
            if (!action_started) {
                editor_begin_action(e);
                action_started = true;
            }
            editor_do_delete(e, pos, e->search.count, false);
            if (e->replace.count > 0) {
                editor_do_insert(e, pos, e->replace.items, e->replace.count, false);
            }
            pos += e->replace.count;
            count += 1;
        } else {
            pos = utf8_next_offset(e->data.items, e->data.count, pos);
        }
    }

    if (count > 0) {
        e->selection = false;
        editor_retokenize(e);
    }
    editor_search_update_stats(e);
    return count;
}

void editor_open_find(Editor *e, bool with_replace)
{
    bool was_searching = e->searching;
    e->searching = true;
    e->search_replace_mode = with_replace;
    e->search_focus_replace = (with_replace && was_searching && e->search.count > 0);

    if (!was_searching && editor_has_selection(e) && !editor_selection_spans_lines(e)) {
        size_t b, en;
        editor_selection_range(e, &b, &en);
        e->search.count = 0;
        sb_append_buf(&e->search, e->data.items + b, en - b);
    }

    editor_search_update_stats(e);
    if (e->search.count > 0 && e->search_current_match == 0) {
        editor_find_next(e, true);
    }
}

void editor_start_search(Editor *e)
{
    editor_open_find(e, false);
}

void editor_stop_search(Editor *e)
{
    e->searching = false;
    e->search_replace_mode = false;
    e->search_focus_replace = false;
}

void editor_move_to_begin(Editor *e)
{
    editor_stop_search(e);
    e->cursor = 0;
}

void editor_move_to_end(Editor *e)
{
    editor_stop_search(e);
    e->cursor = e->data.count;
}

void editor_move_to_line_begin(Editor *e)
{
    editor_stop_search(e);
    size_t row = editor_cursor_row(e);
    Line line = e->lines.items[row];
    // Smart Home: toggle between first non-blank character and column 0
    size_t first = line.begin;
    while (first < line.end && is_blank(e->data.items[first])) first++;
    e->cursor = (e->cursor == first) ? line.begin : first;
}

void editor_move_to_line_end(Editor *e)
{
    editor_stop_search(e);
    size_t row = editor_cursor_row(e);
    e->cursor = e->lines.items[row].end;
}

void editor_move_paragraph_up(Editor *e)
{
    editor_stop_search(e);
    size_t row = editor_cursor_row(e);
    while (row > 0 && e->lines.items[row].end - e->lines.items[row].begin <= 1) {
        row -= 1;
    }
    while (row > 0 && e->lines.items[row].end - e->lines.items[row].begin > 1) {
        row -= 1;
    }
    e->cursor = e->lines.items[row].begin;
}

void editor_move_paragraph_down(Editor *e)
{
    editor_stop_search(e);
    size_t row = editor_cursor_row(e);
    while (row + 1 < e->lines.count && e->lines.items[row].end - e->lines.items[row].begin <= 1) {
        row += 1;
    }
    while (row + 1 < e->lines.count && e->lines.items[row].end - e->lines.items[row].begin > 1) {
        row += 1;
    }
    e->cursor = e->lines.items[row].begin;
}

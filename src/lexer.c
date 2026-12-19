#include <assert.h>
#include <stdbool.h>
#include <ctype.h>
#include <string.h>
#include "common.h"
#include "lexer.h"

typedef struct {
    Token_Kind kind;
    const char *text;
} Literal_Token;

static const Literal_Token literal_tokens[] = {
    {.text = "(", .kind = TOKEN_OPEN_PAREN},
    {.text = ")", .kind = TOKEN_CLOSE_PAREN},
    {.text = "{", .kind = TOKEN_OPEN_CURLY},
    {.text = "}", .kind = TOKEN_CLOSE_CURLY},
    {.text = ";", .kind = TOKEN_SEMICOLON},
};
#define literal_tokens_count (sizeof(literal_tokens)/sizeof(literal_tokens[0]))

const char *token_kind_name(Token_Kind kind)
{
    switch (kind) {
    case TOKEN_END:         return "end of content";
    case TOKEN_INVALID:     return "invalid token";
    case TOKEN_PREPROC:     return "preprocessor directive";
    case TOKEN_SYMBOL:      return "symbol";
    case TOKEN_OPEN_PAREN:  return "open paren";
    case TOKEN_CLOSE_PAREN: return "close paren";
    case TOKEN_OPEN_CURLY:  return "open curly";
    case TOKEN_CLOSE_CURLY: return "close curly";
    case TOKEN_SEMICOLON:   return "semicolon";
    case TOKEN_KEYWORD:     return "keyword";
    case TOKEN_COMMENT:     return "comment";
    case TOKEN_STRING:      return "string";
    case TOKEN_TYPE:        return "type";
    case TOKEN_NUMBER:      return "number";
    case TOKEN_TAG:         return "tag";
    default:
        UNREACHABLE("token_kind_name");
    }
    return NULL;
}

Lexer lexer_new(Free_Glyph_Atlas *atlas, const char *content, size_t content_len, const Language_Spec *lang)
{
    Lexer l = {0};
    l.lang = lang ? lang : language_plain();
    l.atlas = atlas;
    l.content = content;
    l.content_len = content_len;
    return l;
}

static bool lexer_starts_with(const Lexer *l, const char *prefix)
{
    if (!prefix || prefix[0] == '\0') return false;
    size_t prefix_len = strlen(prefix);
    if (l->cursor + prefix_len > l->content_len) {
        return false;
    }
    return memcmp(&l->content[l->cursor], prefix, prefix_len) == 0;
}

static void lexer_chop_char(Lexer *l, size_t len)
{
    for (size_t i = 0; i < len && l->cursor < l->content_len; ++i) {
        unsigned char x = (unsigned char)l->content[l->cursor];
        if (x == '\n') {
            l->cursor += 1;
            l->line += 1;
            l->bol = l->cursor;
            l->x = 0;
        } else if ((x & 0xC0) == 0x80) {
            // UTF-8 continuation byte: width already accounted for on lead byte
            l->cursor += 1;
        } else {
            if (l->atlas) {
                uint32_t cp = 0;
                utf8_decode(&l->content[l->cursor], l->content_len - l->cursor, &cp);
                size_t glyph_index = (cp < GLYPH_METRICS_CAPACITY &&
                                      ((cp >= 32 && cp < 127) || (cp >= 160 && cp < 256)))
                    ? (size_t)cp
                    : (size_t)'?';
                Glyph_Metric metric = l->atlas->metrics[glyph_index];
                l->x += metric.ax;
            }
            l->cursor += 1;
        }
    }
}

static void lexer_trim_left(Lexer *l)
{
    while (l->cursor < l->content_len && isspace((unsigned char)l->content[l->cursor])) {
        lexer_chop_char(l, 1);
    }
}

static bool is_symbol_start(char x)
{
    unsigned char u = (unsigned char)x;
    return isalpha(u) || u == '_' || u >= 0x80;
}

static bool is_symbol(char x, bool allow_dash)
{
    unsigned char u = (unsigned char)x;
    return isalnum(u) || u == '_' || u >= 0x80 || (allow_dash && u == '-');
}

static bool is_number_char(char x)
{
    return isalnum((unsigned char)x) || x == '.' || x == '_';
}

static Token lex_block_comment_line(Lexer *l, Token token)
{
    const char *end_delim = l->lang->block_comment_end;
    size_t end_len = end_delim ? strlen(end_delim) : 0;

    token.kind = TOKEN_COMMENT;
    while (l->cursor < l->content_len && l->content[l->cursor] != '\n') {
        if (end_len > 0 && lexer_starts_with(l, end_delim)) {
            lexer_chop_char(l, end_len);
            l->in_block_comment = false;
            break;
        }
        lexer_chop_char(l, 1);
    }
    token.text_len = &l->content[l->cursor] - token.text;
    return token;
}

static Token lex_multiline_string_line(Lexer *l, Token token)
{
    char q = l->multiline_quote;
    token.kind = TOKEN_STRING;

    while (l->cursor < l->content_len && l->content[l->cursor] != '\n') {
        if (l->content[l->cursor] == '\\' && q != '`') {
            lexer_chop_char(l, 1);
            if (l->cursor < l->content_len && l->content[l->cursor] != '\n') {
                lexer_chop_char(l, 1);
            }
            continue;
        }
        if (l->multiline_triple) {
            if (l->cursor + 2 < l->content_len &&
                l->content[l->cursor] == q &&
                l->content[l->cursor + 1] == q &&
                l->content[l->cursor + 2] == q) {
                lexer_chop_char(l, 3);
                l->multiline_quote = 0;
                l->multiline_triple = false;
                break;
            }
        } else {
            if (l->content[l->cursor] == q) {
                lexer_chop_char(l, 1);
                l->multiline_quote = 0;
                break;
            }
        }
        lexer_chop_char(l, 1);
    }
    token.text_len = &l->content[l->cursor] - token.text;
    return token;
}

static Token lex_single_line_string(Lexer *l, Token token, char quote)
{
    token.kind = TOKEN_STRING;
    lexer_chop_char(l, 1); // opening quote
    while (l->cursor < l->content_len && l->content[l->cursor] != '\n') {
        char c = l->content[l->cursor];
        if (c == '\\') {
            lexer_chop_char(l, 1);
            if (l->cursor < l->content_len && l->content[l->cursor] != '\n') {
                lexer_chop_char(l, 1);
            }
            continue;
        }
        lexer_chop_char(l, 1);
        if (c == quote) {
            break;
        }
    }
    token.text_len = &l->content[l->cursor] - token.text;
    return token;
}

static bool next_non_space_is(const Lexer *l, char target)
{
    size_t i = l->cursor;
    while (i < l->content_len && (l->content[i] == ' ' || l->content[i] == '\t')) {
        i += 1;
    }
    return i < l->content_len && l->content[i] == target;
}

Token lexer_next(Lexer *l)
{
    lexer_trim_left(l);

    Token token = {
        .kind = TOKEN_END,
        .text = &l->content[l->cursor],
        .text_len = 0,
        .position = vec2f(l->x, -(float)l->line * FREE_GLYPH_FONT_SIZE),
    };

    if (l->cursor >= l->content_len) return token;

    const Language_Spec *lang = l->lang;
    const uint32_t flags = lang->flags;

    // Plain text fallback: emit one token per line for maximum speed
    if (flags & LANG_FLAG_PLAIN_TEXT) {
        token.kind = TOKEN_SYMBOL;
        while (l->cursor < l->content_len && l->content[l->cursor] != '\n') {
            lexer_chop_char(l, 1);
        }
        token.text_len = &l->content[l->cursor] - token.text;
        return token;
    }

    // Continue active multiline block comment
    if (l->in_block_comment) {
        return lex_block_comment_line(l, token);
    }

    // Continue active multiline string
    if (l->multiline_quote != 0) {
        return lex_multiline_string_line(l, token);
    }

    char cur = l->content[l->cursor];

    // Block comment start (e.g. /*, <!--)
    if (lang->block_comment_start && lexer_starts_with(l, lang->block_comment_start)) {
        size_t start_len = strlen(lang->block_comment_start);
        lexer_chop_char(l, start_len);
        l->in_block_comment = true;
        return lex_block_comment_line(l, token);
    }

    // Shell shebang (#!) on first line
    if ((flags & LANG_FLAG_SHELL_VARS) && l->line == 0 && lexer_starts_with(l, "#!")) {
        token.kind = TOKEN_PREPROC;
        while (l->cursor < l->content_len && l->content[l->cursor] != '\n') {
            lexer_chop_char(l, 1);
        }
        token.text_len = &l->content[l->cursor] - token.text;
        return token;
    }

    // Line comment (e.g. //, #, --)
    if (lang->line_comment && lexer_starts_with(l, lang->line_comment)) {
        token.kind = TOKEN_COMMENT;
        while (l->cursor < l->content_len && l->content[l->cursor] != '\n') {
            lexer_chop_char(l, 1);
        }
        token.text_len = &l->content[l->cursor] - token.text;
        return token;
    }

    // Triple-quoted multiline strings (Python """ or ''')
    if ((flags & LANG_FLAG_TRIPLE_QUOTES) && (cur == '"' || cur == '\'') &&
        l->cursor + 2 < l->content_len &&
        l->content[l->cursor + 1] == cur &&
        l->content[l->cursor + 2] == cur) {
        lexer_chop_char(l, 3);
        l->multiline_quote = cur;
        l->multiline_triple = true;
        return lex_multiline_string_line(l, token);
    }

    // Backtick multiline/raw strings (JS/TS, Go, Shell)
    if ((flags & LANG_FLAG_BACKTICK_STRINGS) && cur == '`') {
        lexer_chop_char(l, 1);
        l->multiline_quote = '`';
        l->multiline_triple = false;
        return lex_multiline_string_line(l, token);
    }

    // Double-quoted strings
    if ((flags & LANG_FLAG_DOUBLE_QUOTE_STR) && cur == '"') {
        token = lex_single_line_string(l, token, '"');
        if ((flags & LANG_FLAG_JSON_KEYS) && next_non_space_is(l, ':')) {
            token.kind = TOKEN_TYPE;
        }
        return token;
    }

    // Rust char literal vs lifetime ('a' vs 'a / 'static)
    if ((flags & LANG_FLAG_RUST_CHAR_OR_LIFE) && cur == '\'') {
        if (l->cursor + 2 < l->content_len && l->content[l->cursor + 1] != '\\' &&
            l->content[l->cursor + 1] != '\n' && l->content[l->cursor + 2] == '\'') {
            token.kind = TOKEN_STRING;
            lexer_chop_char(l, 3);
            token.text_len = 3;
            return token;
        }
        if (l->cursor + 3 < l->content_len && l->content[l->cursor + 1] == '\\' &&
            l->content[l->cursor + 2] != '\n' && l->content[l->cursor + 3] == '\'') {
            token.kind = TOKEN_STRING;
            lexer_chop_char(l, 4);
            token.text_len = 4;
            return token;
        }
        if (l->cursor + 1 < l->content_len && is_symbol_start(l->content[l->cursor + 1])) {
            token.kind = TOKEN_TYPE;
            lexer_chop_char(l, 1);
            while (l->cursor < l->content_len && is_symbol(l->content[l->cursor], false)) {
                lexer_chop_char(l, 1);
            }
            token.text_len = &l->content[l->cursor] - token.text;
            return token;
        }
    }

    // Single-quoted strings
    if ((flags & LANG_FLAG_SINGLE_QUOTE_STR) && cur == '\'') {
        return lex_single_line_string(l, token, '\'');
    }

    // Preprocessor / attribute directives starting with '#' (C/C++, Rust)
    if ((flags & LANG_FLAG_PREPROC_HASH) && cur == '#') {
        token.kind = TOKEN_PREPROC;
        while (l->cursor < l->content_len && l->content[l->cursor] != '\n') {
            lexer_chop_char(l, 1);
        }
        token.text_len = &l->content[l->cursor] - token.text;
        return token;
    }

    // Decorators / at-rules (@decorator, @media)
    if ((flags & LANG_FLAG_DECORATOR_AT) && cur == '@') {
        token.kind = TOKEN_PREPROC;
        lexer_chop_char(l, 1);
        while (l->cursor < l->content_len &&
               (is_symbol(l->content[l->cursor], true) || l->content[l->cursor] == '.')) {
            lexer_chop_char(l, 1);
        }
        token.text_len = &l->content[l->cursor] - token.text;
        return token;
    }

    // Shell variables ($VAR, ${VAR}, $1, $?)
    if ((flags & LANG_FLAG_SHELL_VARS) && cur == '$') {
        token.kind = TOKEN_TYPE;
        lexer_chop_char(l, 1);
        if (l->cursor < l->content_len && l->content[l->cursor] == '{') {
            lexer_chop_char(l, 1);
            while (l->cursor < l->content_len && l->content[l->cursor] != '}' && l->content[l->cursor] != '\n') {
                lexer_chop_char(l, 1);
            }
            if (l->cursor < l->content_len && l->content[l->cursor] == '}') {
                lexer_chop_char(l, 1);
            }
        } else if (l->cursor < l->content_len && is_symbol_start(l->content[l->cursor])) {
            while (l->cursor < l->content_len && is_symbol(l->content[l->cursor], false)) {
                lexer_chop_char(l, 1);
            }
        } else if (l->cursor < l->content_len && strchr("?#@*$!0123456789", l->content[l->cursor]) != NULL) {
            lexer_chop_char(l, 1);
        }
        token.text_len = &l->content[l->cursor] - token.text;
        return token;
    }

    // YAML document markers (--- or ...) at start of line
    if ((flags & LANG_FLAG_YAML_KEYS) && l->cursor == l->bol &&
        (lexer_starts_with(l, "---") || lexer_starts_with(l, "..."))) {
        token.kind = TOKEN_PREPROC;
        lexer_chop_char(l, 3);
        token.text_len = 3;
        return token;
    }

    // HTML tags (<tag, </tag, <!DOCTYPE ...>, />, >)
    if (flags & LANG_FLAG_HTML_TAGS) {
        if (lexer_starts_with(l, "<!")) {
            token.kind = TOKEN_PREPROC;
            while (l->cursor < l->content_len && l->content[l->cursor] != '>' && l->content[l->cursor] != '\n') {
                lexer_chop_char(l, 1);
            }
            if (l->cursor < l->content_len && l->content[l->cursor] == '>') {
                lexer_chop_char(l, 1);
            }
            token.text_len = &l->content[l->cursor] - token.text;
            return token;
        }
        if (cur == '<') {
            token.kind = TOKEN_TAG;
            lexer_chop_char(l, 1);
            if (l->cursor < l->content_len && l->content[l->cursor] == '/') {
                lexer_chop_char(l, 1);
            }
            while (l->cursor < l->content_len &&
                   (is_symbol(l->content[l->cursor], true) || l->content[l->cursor] == ':')) {
                lexer_chop_char(l, 1);
            }
            token.text_len = &l->content[l->cursor] - token.text;
            return token;
        }
        if (lexer_starts_with(l, "/>")) {
            token.kind = TOKEN_TAG;
            lexer_chop_char(l, 2);
            token.text_len = 2;
            return token;
        }
        if (cur == '>') {
            token.kind = TOKEN_TAG;
            lexer_chop_char(l, 1);
            token.text_len = 1;
            return token;
        }
    }

    // Numeric literals (0xFF, 3.14, 1_000, 1e-5)
    if (isdigit((unsigned char)cur)) {
        token.kind = TOKEN_NUMBER;
        while (l->cursor < l->content_len && is_number_char(l->content[l->cursor])) {
            lexer_chop_char(l, 1);
        }
        token.text_len = &l->content[l->cursor] - token.text;
        return token;
    }

    // Single-character punctuation literals
    for (size_t i = 0; i < literal_tokens_count; ++i) {
        if (lexer_starts_with(l, literal_tokens[i].text)) {
            size_t text_len = strlen(literal_tokens[i].text);
            token.kind = literal_tokens[i].kind;
            token.text_len = text_len;
            lexer_chop_char(l, text_len);
            return token;
        }
    }

    // Identifiers, keywords, types, YAML keys
    bool allow_dash = (flags & LANG_FLAG_ALLOW_DASH_IN_IDENT) != 0;
    if (is_symbol_start(cur)) {
        token.kind = TOKEN_SYMBOL;
        while (l->cursor < l->content_len && is_symbol(l->content[l->cursor], allow_dash)) {
            lexer_chop_char(l, 1);
        }
        token.text_len = &l->content[l->cursor] - token.text;

        if ((flags & LANG_FLAG_YAML_KEYS) && l->cursor < l->content_len && l->content[l->cursor] == ':') {
            if (l->cursor + 1 >= l->content_len || isspace((unsigned char)l->content[l->cursor + 1])) {
                token.kind = TOKEN_KEYWORD;
                return token;
            }
        }

        if (language_is_keyword(lang, token.text, token.text_len)) {
            token.kind = TOKEN_KEYWORD;
        } else if (language_is_type(lang, token.text, token.text_len)) {
            token.kind = TOKEN_TYPE;
        }

        return token;
    }

    lexer_chop_char(l, 1);
    token.kind = TOKEN_INVALID;
    token.text_len = 1;
    return token;
}

#ifndef LEXER_H_
#define LEXER_H_

#include <stdbool.h>
#include <stddef.h>
#include "./la.h"
#include "./free_glyph.h"
#include "./language.h"

typedef enum {
    TOKEN_END = 0,
    TOKEN_INVALID,
    TOKEN_PREPROC,
    TOKEN_SYMBOL,
    TOKEN_OPEN_PAREN,
    TOKEN_CLOSE_PAREN,
    TOKEN_OPEN_CURLY,
    TOKEN_CLOSE_CURLY,
    TOKEN_SEMICOLON,
    TOKEN_KEYWORD,
    TOKEN_COMMENT,
    TOKEN_STRING,
    TOKEN_TYPE,
    TOKEN_NUMBER,
    TOKEN_TAG,
} Token_Kind;

const char *token_kind_name(Token_Kind kind);

typedef struct {
    Token_Kind kind;
    const char *text;
    size_t text_len;
    Vec2f position;
} Token;

typedef struct {
    const Language_Spec *lang;
    Free_Glyph_Atlas *atlas;
    const char *content;
    size_t content_len;
    size_t cursor;
    size_t line;
    size_t bol;
    float x;

    bool in_block_comment;
    char multiline_quote;
    bool multiline_triple;
} Lexer;

Lexer lexer_new(Free_Glyph_Atlas *atlas, const char *content, size_t content_len, const Language_Spec *lang);
Token lexer_next(Lexer *l);

#endif // LEXER_H_

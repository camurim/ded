#ifndef LANGUAGE_H_
#define LANGUAGE_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    LANG_FLAG_NONE                = 0,
    LANG_FLAG_PLAIN_TEXT          = 1u << 0, // Disable code-specific lexing (plain text fallback)
    LANG_FLAG_CASE_INSENSITIVE    = 1u << 1, // Match keywords/types case-insensitively (e.g. SQL)
    LANG_FLAG_TRIPLE_QUOTES       = 1u << 2, // Support """...""" and '''...''' multiline strings (Python)
    LANG_FLAG_BACKTICK_STRINGS    = 1u << 3, // Support `...` multiline/raw strings (JS/TS, Go, Shell)
    LANG_FLAG_SINGLE_QUOTE_STR    = 1u << 4, // Support '...' strings
    LANG_FLAG_DOUBLE_QUOTE_STR    = 1u << 5, // Support "..." strings
    LANG_FLAG_RUST_CHAR_OR_LIFE   = 1u << 6, // Distinguish Rust 'a' char literals from 'a lifetimes
    LANG_FLAG_PREPROC_HASH        = 1u << 7, // Highlight #... directives (C/C++, Rust attributes)
    LANG_FLAG_DECORATOR_AT        = 1u << 8, // Highlight @identifier directives/decorators (Python, TS, CSS)
    LANG_FLAG_ALLOW_DASH_IN_IDENT = 1u << 9, // Allow '-' inside identifiers (CSS, YAML)
    LANG_FLAG_HTML_TAGS           = 1u << 10, // Highlight <tag>, </tag>, <!DOCTYPE>
    LANG_FLAG_JSON_KEYS           = 1u << 11, // Highlight "key": as property/type
    LANG_FLAG_YAML_KEYS           = 1u << 12, // Highlight key: as property/keyword and ---/... markers
    LANG_FLAG_SHELL_VARS          = 1u << 13, // Highlight $VAR, ${VAR}, #!... shebang
} Language_Flags;

typedef struct {
    const char *id;                  // Canonical short name (e.g. "python", "c", "rust")
    const char *display_name;        // Human-readable name (e.g. "Python", "C/C++")
    const char *const *aliases;      // Alternative names accepted by --lang
    size_t aliases_count;
    const char *const *extensions;   // File extensions without leading dot (e.g. "py", "rs")
    size_t extensions_count;

    const char *line_comment;        // e.g. "//", "#", "--" (NULL if none)
    const char *block_comment_start; // e.g. "/*", "<!--" (NULL if none)
    const char *block_comment_end;   // e.g. "*/", "-->" (NULL if none)

    const char *const *keywords;
    size_t keywords_count;
    const char *const *types;
    size_t types_count;

    uint32_t flags;
} Language_Spec;

const Language_Spec *language_plain(void);
const Language_Spec *language_find_by_name(const char *name);
const Language_Spec *language_detect_from_path(const char *file_path);
const Language_Spec *language_get_by_index(size_t index);
size_t language_count(void);

bool language_is_keyword(const Language_Spec *lang, const char *text, size_t len);
bool language_is_type(const Language_Spec *lang, const char *text, size_t len);

#endif // LANGUAGE_H_

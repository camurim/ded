#include <ctype.h>
#include <string.h>
#include "./language.h"

#define ARRAY_LEN(xs) (sizeof(xs) / sizeof((xs)[0]))

// ============================================================================
// Plain Text (Fallback)
// ============================================================================
static const char *const plain_aliases[] = {"txt", "text", "none"};
static const char *const plain_exts[]    = {"txt", "text", "log"};

static const Language_Spec lang_plain = {
    .id = "plain",
    .display_name = "Plain Text",
    .aliases = plain_aliases,
    .aliases_count = ARRAY_LEN(plain_aliases),
    .extensions = plain_exts,
    .extensions_count = ARRAY_LEN(plain_exts),
    .flags = LANG_FLAG_PLAIN_TEXT,
};

// ============================================================================
// C / C++
// ============================================================================
static const char *const c_aliases[] = {"c++", "cpp", "cxx", "cc", "h", "hpp"};
static const char *const c_exts[]    = {"c", "h", "cpp", "cc", "cxx", "hpp", "hh", "hxx"};
static const char *const c_keywords[] = {
    "alignas", "alignof", "and", "and_eq", "asm", "auto", "bitand", "bitor",
    "break", "case", "catch", "class", "co_await", "co_return", "co_yield",
    "compl", "concept", "const", "const_cast", "consteval", "constexpr",
    "constinit", "continue", "decltype", "default", "delete", "do",
    "dynamic_cast", "else", "enum", "explicit", "export", "extern", "for",
    "friend", "goto", "if", "inline", "mutable", "namespace", "new",
    "noexcept", "not", "not_eq", "operator", "or", "or_eq", "private",
    "protected", "public", "register", "reinterpret_cast", "requires",
    "return", "sizeof", "static", "static_assert", "static_cast", "struct",
    "switch", "template", "this", "thread_local", "throw", "try", "typedef",
    "typeid", "typename", "union", "using", "virtual", "volatile", "while",
    "xor", "xor_eq",
};
static const char *const c_types[] = {
    "bool", "char", "char8_t", "char16_t", "char32_t", "double", "float",
    "int", "long", "short", "signed", "unsigned", "void", "wchar_t",
    "size_t", "ssize_t", "ptrdiff_t", "intptr_t", "uintptr_t",
    "int8_t", "int16_t", "int32_t", "int64_t",
    "uint8_t", "uint16_t", "uint32_t", "uint64_t",
    "FILE", "NULL", "nullptr", "true", "false",
};

static const Language_Spec lang_c = {
    .id = "c",
    .display_name = "C/C++",
    .aliases = c_aliases,
    .aliases_count = ARRAY_LEN(c_aliases),
    .extensions = c_exts,
    .extensions_count = ARRAY_LEN(c_exts),
    .line_comment = "//",
    .block_comment_start = "/*",
    .block_comment_end = "*/",
    .keywords = c_keywords,
    .keywords_count = ARRAY_LEN(c_keywords),
    .types = c_types,
    .types_count = ARRAY_LEN(c_types),
    .flags = LANG_FLAG_DOUBLE_QUOTE_STR | LANG_FLAG_SINGLE_QUOTE_STR | LANG_FLAG_PREPROC_HASH,
};

// ============================================================================
// Python
// ============================================================================
static const char *const py_aliases[] = {"py", "python3"};
static const char *const py_exts[]    = {"py", "pyw", "pyi"};
static const char *const py_keywords[] = {
    "and", "as", "assert", "async", "await", "break", "case", "class",
    "continue", "def", "del", "elif", "else", "except", "finally", "for",
    "from", "global", "if", "import", "in", "is", "lambda", "match",
    "nonlocal", "not", "or", "pass", "raise", "return", "try", "while",
    "with", "yield",
};
static const char *const py_types[] = {
    "bool", "bytearray", "bytes", "complex", "dict", "float", "frozenset",
    "int", "list", "object", "range", "set", "str", "tuple", "type",
    "None", "True", "False", "self", "cls", "Exception", "ValueError",
    "TypeError", "KeyError", "RuntimeError",
};

static const Language_Spec lang_python = {
    .id = "python",
    .display_name = "Python",
    .aliases = py_aliases,
    .aliases_count = ARRAY_LEN(py_aliases),
    .extensions = py_exts,
    .extensions_count = ARRAY_LEN(py_exts),
    .line_comment = "#",
    .keywords = py_keywords,
    .keywords_count = ARRAY_LEN(py_keywords),
    .types = py_types,
    .types_count = ARRAY_LEN(py_types),
    .flags = LANG_FLAG_DOUBLE_QUOTE_STR | LANG_FLAG_SINGLE_QUOTE_STR |
             LANG_FLAG_TRIPLE_QUOTES | LANG_FLAG_DECORATOR_AT,
};

// ============================================================================
// JavaScript / TypeScript
// ============================================================================
static const char *const js_aliases[] = {"js", "ts", "typescript", "jsx", "tsx"};
static const char *const js_exts[]    = {"js", "jsx", "mjs", "cjs", "ts", "tsx", "mts", "cts"};
static const char *const js_keywords[] = {
    "abstract", "as", "async", "await", "break", "case", "catch", "class",
    "const", "continue", "debugger", "declare", "default", "delete", "do",
    "else", "enum", "export", "extends", "finally", "for", "from", "function",
    "get", "if", "implements", "import", "in", "instanceof", "interface",
    "keyof", "let", "module", "namespace", "new", "of", "override", "package",
    "private", "protected", "public", "readonly", "return", "satisfies", "set",
    "static", "super", "switch", "this", "throw", "try", "type", "typeof",
    "var", "void", "while", "with", "yield",
};
static const char *const js_types[] = {
    "any", "bigint", "boolean", "never", "null", "number", "object", "string",
    "symbol", "undefined", "unknown", "true", "false", "NaN", "Infinity",
    "Array", "Date", "Error", "Map", "Promise", "Record", "RegExp", "Set",
    "Partial", "Required", "Readonly", "Pick", "Omit", "console", "window",
    "document", "globalThis",
};

static const Language_Spec lang_javascript = {
    .id = "javascript",
    .display_name = "JavaScript/TypeScript",
    .aliases = js_aliases,
    .aliases_count = ARRAY_LEN(js_aliases),
    .extensions = js_exts,
    .extensions_count = ARRAY_LEN(js_exts),
    .line_comment = "//",
    .block_comment_start = "/*",
    .block_comment_end = "*/",
    .keywords = js_keywords,
    .keywords_count = ARRAY_LEN(js_keywords),
    .types = js_types,
    .types_count = ARRAY_LEN(js_types),
    .flags = LANG_FLAG_DOUBLE_QUOTE_STR | LANG_FLAG_SINGLE_QUOTE_STR |
             LANG_FLAG_BACKTICK_STRINGS | LANG_FLAG_DECORATOR_AT,
};

// ============================================================================
// Rust
// ============================================================================
static const char *const rs_aliases[] = {"rs"};
static const char *const rs_exts[]    = {"rs"};
static const char *const rs_keywords[] = {
    "as", "async", "await", "break", "const", "continue", "crate", "dyn",
    "else", "enum", "extern", "fn", "for", "if", "impl", "in", "let", "loop",
    "match", "mod", "move", "mut", "pub", "ref", "return", "self", "Self",
    "static", "struct", "super", "trait", "type", "unsafe", "use", "where",
    "while",
};
static const char *const rs_types[] = {
    "bool", "char", "f32", "f64", "i8", "i16", "i32", "i64", "i128", "isize",
    "str", "u8", "u16", "u32", "u64", "u128", "usize",
    "Box", "Cow", "Err", "HashMap", "HashSet", "None", "Ok", "Option",
    "Path", "PathBuf", "Rc", "Arc", "Result", "Some", "String", "Vec",
    "true", "false",
};

static const Language_Spec lang_rust = {
    .id = "rust",
    .display_name = "Rust",
    .aliases = rs_aliases,
    .aliases_count = ARRAY_LEN(rs_aliases),
    .extensions = rs_exts,
    .extensions_count = ARRAY_LEN(rs_exts),
    .line_comment = "//",
    .block_comment_start = "/*",
    .block_comment_end = "*/",
    .keywords = rs_keywords,
    .keywords_count = ARRAY_LEN(rs_keywords),
    .types = rs_types,
    .types_count = ARRAY_LEN(rs_types),
    .flags = LANG_FLAG_DOUBLE_QUOTE_STR | LANG_FLAG_RUST_CHAR_OR_LIFE | LANG_FLAG_PREPROC_HASH,
};

// ============================================================================
// Go
// ============================================================================
static const char *const go_aliases[] = {"golang"};
static const char *const go_exts[]    = {"go"};
static const char *const go_keywords[] = {
    "break", "case", "chan", "const", "continue", "default", "defer", "else",
    "fallthrough", "for", "func", "go", "goto", "if", "import", "interface",
    "map", "package", "range", "return", "select", "struct", "switch", "type",
    "var",
};
static const char *const go_types[] = {
    "any", "bool", "byte", "comparable", "complex64", "complex128", "error",
    "float32", "float64", "int", "int8", "int16", "int32", "int64", "rune",
    "string", "uint", "uint8", "uint16", "uint32", "uint64", "uintptr",
    "true", "false", "nil", "iota", "append", "cap", "close", "copy",
    "delete", "len", "make", "new", "panic", "recover",
};

static const Language_Spec lang_go = {
    .id = "go",
    .display_name = "Go",
    .aliases = go_aliases,
    .aliases_count = ARRAY_LEN(go_aliases),
    .extensions = go_exts,
    .extensions_count = ARRAY_LEN(go_exts),
    .line_comment = "//",
    .block_comment_start = "/*",
    .block_comment_end = "*/",
    .keywords = go_keywords,
    .keywords_count = ARRAY_LEN(go_keywords),
    .types = go_types,
    .types_count = ARRAY_LEN(go_types),
    .flags = LANG_FLAG_DOUBLE_QUOTE_STR | LANG_FLAG_SINGLE_QUOTE_STR | LANG_FLAG_BACKTICK_STRINGS,
};

// ============================================================================
// HTML / XML / SVG
// ============================================================================
static const char *const html_aliases[] = {"htm", "xml", "svg"};
static const char *const html_exts[]    = {"html", "htm", "xml", "svg"};

static const Language_Spec lang_html = {
    .id = "html",
    .display_name = "HTML",
    .aliases = html_aliases,
    .aliases_count = ARRAY_LEN(html_aliases),
    .extensions = html_exts,
    .extensions_count = ARRAY_LEN(html_exts),
    .block_comment_start = "<!--",
    .block_comment_end = "-->",
    .flags = LANG_FLAG_DOUBLE_QUOTE_STR | LANG_FLAG_SINGLE_QUOTE_STR |
             LANG_FLAG_HTML_TAGS | LANG_FLAG_ALLOW_DASH_IN_IDENT,
};

// ============================================================================
// CSS / SCSS
// ============================================================================
static const char *const css_aliases[] = {"scss", "sass"};
static const char *const css_exts[]    = {"css", "scss"};
static const char *const css_keywords[] = {
    "align-items", "animation", "background", "background-color", "border",
    "border-radius", "bottom", "box-shadow", "box-sizing", "color", "content",
    "cursor", "display", "flex", "flex-direction", "flex-wrap", "font-family",
    "font-size", "font-weight", "gap", "grid", "grid-template-columns",
    "height", "justify-content", "left", "line-height", "margin", "max-width",
    "min-height", "min-width", "opacity", "overflow", "padding", "position",
    "right", "text-align", "text-decoration", "top", "transform", "transition",
    "width", "z-index",
};
static const char *const css_types[] = {
    "absolute", "auto", "block", "bold", "center", "column", "fixed", "flex",
    "grid", "hidden", "important", "inherit", "initial", "inline",
    "inline-block", "none", "normal", "nowrap", "pointer", "relative", "row",
    "scroll", "solid", "space-between", "sticky", "transparent", "unset",
    "visible", "wrap",
};

static const Language_Spec lang_css = {
    .id = "css",
    .display_name = "CSS",
    .aliases = css_aliases,
    .aliases_count = ARRAY_LEN(css_aliases),
    .extensions = css_exts,
    .extensions_count = ARRAY_LEN(css_exts),
    .line_comment = "//",
    .block_comment_start = "/*",
    .block_comment_end = "*/",
    .keywords = css_keywords,
    .keywords_count = ARRAY_LEN(css_keywords),
    .types = css_types,
    .types_count = ARRAY_LEN(css_types),
    .flags = LANG_FLAG_DOUBLE_QUOTE_STR | LANG_FLAG_SINGLE_QUOTE_STR |
             LANG_FLAG_DECORATOR_AT | LANG_FLAG_ALLOW_DASH_IN_IDENT,
};

// ============================================================================
// JSON / JSONC
// ============================================================================
static const char *const json_aliases[] = {"jsonc"};
static const char *const json_exts[]    = {"json", "jsonc"};
static const char *const json_types[]   = {"true", "false", "null"};

static const Language_Spec lang_json = {
    .id = "json",
    .display_name = "JSON",
    .aliases = json_aliases,
    .aliases_count = ARRAY_LEN(json_aliases),
    .extensions = json_exts,
    .extensions_count = ARRAY_LEN(json_exts),
    .line_comment = "//",
    .block_comment_start = "/*",
    .block_comment_end = "*/",
    .types = json_types,
    .types_count = ARRAY_LEN(json_types),
    .flags = LANG_FLAG_DOUBLE_QUOTE_STR | LANG_FLAG_JSON_KEYS,
};

// ============================================================================
// YAML
// ============================================================================
static const char *const yaml_aliases[] = {"yml"};
static const char *const yaml_exts[]    = {"yaml", "yml"};
static const char *const yaml_types[]   = {
    "true", "false", "null", "yes", "no", "on", "off",
    "True", "False", "Null", "Yes", "No",
};

static const Language_Spec lang_yaml = {
    .id = "yaml",
    .display_name = "YAML",
    .aliases = yaml_aliases,
    .aliases_count = ARRAY_LEN(yaml_aliases),
    .extensions = yaml_exts,
    .extensions_count = ARRAY_LEN(yaml_exts),
    .line_comment = "#",
    .types = yaml_types,
    .types_count = ARRAY_LEN(yaml_types),
    .flags = LANG_FLAG_DOUBLE_QUOTE_STR | LANG_FLAG_SINGLE_QUOTE_STR |
             LANG_FLAG_YAML_KEYS | LANG_FLAG_ALLOW_DASH_IN_IDENT,
};

// ============================================================================
// Shell / Bash
// ============================================================================
static const char *const sh_aliases[] = {"bash", "sh", "zsh"};
static const char *const sh_exts[]    = {"sh", "bash", "zsh", "bashrc", "zshrc"};
static const char *const sh_keywords[] = {
    "break", "case", "continue", "declare", "do", "done", "elif", "else",
    "esac", "eval", "exec", "exit", "export", "fi", "for", "function", "if",
    "in", "local", "readonly", "return", "select", "set", "shift", "source",
    "then", "time", "trap", "typeset", "unset", "until", "while",
};
static const char *const sh_types[] = {
    "true", "false", "echo", "printf", "cd", "pwd", "ls", "cat", "grep",
    "sed", "awk", "find", "mkdir", "rm", "cp", "mv", "chmod", "chown",
    "curl", "git", "sudo", "test", "xargs", "sort", "uniq", "head", "tail",
};

static const Language_Spec lang_shell = {
    .id = "shell",
    .display_name = "Shell/Bash",
    .aliases = sh_aliases,
    .aliases_count = ARRAY_LEN(sh_aliases),
    .extensions = sh_exts,
    .extensions_count = ARRAY_LEN(sh_exts),
    .line_comment = "#",
    .keywords = sh_keywords,
    .keywords_count = ARRAY_LEN(sh_keywords),
    .types = sh_types,
    .types_count = ARRAY_LEN(sh_types),
    .flags = LANG_FLAG_DOUBLE_QUOTE_STR | LANG_FLAG_SINGLE_QUOTE_STR |
             LANG_FLAG_BACKTICK_STRINGS | LANG_FLAG_SHELL_VARS,
};

// ============================================================================
// SQL
// ============================================================================
static const char *const sql_exts[] = {"sql"};
static const char *const sql_keywords[] = {
    "ALL", "ALTER", "ANALYZE", "AND", "AS", "ASC", "BEGIN", "BETWEEN", "BY",
    "CASE", "CHECK", "COMMIT", "CONSTRAINT", "CREATE", "CROSS", "DATABASE",
    "DEFAULT", "DELETE", "DESC", "DISTINCT", "DROP", "ELSE", "END", "EXISTS",
    "EXPLAIN", "FOREIGN", "FROM", "FULL", "FUNCTION", "GRANT", "GROUP",
    "HAVING", "ILIKE", "IN", "INDEX", "INNER", "INSERT", "INTO", "IS", "JOIN",
    "KEY", "LEFT", "LIKE", "LIMIT", "NOT", "NULL", "OFFSET", "ON", "OR",
    "ORDER", "OUTER", "PRIMARY", "PROCEDURE", "RECURSIVE", "REFERENCES",
    "RETURNING", "REVOKE", "RIGHT", "ROLLBACK", "SCHEMA", "SELECT", "SET",
    "TABLE", "THEN", "TRANSACTION", "TRIGGER", "UNION", "UNIQUE", "UPDATE",
    "VALUES", "VIEW", "WHEN", "WHERE", "WITH",
};
static const char *const sql_types[] = {
    "AVG", "BIGINT", "BIGSERIAL", "BLOB", "BOOL", "BOOLEAN", "BYTEA", "CHAR",
    "COALESCE", "COUNT", "DATE", "DECIMAL", "DOUBLE", "FALSE", "FLOAT", "INT",
    "INTEGER", "INTERVAL", "JSON", "JSONB", "MAX", "MIN", "NOW", "NUMERIC",
    "REAL", "SERIAL", "SMALLINT", "SUM", "TEXT", "TIME", "TIMESTAMP",
    "TIMESTAMPTZ", "TINYINT", "TRUE", "UUID", "VARCHAR",
};

static const Language_Spec lang_sql = {
    .id = "sql",
    .display_name = "SQL",
    .extensions = sql_exts,
    .extensions_count = ARRAY_LEN(sql_exts),
    .line_comment = "--",
    .block_comment_start = "/*",
    .block_comment_end = "*/",
    .keywords = sql_keywords,
    .keywords_count = ARRAY_LEN(sql_keywords),
    .types = sql_types,
    .types_count = ARRAY_LEN(sql_types),
    .flags = LANG_FLAG_DOUBLE_QUOTE_STR | LANG_FLAG_SINGLE_QUOTE_STR | LANG_FLAG_CASE_INSENSITIVE,
};

// ============================================================================
// Markdown
// ============================================================================
static const char *const md_aliases[] = {"md"};
static const char *const md_exts[]    = {"md", "markdown"};

static const Language_Spec lang_markdown = {
    .id = "markdown",
    .display_name = "Markdown",
    .aliases = md_aliases,
    .aliases_count = ARRAY_LEN(md_aliases),
    .extensions = md_exts,
    .extensions_count = ARRAY_LEN(md_exts),
    .line_comment = ">",
    .flags = LANG_FLAG_BACKTICK_STRINGS | LANG_FLAG_PREPROC_HASH,
};

// ============================================================================
// Registry
// ============================================================================
static const Language_Spec *const languages[] = {
    &lang_plain,
    &lang_c,
    &lang_python,
    &lang_javascript,
    &lang_rust,
    &lang_go,
    &lang_html,
    &lang_css,
    &lang_json,
    &lang_yaml,
    &lang_shell,
    &lang_sql,
    &lang_markdown,
};

static bool str_eq_ci_n(const char *a, const char *b, size_t len)
{
    for (size_t i = 0; i < len; ++i) {
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) {
            return false;
        }
    }
    return a[len] == '\0';
}

static bool str_eq_ci(const char *a, const char *b)
{
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) {
            return false;
        }
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static bool word_list_contains(const char *const *words, size_t count,
                               const char *text, size_t len, bool case_insensitive)
{
    if (count == 0 || len == 0) return false;
    unsigned char first = case_insensitive
        ? (unsigned char)tolower((unsigned char)text[0])
        : (unsigned char)text[0];

    for (size_t i = 0; i < count; ++i) {
        const char *w = words[i];
        unsigned char wfirst = case_insensitive
            ? (unsigned char)tolower((unsigned char)w[0])
            : (unsigned char)w[0];
        if (wfirst != first) continue;

        if (case_insensitive) {
            if (str_eq_ci_n(w, text, len)) return true;
        } else {
            if (strncmp(w, text, len) == 0 && w[len] == '\0') return true;
        }
    }
    return false;
}

const Language_Spec *language_plain(void)
{
    return &lang_plain;
}

size_t language_count(void)
{
    return ARRAY_LEN(languages);
}

const Language_Spec *language_get_by_index(size_t index)
{
    if (index >= ARRAY_LEN(languages)) return NULL;
    return languages[index];
}

const Language_Spec *language_find_by_name(const char *name)
{
    if (!name || name[0] == '\0') return NULL;
    for (size_t i = 0; i < ARRAY_LEN(languages); ++i) {
        const Language_Spec *lang = languages[i];
        if (str_eq_ci(lang->id, name)) return lang;
        for (size_t j = 0; j < lang->aliases_count; ++j) {
            if (str_eq_ci(lang->aliases[j], name)) return lang;
        }
    }
    return NULL;
}

const Language_Spec *language_detect_from_path(const char *file_path)
{
    if (!file_path || file_path[0] == '\0') return &lang_plain;

    const char *base = file_path;
    for (const char *p = file_path; *p != '\0'; ++p) {
        if (*p == '/' || *p == '\\') base = p + 1;
    }

    const char *dot = strrchr(base, '.');
    if (!dot || dot[1] == '\0') {
        return &lang_plain;
    }

    const char *ext = dot + 1;
    for (size_t i = 0; i < ARRAY_LEN(languages); ++i) {
        const Language_Spec *lang = languages[i];
        for (size_t j = 0; j < lang->extensions_count; ++j) {
            if (str_eq_ci(lang->extensions[j], ext)) {
                return lang;
            }
        }
    }

    return &lang_plain;
}

bool language_is_keyword(const Language_Spec *lang, const char *text, size_t len)
{
    if (!lang) return false;
    bool ci = (lang->flags & LANG_FLAG_CASE_INSENSITIVE) != 0;
    return word_list_contains(lang->keywords, lang->keywords_count, text, len, ci);
}

bool language_is_type(const Language_Spec *lang, const char *text, size_t len)
{
    if (!lang) return false;
    bool ci = (lang->flags & LANG_FLAG_CASE_INSENSITIVE) != 0;
    return word_list_contains(lang->types, lang->types_count, text, len, ci);
}

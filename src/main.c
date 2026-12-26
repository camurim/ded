#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <errno.h>
#include <string.h>
#ifndef _WIN32
#include <unistd.h>
#endif

#include <SDL2/SDL.h>
#if !defined(GLEW_STATIC) && !defined(GLEW_DYNAMIC)
#define GLEW_STATIC
#endif
#include <GL/glew.h>
#define GL_GLEXT_PROTOTYPES
#include <SDL2/SDL_opengl.h>

#include <ft2build.h>
#include FT_FREETYPE_H

#include "./editor.h"
#include "./file_browser.h"
#include "./la.h"
#include "./free_glyph.h"
#include "./simple_renderer.h"
#include "./common.h"
#include "./lexer.h"
#include "./language.h"
#include "./effects.h"
#include "./hacker_typer.h"
#include "./audio.h"
#include "./spell.h"
#include "./markdown.h"
#include "./config.h"
#include "./app_icon.h"
#include "./sv.h"

// TODO: Save file dialog
// Needed when ded is ran without any file so it does not know where to save.

// TODO: An ability to create a new file
// TODO: Delete a word
// TODO: Delete selection
// TODO: Undo/redo system

void MessageCallback(GLenum source,
                     GLenum type,
                     GLuint id,
                     GLenum severity,
                     GLsizei length,
                     const GLchar* message,
                     const void* userParam)
{
    (void) source;
    (void) id;
    (void) length;
    (void) userParam;
    fprintf(stderr, "GL CALLBACK: %s type = 0x%x, severity = 0x%x, message = %s\n",
            (type == GL_DEBUG_TYPE_ERROR ? "** GL ERROR **" : ""),
            type, severity, message);
}

static Free_Glyph_Atlas atlas = {0};
static Simple_Renderer sr = {0};
static Editor editor = {0};
static File_Browser fb = {0};
static Effects_System fx = {0};
static Hacker_Typer ht = {0};
static Typewriter_Audio audio = {0};
static Spell_Checker spell = {0};
static Markdown_Preview md_preview = {0};

typedef struct {
    bool active;
    size_t span_begin;
    size_t span_end;
    char original[SPELL_MAX_WORD_BYTES];
    char suggestions[SPELL_MAX_SUGGESTIONS][SPELL_MAX_WORD_BYTES];
    size_t suggestions_count;
} Spell_Popup;

static Spell_Popup spell_popup = {0};

typedef enum {
    PROMPT_HACKER_PATH = 0,
    PROMPT_SAVE_AS,
} Prompt_Mode;

typedef struct {
    bool active;
    Prompt_Mode mode;
    String_Builder input;
    String_Builder error;
} Path_Prompt;

static Path_Prompt path_prompt = {0};
static bool show_help_overlay = false;
static int help_overlay_page = 0;
#define HELP_OVERLAY_PAGES 2

// TODO: display errors reported via flash_error right in the text editor window somehow
#define flash_error(...) do { fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } while(0)

static void print_usage(const char *program)
{
    printf("Usage: %s [OPTIONS] [file]\n", program);
    printf("Options:\n");
    printf("  -l, --lang <name>        Force syntax highlighting language\n");
    printf("      --list-langs         List all supported languages and extensions\n");
    printf("      --fx <list>          Enable effects (all, none, glitch, crt, pulse, decrypt, flames)\n");
    printf("      --fx-intensity <v>   Set effect intensity (0.25 to 2.0, default 1.0)\n");
    printf("      --sound / --no-sound Enable or disable typewriter sound (default: off)\n");
    printf("      --spell <mode>       Spell check mode: off, pt_BR, en_US, both (default: off)\n");
    printf("      --wrap [cols]        Enable soft word wrap (default: off; default width: 80 cols)\n");
    printf("      --fullscreen         Start in fullscreen mode\n");
    printf("      --reset-config       Reset saved preferences to factory defaults\n");
    printf("      --hacker-file <path> Start in Hacker Typer mode using a single file\n");
    printf("      --hacker-dir <path>  Start in Hacker Typer mode scanning a project directory\n");
    printf("      --hacker <path>      Start in Hacker Typer mode (auto-detects file or dir)\n");
    printf("      --hacker-chunk <n>   Characters revealed per keystroke (1..16, default 3)\n");
    printf("  -h, --help               Show this help message\n");
    printf("Runtime shortcuts:\n");
    printf("  F1: Quick keyboard shortcuts help | Alt+Enter: Toggle fullscreen\n");
    printf("  Ctrl+Shift+R: Reset all preferences to factory defaults\n");
    printf("  F4: Toggle Hacker Typer | Shift+F4: Enter Hacker Typer path (file or dir)\n");
    printf("  F3: File browser (F4: Hacker Typer on item, Shift+F4: on current dir, Ctrl+H/.: hidden)\n");
    printf("  F5: Reload shaders | F6: Cycle language\n");
    printf("  F7: Glitch | F8: CRT/Glow | F9: Cursor Pulse | Shift+F9: Flames | F10: Decrypt\n");
    printf("  F11/F12: Decrease/Increase effect intensity\n");
    printf("  Ctrl+M: Toggle mechanical typewriter sound\n");
    printf("  Alt+S: Cycle spell check (OFF/PT-BR/EN-US/PT+EN) | Ctrl+.: Fix word | Shift+F7: Next typo\n");
    printf("  Alt+Z: Toggle soft word wrap (80 cols) | Alt+M: Toggle Markdown preview\n");
    printf("Hacker Typer shortcuts:\n");
    printf("  Any printable key / Enter: Reveal next chunk | Backspace: Undo 1 char\n");
    printf("  Tab / Ctrl+N: Next file | Ctrl+P: Prev file | Ctrl+[/]: Chunk size -/+\n");
    printf("  Esc / Ctrl+Q: Quit\n");
}

static void print_languages(void)
{
    printf("Supported languages (%zu):\n", language_count());
    for (size_t i = 0; i < language_count(); ++i) {
        const Language_Spec *lang = language_get_by_index(i);
        printf("  %-12s %-22s exts:", lang->id, lang->display_name);
        for (size_t j = 0; j < lang->extensions_count; ++j) {
            printf(" .%s", lang->extensions[j]);
        }
        printf("\n");
    }
}

static void update_window_title(SDL_Window *window, const Editor *ed, const Effects_System *effects, const Hacker_Typer *hacker)
{
    char title[512];
    char fx_buf[64];
    fx_format_status(effects, fx_buf, sizeof(fx_buf));
    const char *lang_name = ed->lang ? ed->lang->display_name : "Plain Text";
    const char *path = (ed->file_path.count > 0 && ed->file_path.items[0] != '\0')
        ? ed->file_path.items
        : NULL;

    const char *dirty_mark = ed->dirty ? "*" : "";
    const char *sfx_mark = audio_is_enabled(&audio) ? " | SFX" : "";
    char spell_mark[32] = {0};
    if (spell_is_active(&spell)) {
        snprintf(spell_mark, sizeof(spell_mark), " | SPELL:%s", spell_mode_name(spell.mode));
    }
    const char *wrap_mark = ed->word_wrap ? " | WRAP" : "";
    const char *md_mark   = md_preview.active ? " | MD PREVIEW" : "";
    if (hacker && hacker->active) {
        size_t idx = hacker->queue.count > 0 ? (hacker->current_file_index + 1) : 0;
        snprintf(title, sizeof(title), "ded [HACKER %zu/%zu x%zu] %s [%s] | %s%s%s%s",
                 idx, hacker->queue.count, hacker->chunk_size,
                 path ? path : "(empty)", lang_name, fx_buf, sfx_mark, spell_mark, wrap_mark);
    } else if (path) {
        snprintf(title, sizeof(title), "ded - %s%s [%s] | %s%s%s%s%s", path, dirty_mark, lang_name, fx_buf, sfx_mark, spell_mark, wrap_mark, md_mark);
    } else {
        snprintf(title, sizeof(title), "ded%s [%s] | %s%s%s%s%s", dirty_mark, lang_name, fx_buf, sfx_mark, spell_mark, wrap_mark, md_mark);
    }
    SDL_SetWindowTitle(window, title);
}

static void cycle_editor_language(Editor *ed, SDL_Window *window, const Effects_System *effects, const Hacker_Typer *hacker)
{
    size_t count = language_count();
    size_t next_idx = 0;
    for (size_t i = 0; i < count; ++i) {
        if (language_get_by_index(i) == ed->lang) {
            next_idx = (i + 1) % count;
            break;
        }
    }
    editor_set_language(ed, language_get_by_index(next_idx), true);
    update_window_title(window, ed, effects, hacker);
    printf("Language set to: %s\n", ed->lang->display_name);
}

static void ht_begin_current_file_in_editor(SDL_Window *window, Uint32 now)
{
    const char *path = ht_current_path(&ht);
    editor.undo_disabled = true;
    editor_reset_for_stream(&editor, path);
    sr.camera_pos = vec2f(0.0f, 0.0f);
    fx_on_file_open(&fx, now);
    update_window_title(window, &editor, &fx, &ht);
    if (path) {
        printf("[HACKER %zu/%zu] %s [%s]\n",
               ht.current_file_index + 1, ht.queue.count, path,
               editor.lang ? editor.lang->display_name : "Plain Text");
    }
}

static void ht_switch_file(SDL_Window *window, int direction, Uint32 now)
{
    if (ht.queue.count == 0) return;
    Errno err = (direction >= 0) ? ht_next_file(&ht) : ht_prev_file(&ht);
    if (err != 0) {
        flash_error("Hacker Typer: could not load next file: %s", strerror(err));
        return;
    }
    ht_begin_current_file_in_editor(window, now);
}

static void ht_feed_keystroke(SDL_Window *window, Uint32 now)
{
    if (!ht.active || ht.queue.count == 0) return;

    if (ht_at_file_end(&ht)) {
        ht_switch_file(window, +1, now);
    }

    char chunk[128];
    bool has_newline = false;
    size_t n = ht_next_chunk(&ht, chunk, sizeof(chunk), &has_newline);
    if (n == 0) return;

    editor.cursor = editor.data.count;
    editor_insert_buf(&editor, chunk, n);
    editor.last_stroke = now;

    Vec2f cpos = editor_cursor_world_pos(&editor, &atlas);
    if (has_newline) {
        fx_on_newline(&fx, cpos, now);
        audio_play(&audio, AUDIO_SOUND_RETURN);
    } else {
        fx_on_keystroke(&fx, cpos, hex_to_vec4f(0x73C936FF), now);
        audio_play(&audio, AUDIO_SOUND_KEY);
    }
}

static void ht_toggle_mode(SDL_Window *window, Uint32 now)
{
    if (ht.active) {
        ht.active = false;
        editor.undo_disabled = false;
        printf("Hacker Typer mode: OFF\n");
        update_window_title(window, &editor, &fx, &ht);
        return;
    }

    if (!ht.initialized) {
        Errno err = 0;
        if (editor.file_path.count > 0 && editor.file_path.items[0] != '\0') {
            err = ht_load_file(&ht, editor.file_path.items);
        } else {
            err = ht_load_dir(&ht, ".");
        }
        if (err != 0) {
            flash_error("Could not start Hacker Typer mode: %s", strerror(err));
            return;
        }
    }

    ht.active = true;
    ht_begin_current_file_in_editor(window, now);
    printf("Hacker Typer mode: ON (%zu file(s) queued, chunk=%zu)\n", ht.queue.count, ht.chunk_size);
}

static bool ht_start_from_path(SDL_Window *window, const char *raw_path, Uint32 now, String_Builder *err_out)
{
    if (err_out) err_out->count = 0;
    if (!raw_path || raw_path[0] == '\0') {
        if (err_out) {
            sb_append_cstr(err_out, "Path cannot be empty");
            sb_append_null(err_out);
        }
        return false;
    }

    // Expand leading "~" or "~/..." to $HOME
    String_Builder expanded = {0};
    const char *path = raw_path;
    if (raw_path[0] == '~' && (raw_path[1] == '\0' || raw_path[1] == '/')) {
        const char *home = getenv("HOME");
        if (home && home[0] != '\0') {
            sb_append_cstr(&expanded, home);
            sb_append_cstr(&expanded, raw_path + 1);
            sb_append_null(&expanded);
            path = expanded.items;
        }
    }

    File_Type ft = FT_OTHER;
    Errno err = type_of_file(path, &ft);
    if (err != 0) {
        if (err_out) {
            char msg[256];
            snprintf(msg, sizeof(msg), "Cannot access path: %s", strerror(err));
            sb_append_cstr(err_out, msg);
            sb_append_null(err_out);
        } else {
            flash_error("Hacker Typer: cannot access `%s`: %s", path, strerror(err));
        }
        free(expanded.items);
        return false;
    }

    if (ft == FT_DIRECTORY) {
        err = ht_load_dir(&ht, path);
    } else if (ft == FT_REGULAR) {
        err = ht_load_file(&ht, path);
    } else {
        err = EINVAL;
    }

    if (err != 0) {
        if (err_out) {
            char msg[256];
            snprintf(msg, sizeof(msg), "Could not load source: %s", strerror(err));
            sb_append_cstr(err_out, msg);
            sb_append_null(err_out);
        } else {
            flash_error("Hacker Typer: could not load `%s`: %s", path, strerror(err));
        }
        free(expanded.items);
        return false;
    }

    ht.active = true;
    ht_begin_current_file_in_editor(window, now);
    printf("Hacker Typer mode: ON (%zu file(s) from `%s`, chunk=%zu)\n",
           ht.queue.count, path, ht.chunk_size);
    free(expanded.items);
    return true;
}

static void path_prompt_open(Prompt_Mode mode)
{
    if (!path_prompt.active || path_prompt.mode != mode) {
        path_prompt.input.count = 0;
    }
    path_prompt.active = true;
    path_prompt.mode = mode;
    path_prompt.error.count = 0;
}

static void path_prompt_close(void)
{
    path_prompt.active = false;
    path_prompt.error.count = 0;
}

static void extract_base_dir(const char *path, char *out_buf, size_t out_cap)
{
    if (!out_buf || out_cap == 0) return;
    out_buf[0] = '\0';
    if (!path || path[0] == '\0') return;

    const char *last_sep = NULL;
    for (const char *p = path; *p != '\0'; ++p) {
        if (*p == '/' || *p == '\\') last_sep = p;
    }
    if (!last_sep) return;

    size_t len = (last_sep == path) ? 1 : (size_t)(last_sep - path);
    if (len >= out_cap) len = out_cap - 1;
    memcpy(out_buf, path, len);
    out_buf[len] = '\0';
}

static bool save_as_from_prompt(SDL_Window *window, const char *raw_input, String_Builder *err_out)
{
    if (err_out) err_out->count = 0;

    // Trim leading/trailing whitespace
    while (raw_input && (*raw_input == ' ' || *raw_input == '\t')) raw_input++;
    size_t raw_len = raw_input ? strlen(raw_input) : 0;
    while (raw_len > 0 && (raw_input[raw_len - 1] == ' ' || raw_input[raw_len - 1] == '\t')) raw_len--;

    if (raw_len == 0) {
        if (err_out) {
            sb_append_cstr(err_out, "File name cannot be empty");
            sb_append_null(err_out);
        }
        return false;
    }

    String_Builder clean = {0};
    sb_append_buf(&clean, raw_input, raw_len);
    sb_append_null(&clean);

    String_Builder target = {0};
    bool has_sep = (strchr(clean.items, '/') != NULL) || (strchr(clean.items, '\\') != NULL);

    if (clean.items[0] == '~' && (clean.items[1] == '\0' || clean.items[1] == '/' || clean.items[1] == '\\')) {
        const char *home = getenv("HOME");
#ifdef _WIN32
        if (!home || home[0] == '\0') home = getenv("USERPROFILE");
#endif
        if (home && home[0] != '\0') {
            sb_append_cstr(&target, home);
            sb_append_cstr(&target, clean.items + 1);
            sb_append_null(&target);
        } else {
            sb_append_cstr(&target, clean.items);
            sb_append_null(&target);
        }
    } else if (!has_sep) {
        // Filename only -> save in the original file's directory (or current dir)
        char base_dir[1024] = {0};
        if (editor.file_path.count > 0 && editor.file_path.items[0] != '\0') {
            extract_base_dir(editor.file_path.items, base_dir, sizeof(base_dir));
        }
        if (base_dir[0] != '\0') {
            sb_append_cstr(&target, base_dir);
            if (base_dir[strlen(base_dir) - 1] != '/' && base_dir[strlen(base_dir) - 1] != '\\') {
                sb_append_cstr(&target, "/");
            }
            sb_append_cstr(&target, clean.items);
            sb_append_null(&target);
        } else {
            sb_append_cstr(&target, clean.items);
            sb_append_null(&target);
        }
    } else {
        // Full or relative path explicitly provided
        sb_append_cstr(&target, clean.items);
        sb_append_null(&target);
    }

    Errno err = editor_save_as(&editor, target.items);
    if (err != 0) {
        if (err_out) {
            char msg[256];
            snprintf(msg, sizeof(msg), "Could not save `%s`: %s", target.items, strerror(err));
            sb_append_cstr(err_out, msg);
            sb_append_null(err_out);
        } else {
            flash_error("Could not save `%s`: %s", target.items, strerror(err));
        }
        free(clean.items);
        free(target.items);
        return false;
    }

    update_window_title(window, &editor, &fx, &ht);
    free(clean.items);
    free(target.items);
    return true;
}

static void path_prompt_render(const Path_Prompt *pp, int w, int h, Free_Glyph_Atlas *atlas_ptr, Simple_Renderer *sr_ptr)
{
    if (!pp->active || w <= 0 || h <= 0) return;

    Vec2f saved_pos = sr_ptr->camera_pos;
    Vec2f saved_shake = sr_ptr->camera_shake;
    float saved_scale = sr_ptr->camera_scale;

    // Screen-space HUD projection: x in [0..2w], y in [-2h..0], scale=0.5 (64px font -> 32px HUD)
    sr_ptr->resolution = vec2f((float)w, (float)h);
    sr_ptr->camera_pos = vec2f((float)w, -(float)h);
    sr_ptr->camera_shake = vec2fs(0.0f);
    sr_ptr->camera_scale = 0.5f;

    float bar_h = 104.0f;
    float bar_y = -2.0f * (float)h;
    float full_w = 2.0f * (float)w;

    bool is_save_as = (pp->mode == PROMPT_SAVE_AS);
    Vec4f accent = is_save_as ? hex_to_vec4f(0xFFDD33FF) : hex_to_vec4f(0x73C936FF);

    // Panel background & accent top border
    simple_renderer_set_shader(sr_ptr, SHADER_FOR_COLOR);
    simple_renderer_solid_rect(sr_ptr, vec2f(0.0f, bar_y), vec2f(full_w, bar_h), hex_to_vec4f(0x101218EE));
    simple_renderer_solid_rect(sr_ptr, vec2f(0.0f, bar_y + bar_h - 4.0f), vec2f(full_w, 4.0f), accent);
    if (pp->error.count > 0) {
        simple_renderer_solid_rect(sr_ptr, vec2f(0.0f, bar_y + bar_h), vec2f(full_w, 72.0f), hex_to_vec4f(0x3A1214EE));
    }
    simple_renderer_flush(sr_ptr);

    // Label, input text, and optional error message
    simple_renderer_set_shader(sr_ptr, SHADER_FOR_TEXT);
    const char *label = is_save_as ? "SAVE AS > " : "HACKER PATH > ";
    Vec2f text_pos = vec2f(28.0f, bar_y + 30.0f);
    free_glyph_atlas_render_line_sized(atlas_ptr, sr_ptr, label, strlen(label), &text_pos, accent);

    if (pp->input.count > 0) {
        free_glyph_atlas_render_line_sized(atlas_ptr, sr_ptr, pp->input.items, pp->input.count, &text_pos, hex_to_vec4f(0xE4E4EFFF));
    } else {
        char hint_buf[256];
        if (is_save_as) {
            char base_dir[128] = {0};
            if (editor.file_path.count > 0 && editor.file_path.items[0] != '\0') {
                extract_base_dir(editor.file_path.items, base_dir, sizeof(base_dir));
            }
            if (base_dir[0] != '\0') {
                snprintf(hint_buf, sizeof(hint_buf), "filename (in %s/) or full path (Enter to save, Esc to cancel)", base_dir);
            } else {
                snprintf(hint_buf, sizeof(hint_buf), "filename or full path (Enter to save, Esc to cancel)");
            }
        } else {
            snprintf(hint_buf, sizeof(hint_buf), "type file or directory path (Enter to start, Esc to cancel)");
        }
        Vec2f hint_pos = text_pos;
        free_glyph_atlas_render_line_sized(atlas_ptr, sr_ptr, hint_buf, strlen(hint_buf), &hint_pos, hex_to_vec4f(0x707585FF));
    }

    if (pp->error.count > 0) {
        size_t err_len = pp->error.count;
        if (err_len > 0 && pp->error.items[err_len - 1] == '\0') err_len -= 1;
        Vec2f err_pos = vec2f(28.0f, bar_y + bar_h + 16.0f);
        free_glyph_atlas_render_line_sized(atlas_ptr, sr_ptr, pp->error.items, err_len, &err_pos, hex_to_vec4f(0xFF6B6BFF));
    }
    simple_renderer_flush(sr_ptr);

    // Blinking caret
    if ((SDL_GetTicks() / 500) % 2 == 0) {
        simple_renderer_set_shader(sr_ptr, SHADER_FOR_COLOR);
        simple_renderer_solid_rect(sr_ptr, vec2f(text_pos.x + 2.0f, bar_y + 20.0f), vec2f(6.0f, 62.0f), hex_to_vec4f(0xFFDD33FF));
        simple_renderer_flush(sr_ptr);
    }

    sr_ptr->camera_pos = saved_pos;
    sr_ptr->camera_shake = saved_shake;
    sr_ptr->camera_scale = saved_scale;
}

typedef struct {
    const char *key;  // NULL => category header, "" => spacer row
    const char *desc;
} Help_Entry;

static float measure_cstr_width(Free_Glyph_Atlas *atlas_ptr, const char *s)
{
    Vec2f p = vec2fs(0.0f);
    free_glyph_atlas_measure_line_sized(atlas_ptr, s, strlen(s), &p);
    return p.x;
}

static void help_overlay_render(int w, int h, Free_Glyph_Atlas *atlas_ptr, Simple_Renderer *sr_ptr)
{
    if (!show_help_overlay || w <= 0 || h <= 0) return;

    // Page 1: Arquivos, Edição, Navegação, Busca & Texto
    static const Help_Entry p1_left[] = {
        { NULL, "ARQUIVOS & JANELA" },
        { "Ctrl+S / F2",          "Salvar arquivo" },
        { "Ctrl+Shift+S / Sh+F2", "Salvar como (prompt)" },
        { "F3",                   "Abrir explorador de arquivos" },
        { "Alt+Enter",            "Alternar modo tela cheia (fullscreen)" },
        { "Ctrl+Shift+R",         "Restaurar configurações padrão" },
        { "Ctrl+Q",               "Sair do editor" },
        { "", "" },
        { NULL, "EDIÇÃO & HISTÓRICO" },
        { "Ctrl+Z / Ctrl+Y",      "Desfazer / Refazer (ou Ctrl+Sh+Z)" },
        { "Ctrl+X / C / V",       "Recortar / Copiar / Colar" },
        { "Ctrl+A",               "Selecionar tudo" },
        { "Ctrl+Bksp / Del",      "Apagar palavra esq. / dir." },
        { "Tab / Shift+Tab",      "Indentar / Desindentar linhas" },
    };
    static const Help_Entry p1_right[] = {
        { NULL, "NAVEGAÇÃO & MOUSE" },
        { "Home / End",           "Home inteligente / Fim da linha" },
        { "Ctrl+Home / End",      "Início / Fim do arquivo" },
        { "Ctrl+Left / Right",    "Pular palavra esq. / dir." },
        { "PageUp / PageDown",    "Avançar / Recuar 20 linhas" },
        { "Mouse",                "Clique, 2x palavra, 3x linha, scroll" },
        { "", "" },
        { NULL, "BUSCA & LEITURA" },
        { "Ctrl+F",               "Buscar (Enter / Shift+Enter)" },
        { "Ctrl+H",               "Buscar e substituir (Ctrl+Enter: tudo)" },
        { "Alt+C",                "Case-sensitive na busca [Aa]" },
        { "Alt+Z",                "Quebra automática de linha (Wrap)" },
        { "Alt+M",                "Preview renderizado de Markdown" },
    };

    // Page 2: Efeitos, Som, Ortografia, Hacker Typer & Explorador
    static const Help_Entry p2_left[] = {
        { NULL, "EFEITOS VISUAIS & SOM" },
        { "F5",                   "Recarregar shaders ao vivo" },
        { "F6",                   "Alternar linguagem de sintaxe" },
        { "F7",                   "Glitch (aberração + tremor)" },
        { "F8",                   "CRT / Phosphor Glow / Scanlines" },
        { "F9 / Shift+F9",        "Pulso do cursor / Chamas (Power Mode)" },
        { "F10",                  "Transição Decrypt / Scramble" },
        { "F11 / F12",            "Intensidade e volume (- / +)" },
        { "Ctrl+M",               "Som de máquina de escrever" },
        { "", "" },
        { NULL, "CORREÇÃO ORTOGRÁFICA" },
        { "Alt+S",                "Modo (OFF / PT-BR / EN-US / PT+EN)" },
        { "Ctrl+. / Shift+F7",    "Corrigir palavra / Próximo erro" },
    };
    static const Help_Entry p2_right[] = {
        { NULL, "HACKER TYPER" },
        { "F4",                   "Ligar / desligar modo Hacker Typer" },
        { "Shift+F4",             "Digitar caminho (arquivo ou pasta)" },
        { "Tab / Ctrl+N / P",     "Próximo / anterior arquivo da fila" },
        { "Ctrl+[ / Ctrl+]",      "Tamanho do chunk (- / +)" },
        { "Backspace",            "Voltar 1 caractere no stream" },
        { "Esc / Ctrl+Q",         "Sair do modo Hacker Typer" },
        { "", "" },
        { NULL, "EXPLORADOR DE ARQUIVOS (F3)" },
        { "Up / Down / Enter",    "Navegar e abrir pasta/arquivo" },
        { "Ctrl+H ou .",          "Exibir / ocultar arquivos ocultos" },
        { "F4 / Shift+F4",        "Hacker Typer no item / pasta atual" },
        { "Esc / F3",             "Fechar explorador" },
    };

    const Help_Entry *left_col  = (help_overlay_page == 0) ? p1_left  : p2_left;
    const size_t      left_cnt  = (help_overlay_page == 0) ? (sizeof(p1_left)  / sizeof(p1_left[0]))  : (sizeof(p2_left)  / sizeof(p2_left[0]));
    const Help_Entry *right_col = (help_overlay_page == 0) ? p1_right : p2_right;
    const size_t      right_cnt = (help_overlay_page == 0) ? (sizeof(p1_right) / sizeof(p1_right[0])) : (sizeof(p2_right) / sizeof(p2_right[0]));
    const size_t      max_rows  = left_cnt > right_cnt ? left_cnt : right_cnt;

    const char *page_title = (help_overlay_page == 0)
        ? "DED - AJUDA (1/2): EDIÇÃO, BUSCA & LEITURA"
        : "DED - AJUDA (2/2): EFEITOS, ORTOGRAFIA & HACKER TYPER";
    const char *close_hint = "[F1 ou Esc: fechar]";
    const char *footer     = "[Left / Right ou Tab] Mudar página   [1 / 2] Ir para página   [F1 / Esc] Fechar";

    // Measure exact glyph widths so columns never overlap or clip at any resolution
    float left_key_w = 0.0f, left_desc_w = 0.0f;
    for (size_t i = 0; i < left_cnt; ++i) {
        if (left_col[i].key && left_col[i].key[0] != '\0') {
            float kw = measure_cstr_width(atlas_ptr, left_col[i].key);
            float dw = measure_cstr_width(atlas_ptr, left_col[i].desc);
            if (kw > left_key_w) left_key_w = kw;
            if (dw > left_desc_w) left_desc_w = dw;
        }
    }

    float right_key_w = 0.0f, right_desc_w = 0.0f;
    for (size_t i = 0; i < right_cnt; ++i) {
        if (right_col[i].key && right_col[i].key[0] != '\0') {
            float kw = measure_cstr_width(atlas_ptr, right_col[i].key);
            float dw = measure_cstr_width(atlas_ptr, right_col[i].desc);
            if (kw > right_key_w) right_key_w = kw;
            if (dw > right_desc_w) right_desc_w = dw;
        }
    }

    const float pad_x    = 72.0f;
    const float key_gap  = 56.0f;
    const float col_gap  = 112.0f;
    const float row_step = 78.0f;
    const float header_h = 140.0f;
    const float footer_h = 112.0f;

    const float left_col_w  = left_key_w + key_gap + left_desc_w;
    const float right_col_w = right_key_w + key_gap + right_desc_w;
    float card_w = pad_x + left_col_w + col_gap + right_col_w + pad_x;
    float header_min_w = pad_x * 2.0f + measure_cstr_width(atlas_ptr, page_title) + 80.0f + measure_cstr_width(atlas_ptr, close_hint);
    float footer_min_w = pad_x * 2.0f + measure_cstr_width(atlas_ptr, footer);
    if (header_min_w > card_w) card_w = header_min_w;
    if (footer_min_w > card_w) card_w = footer_min_w;
    const float card_h = header_h + (float)max_rows * row_step + footer_h;

    Vec2f saved_pos   = sr_ptr->camera_pos;
    Vec2f saved_shake = sr_ptr->camera_shake;
    float saved_scale = sr_ptr->camera_scale;

    float scale_x = ((float)w * 0.92f) / card_w;
    float scale_y = ((float)h * 0.90f) / card_h;
    float scale = scale_x < scale_y ? scale_x : scale_y;
    if (scale < 0.08f) scale = 0.08f;
    if (scale > 0.58f) scale = 0.58f;

    sr_ptr->resolution   = vec2f((float)w, (float)h);
    sr_ptr->camera_pos   = vec2f(0.0f, 0.0f);
    sr_ptr->camera_shake = vec2fs(0.0f);
    sr_ptr->camera_scale = scale;

    float left   = -card_w * 0.5f;
    float right  =  card_w * 0.5f;
    float bottom = -card_h * 0.5f;
    float top    =  card_h * 0.5f;

    float left_x    = left + pad_x;
    float divider_x = left_x + left_col_w + col_gap * 0.5f;
    float right_x   = left_x + left_col_w + col_gap;

    // Backdrop, card, header accent, column divider, footer divider
    simple_renderer_set_shader(sr_ptr, SHADER_FOR_COLOR);
    simple_renderer_solid_rect(sr_ptr, vec2f(-w / scale, -h / scale), vec2f(2.0f * w / scale, 2.0f * h / scale), hex_to_vec4f(0x08090DCC));
    simple_renderer_solid_rect(sr_ptr, vec2f(left, bottom), vec2f(card_w, card_h), hex_to_vec4f(0x13151CF5));
    simple_renderer_solid_rect(sr_ptr, vec2f(left, top - 8.0f), vec2f(card_w, 8.0f), hex_to_vec4f(0xFFDD33FF));
    simple_renderer_solid_rect(sr_ptr, vec2f(left_x, top - header_h + 16.0f), vec2f(card_w - 2.0f * pad_x, 3.0f), hex_to_vec4f(0x2A2F3DFF));
    simple_renderer_solid_rect(sr_ptr, vec2f(divider_x, bottom + footer_h), vec2f(3.0f, card_h - header_h - footer_h), hex_to_vec4f(0x2A2F3DFF));
    simple_renderer_solid_rect(sr_ptr, vec2f(left_x, bottom + footer_h - 14.0f), vec2f(card_w - 2.0f * pad_x, 3.0f), hex_to_vec4f(0x2A2F3DFF));
    simple_renderer_flush(sr_ptr);

    simple_renderer_set_shader(sr_ptr, SHADER_FOR_TEXT);
    Vec2f tpos = vec2f(left_x, top - 94.0f);
    free_glyph_atlas_render_line_sized(atlas_ptr, sr_ptr, page_title, strlen(page_title), &tpos, hex_to_vec4f(0xFFDD33FF));

    float hint_w = measure_cstr_width(atlas_ptr, close_hint);
    Vec2f hpos = vec2f(right - pad_x - hint_w, top - 94.0f);
    free_glyph_atlas_render_line_sized(atlas_ptr, sr_ptr, close_hint, strlen(close_hint), &hpos, hex_to_vec4f(0x8892A8FF));

    const float start_y = top - header_h - 46.0f;

    // Render left column
    for (size_t i = 0; i < left_cnt; ++i) {
        float y = start_y - (float)i * row_step;
        if (left_col[i].key == NULL) {
            Vec2f p = vec2f(left_x, y);
            free_glyph_atlas_render_line_sized(atlas_ptr, sr_ptr, left_col[i].desc, strlen(left_col[i].desc), &p, hex_to_vec4f(0x73C936FF));
        } else if (left_col[i].key[0] != '\0') {
            Vec2f pk = vec2f(left_x, y);
            Vec2f pd = vec2f(left_x + left_key_w + key_gap, y);
            free_glyph_atlas_render_line_sized(atlas_ptr, sr_ptr, left_col[i].key, strlen(left_col[i].key), &pk, hex_to_vec4f(0xFFDD33FF));
            free_glyph_atlas_render_line_sized(atlas_ptr, sr_ptr, left_col[i].desc, strlen(left_col[i].desc), &pd, hex_to_vec4f(0xE4E4EFFF));
        }
    }

    // Render right column
    for (size_t i = 0; i < right_cnt; ++i) {
        float y = start_y - (float)i * row_step;
        if (right_col[i].key == NULL) {
            Vec2f p = vec2f(right_x, y);
            free_glyph_atlas_render_line_sized(atlas_ptr, sr_ptr, right_col[i].desc, strlen(right_col[i].desc), &p, hex_to_vec4f(0x96A6C8FF));
        } else if (right_col[i].key[0] != '\0') {
            Vec2f pk = vec2f(right_x, y);
            Vec2f pd = vec2f(right_x + right_key_w + key_gap, y);
            free_glyph_atlas_render_line_sized(atlas_ptr, sr_ptr, right_col[i].key, strlen(right_col[i].key), &pk, hex_to_vec4f(0xFFDD33FF));
            free_glyph_atlas_render_line_sized(atlas_ptr, sr_ptr, right_col[i].desc, strlen(right_col[i].desc), &pd, hex_to_vec4f(0xE4E4EFFF));
        }
    }

    // Footer navigation hint
    Vec2f fpos = vec2f(left_x, bottom + 34.0f);
    free_glyph_atlas_render_line_sized(atlas_ptr, sr_ptr, footer, strlen(footer), &fpos, hex_to_vec4f(0x8892A8FF));
    simple_renderer_flush(sr_ptr);

    sr_ptr->camera_pos   = saved_pos;
    sr_ptr->camera_shake = saved_shake;
    sr_ptr->camera_scale = saved_scale;
}

static void spell_recheck_now(void)
{
    bool is_plain = (editor.lang == NULL) || ((editor.lang->flags & LANG_FLAG_PLAIN_TEXT) != 0);
    spell_recheck_tokens(&spell, editor.data.items, editor.data.count,
                         editor.tokens.items, editor.tokens.count,
                         is_plain, &atlas);
}

static void spell_popup_open_for_span(const Spell_Span *sp)
{
    if (!sp || sp->end > editor.data.count || sp->begin >= sp->end) {
        spell_popup.active = false;
        return;
    }

    size_t wlen = sp->end - sp->begin;
    if (wlen >= SPELL_MAX_WORD_BYTES) wlen = SPELL_MAX_WORD_BYTES - 1;
    memcpy(spell_popup.original, editor.data.items + sp->begin, wlen);
    spell_popup.original[wlen] = '\0';

    spell_popup.span_begin = sp->begin;
    spell_popup.span_end = sp->end;
    spell_popup.suggestions_count = spell_suggest(
        &spell, spell_popup.original, wlen, spell_popup.suggestions);
    spell_popup.active = true;

    // Highlight the misspelled word in the editor
    editor.selection = true;
    editor.select_begin = sp->begin;
    editor.cursor = sp->end;
    editor.scroll_y = 0.0f;
}

static void spell_jump_next_and_open(SDL_Window *window)
{
    if (!spell_is_active(&spell)) {
        spell_set_mode(&spell, SPELL_MODE_PT_BR);
        update_window_title(window, &editor, &fx, &ht);
    }
    spell_recheck_now();
    const Spell_Span *next = spell_next_span(&spell, editor.cursor);
    if (next) {
        spell_popup_open_for_span(next);
    } else {
        spell_popup.active = false;
        printf("Spell check: no misspelled words found!\n");
    }
}

static void spell_open_at_cursor(SDL_Window *window)
{
    if (!spell_is_active(&spell)) {
        spell_set_mode(&spell, SPELL_MODE_PT_BR);
        update_window_title(window, &editor, &fx, &ht);
    }
    spell_recheck_now();
    const Spell_Span *sp = spell_span_at(&spell, editor.cursor);
    if (!sp) sp = spell_next_span(&spell, editor.cursor);
    if (sp) {
        spell_popup_open_for_span(sp);
    } else {
        spell_popup.active = false;
        printf("Spell check: no misspelled words found!\n");
    }
}

static void spell_popup_render(int w, int h, Free_Glyph_Atlas *atlas_ptr, Simple_Renderer *sr_ptr)
{
    if (!spell_popup.active || w <= 0 || h <= 0) return;

    char header[128];
    snprintf(header, sizeof(header), "ORTOGRAFIA (%s): \"%s\"",
             spell_mode_name(spell.mode), spell_popup.original);
    const char *footer = "[1-5] Substituir   [A] Adicionar   [I] Ignorar   [N] Próximo   [Esc] Fechar";

    float max_w = measure_cstr_width(atlas_ptr, header);
    float fw = measure_cstr_width(atlas_ptr, footer);
    if (fw > max_w) max_w = fw;

    char row_bufs[SPELL_MAX_SUGGESTIONS][96];
    for (size_t i = 0; i < spell_popup.suggestions_count; ++i) {
        snprintf(row_bufs[i], sizeof(row_bufs[i]), "  [%zu]  %s", i + 1, spell_popup.suggestions[i]);
        float rw = measure_cstr_width(atlas_ptr, row_bufs[i]);
        if (rw > max_w) max_w = rw;
    }

    size_t body_rows = spell_popup.suggestions_count > 0 ? spell_popup.suggestions_count : 1;
    const float pad_x    = 64.0f;
    const float row_step = 76.0f;
    const float card_w   = max_w + 2.0f * pad_x;
    const float card_h   = 136.0f + (float)body_rows * row_step + 110.0f;

    Vec2f saved_pos = sr_ptr->camera_pos;
    Vec2f saved_shake = sr_ptr->camera_shake;
    float saved_scale = sr_ptr->camera_scale;

    float scale_x = ((float)w * 0.88f) / card_w;
    float scale_y = ((float)h * 0.55f) / card_h;
    float scale = scale_x < scale_y ? scale_x : scale_y;
    if (scale < 0.12f) scale = 0.12f;
    if (scale > 0.50f) scale = 0.50f;

    sr_ptr->resolution = vec2f((float)w, (float)h);
    sr_ptr->camera_pos = vec2f(0.0f, 0.0f);
    sr_ptr->camera_shake = vec2fs(0.0f);
    sr_ptr->camera_scale = scale;

    float left   = -card_w * 0.5f;
    float bottom = -((float)h / (2.0f * scale)) + 48.0f;
    float top    = bottom + card_h;

    simple_renderer_set_shader(sr_ptr, SHADER_FOR_COLOR);
    simple_renderer_solid_rect(sr_ptr, vec2f(left, bottom), vec2f(card_w, card_h), hex_to_vec4f(0x13151CF5));
    simple_renderer_solid_rect(sr_ptr, vec2f(left, top - 8.0f), vec2f(card_w, 8.0f), hex_to_vec4f(0xFF4B4BFF));
    simple_renderer_solid_rect(sr_ptr, vec2f(left + pad_x, top - 116.0f), vec2f(card_w - 2.0f * pad_x, 3.0f), hex_to_vec4f(0x2A2F3DFF));
    simple_renderer_flush(sr_ptr);

    simple_renderer_set_shader(sr_ptr, SHADER_FOR_TEXT);
    Vec2f hp = vec2f(left + pad_x, top - 88.0f);
    free_glyph_atlas_render_line_sized(atlas_ptr, sr_ptr, header, strlen(header), &hp, hex_to_vec4f(0xFF6B6BFF));

    float y = top - 186.0f;
    if (spell_popup.suggestions_count == 0) {
        const char *none = "  (Nenhuma sugestão encontrada)";
        Vec2f p = vec2f(left + pad_x, y);
        free_glyph_atlas_render_line_sized(atlas_ptr, sr_ptr, none, strlen(none), &p, hex_to_vec4f(0x8892A8FF));
    } else {
        for (size_t i = 0; i < spell_popup.suggestions_count; ++i) {
            Vec2f p = vec2f(left + pad_x, y - (float)i * row_step);
            free_glyph_atlas_render_line_sized(atlas_ptr, sr_ptr, row_bufs[i], strlen(row_bufs[i]), &p, hex_to_vec4f(0xFFDD33FF));
        }
    }

    Vec2f fp = vec2f(left + pad_x, bottom + 36.0f);
    free_glyph_atlas_render_line_sized(atlas_ptr, sr_ptr, footer, strlen(footer), &fp, hex_to_vec4f(0x96A6C8FF));
    simple_renderer_flush(sr_ptr);

    sr_ptr->camera_pos = saved_pos;
    sr_ptr->camera_shake = saved_shake;
    sr_ptr->camera_scale = saved_scale;
}

static void find_on_query_changed(Editor *ed)
{
    if (ed->search.count == 0) {
        ed->selection = false;
        editor_search_update_stats(ed);
        return;
    }

    // Stay on current match if it still matches the updated query
    size_t anchor = ed->cursor;
    if (editor_has_selection(ed)) {
        size_t dummy = 0;
        editor_selection_range(ed, &anchor, &dummy);
    }
    if (editor_search_matches_at(ed, anchor)) {
        ed->select_begin = anchor;
        ed->cursor = anchor + ed->search.count;
        ed->selection = true;
        ed->scroll_y = 0.0f;
        editor_search_update_stats(ed);
    } else {
        editor_find_next(ed, true);
    }
}

static void find_replace_render(const Editor *ed, int w, int h, Free_Glyph_Atlas *atlas_ptr, Simple_Renderer *sr_ptr)
{
    if (!ed->searching || w <= 0 || h <= 0) return;

    Vec2f saved_pos = sr_ptr->camera_pos;
    Vec2f saved_shake = sr_ptr->camera_shake;
    float saved_scale = sr_ptr->camera_scale;

    sr_ptr->resolution = vec2f((float)w, (float)h);
    sr_ptr->camera_pos = vec2f((float)w, -(float)h);
    sr_ptr->camera_shake = vec2fs(0.0f);
    sr_ptr->camera_scale = 0.5f;

    bool show_repl = ed->search_replace_mode;
    float bar_h  = show_repl ? 212.0f : 136.0f;
    float bar_y  = -2.0f * (float)h;
    float full_w = 2.0f * (float)w;

    float find_y = show_repl ? (bar_y + 132.0f) : (bar_y + 58.0f);
    float repl_y = bar_y + 56.0f;

    // Background panel, active-row highlight, and accent top border
    simple_renderer_set_shader(sr_ptr, SHADER_FOR_COLOR);
    simple_renderer_solid_rect(sr_ptr, vec2f(0.0f, bar_y), vec2f(full_w, bar_h), hex_to_vec4f(0x101218F2));
    simple_renderer_solid_rect(sr_ptr, vec2f(0.0f, bar_y + bar_h - 4.0f), vec2f(full_w, 4.0f), hex_to_vec4f(0xFFDD33FF));
    if (show_repl) {
        float active_row_y = ed->search_focus_replace ? (repl_y - 10.0f) : (find_y - 10.0f);
        simple_renderer_solid_rect(sr_ptr, vec2f(0.0f, active_row_y), vec2f(full_w, 72.0f), hex_to_vec4f(0x1E222EFF));
    }
    simple_renderer_flush(sr_ptr);

    simple_renderer_set_shader(sr_ptr, SHADER_FOR_TEXT);

    // Row 1: FIND
    const char *find_lbl = "FIND > ";
    Vec2f fpos = vec2f(28.0f, find_y);
    free_glyph_atlas_render_line_sized(atlas_ptr, sr_ptr, find_lbl, strlen(find_lbl), &fpos,
                                       ed->search_focus_replace ? hex_to_vec4f(0x8892A8FF) : hex_to_vec4f(0xFFDD33FF));
    if (ed->search.count > 0) {
        free_glyph_atlas_render_line_sized(atlas_ptr, sr_ptr, ed->search.items, ed->search.count, &fpos, hex_to_vec4f(0xE4E4EFFF));
    } else {
        const char *fhint = "type text to find...";
        Vec2f hp = fpos;
        free_glyph_atlas_render_line_sized(atlas_ptr, sr_ptr, fhint, strlen(fhint), &hp, hex_to_vec4f(0x666C7DFF));
    }

    // Match counter + case badge on the right side of Row 1
    char status[64];
    if (ed->search.count > 0) {
        snprintf(status, sizeof(status), "%zu/%zu  [%s]",
                 ed->search_current_match, ed->search_matches_count,
                 ed->search_case_sensitive ? "Aa" : "aa");
    } else {
        snprintf(status, sizeof(status), "[%s]", ed->search_case_sensitive ? "Aa" : "aa");
    }
    float st_w = measure_cstr_width(atlas_ptr, status);
    Vec2f st_pos = vec2f(full_w - st_w - 32.0f, find_y);
    Vec4f st_col = (ed->search.count > 0 && ed->search_matches_count == 0)
        ? hex_to_vec4f(0xFF6B6BFF)
        : hex_to_vec4f(0x73C936FF);
    free_glyph_atlas_render_line_sized(atlas_ptr, sr_ptr, status, strlen(status), &st_pos, st_col);

    // Row 2: REPLACE (when in Find & Replace mode)
    Vec2f rpos = vec2f(28.0f, repl_y);
    if (show_repl) {
        const char *repl_lbl = "REPL > ";
        free_glyph_atlas_render_line_sized(atlas_ptr, sr_ptr, repl_lbl, strlen(repl_lbl), &rpos,
                                           ed->search_focus_replace ? hex_to_vec4f(0xFFDD33FF) : hex_to_vec4f(0x8892A8FF));
        if (ed->replace.count > 0) {
            free_glyph_atlas_render_line_sized(atlas_ptr, sr_ptr, ed->replace.items, ed->replace.count, &rpos, hex_to_vec4f(0xE4E4EFFF));
        } else {
            const char *rhint = "replacement text...";
            Vec2f hp = rpos;
            free_glyph_atlas_render_line_sized(atlas_ptr, sr_ptr, rhint, strlen(rhint), &hp, hex_to_vec4f(0x666C7DFF));
        }
    }

    // Bottom hint bar (compact)
    const char *hint = show_repl
        ? "[Enter] Replace/Next  [Ctrl+Enter / Alt+A] Replace All  [Tab] Field  [Alt+C] Case  [Esc] Close"
        : "[Enter / Shift+Enter] Next / Prev  [Tab / Ctrl+H] Replace  [Alt+C] Case  [Esc] Close";
    Vec2f hint_pos = vec2f(28.0f, bar_y + 10.0f);
    free_glyph_atlas_render_line_sized(atlas_ptr, sr_ptr, hint, strlen(hint), &hint_pos, hex_to_vec4f(0x788298FF));
    simple_renderer_flush(sr_ptr);

    // Blinking caret on active field
    if ((SDL_GetTicks() / 500) % 2 == 0) {
        Vec2f caret = (show_repl && ed->search_focus_replace) ? rpos : fpos;
        float caret_y = (show_repl && ed->search_focus_replace) ? (repl_y - 6.0f) : (find_y - 6.0f);
        simple_renderer_set_shader(sr_ptr, SHADER_FOR_COLOR);
        simple_renderer_solid_rect(sr_ptr, vec2f(caret.x + 2.0f, caret_y), vec2f(6.0f, 58.0f), hex_to_vec4f(0xFFDD33FF));
        simple_renderer_flush(sr_ptr);
    }

    sr_ptr->camera_pos = saved_pos;
    sr_ptr->camera_shake = saved_shake;
    sr_ptr->camera_scale = saved_scale;
}

static void save_current_config(SDL_Window *window)
{
    App_Config cfg;
    config_defaults(&cfg);
    cfg.fx_mask       = fx.enabled_mask;
    cfg.fx_intensity  = fx.intensity;
    cfg.sound_enabled = audio_is_enabled(&audio);
    cfg.spell_mode    = spell.mode;
    cfg.word_wrap     = editor.word_wrap;
    cfg.wrap_cols     = editor.wrap_cols > 0 ? editor.wrap_cols : 80;
    cfg.show_hidden   = fb.show_hidden;
    cfg.hacker_chunk  = ht.chunk_size;
    if (window) {
        Uint32 flags = SDL_GetWindowFlags(window);
        cfg.fullscreen = (flags & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_FULLSCREEN_DESKTOP)) != 0;
    }
    config_save(&cfg);
}

static void apply_config_to_runtime(const App_Config *cfg, SDL_Window *window)
{
    fx.enabled_mask = cfg->fx_mask;
    fx_set_intensity(&fx, cfg->fx_intensity);
    audio_set_volume(&audio, fx.intensity * 0.50f);
    audio_set_enabled(&audio, cfg->sound_enabled);
    spell_set_mode(&spell, cfg->spell_mode);
    editor_set_word_wrap(&editor, cfg->word_wrap, cfg->wrap_cols);
    ht_set_chunk_size(&ht, cfg->hacker_chunk);
    if (fb.show_hidden != cfg->show_hidden) {
        fb_toggle_hidden(&fb);
    }
    if (window) {
        SDL_SetWindowFullscreen(window, cfg->fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
    }
}

static void reset_to_defaults(SDL_Window *window)
{
    App_Config cfg;
    config_reset(&cfg);
    apply_config_to_runtime(&cfg, window);
    spell_popup.active = false;
    update_window_title(window, &editor, &fx, &ht);
    printf("Preferences reset to factory defaults!\n");
}

int main(int argc, char **argv)
{
    Errno err;

    const char *file_path_arg = NULL;
    const char *lang_arg = NULL;
    const char *fx_arg = NULL;
    const char *hacker_file_arg = NULL;
    const char *hacker_dir_arg = NULL;
    const char *hacker_auto_arg = NULL;
    int hacker_chunk_arg = -1;
    float fx_intensity_arg = -1.0f;
    int sound_arg = -1; // -1 = use saved config, 0 = off, 1 = on
    const char *spell_arg = NULL;
    int wrap_arg = -1; // -1 = use saved config, 1 = on
    size_t wrap_cols_arg = 0;
    bool fullscreen_arg = false;
    bool reset_config_arg = false;

    fx_init(&fx);
    ht_init(&ht);
    spell_init(&spell);
    md_init(&md_preview);

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            print_usage(argv[0]);
            return 0;
        } else if (strcmp(argv[i], "--list-langs") == 0) {
            print_languages();
            return 0;
        } else if (strcmp(argv[i], "-l") == 0 || strcmp(argv[i], "--lang") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "ERROR: %s requires a language name\n", argv[i]);
                return 1;
            }
            lang_arg = argv[++i];
        } else if (strncmp(argv[i], "--lang=", 7) == 0) {
            lang_arg = argv[i] + 7;
        } else if (strcmp(argv[i], "--fx") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "ERROR: --fx requires a comma-separated list (e.g. all, none, glitch,crt,pulse,decrypt)\n");
                return 1;
            }
            fx_arg = argv[++i];
        } else if (strncmp(argv[i], "--fx=", 5) == 0) {
            fx_arg = argv[i] + 5;
        } else if (strcmp(argv[i], "--fx-intensity") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "ERROR: --fx-intensity requires a float value (0.25..2.0)\n");
                return 1;
            }
            fx_intensity_arg = (float)atof(argv[++i]);
        } else if (strncmp(argv[i], "--fx-intensity=", 15) == 0) {
            fx_intensity_arg = (float)atof(argv[i] + 15);
        } else if (strcmp(argv[i], "--sound") == 0) {
            sound_arg = 1;
        } else if (strcmp(argv[i], "--no-sound") == 0) {
            sound_arg = 0;
        } else if (strcmp(argv[i], "--spell") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "ERROR: --spell requires a mode (off, pt_BR, en_US, both)\n");
                return 1;
            }
            spell_arg = argv[++i];
        } else if (strncmp(argv[i], "--spell=", 8) == 0) {
            spell_arg = argv[i] + 8;
        } else if (strcmp(argv[i], "--wrap") == 0) {
            wrap_arg = 1;
            if (i + 1 < argc && argv[i + 1][0] >= '0' && argv[i + 1][0] <= '9') {
                wrap_cols_arg = (size_t)atoi(argv[++i]);
            }
        } else if (strncmp(argv[i], "--wrap=", 7) == 0) {
            wrap_arg = 1;
            wrap_cols_arg = (size_t)atoi(argv[i] + 7);
        } else if (strcmp(argv[i], "--fullscreen") == 0) {
            fullscreen_arg = true;
        } else if (strcmp(argv[i], "--reset-config") == 0) {
            reset_config_arg = true;
        } else if (strcmp(argv[i], "--hacker-file") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "ERROR: --hacker-file requires a file path\n");
                return 1;
            }
            hacker_file_arg = argv[++i];
        } else if (strncmp(argv[i], "--hacker-file=", 14) == 0) {
            hacker_file_arg = argv[i] + 14;
        } else if (strcmp(argv[i], "--hacker-dir") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "ERROR: --hacker-dir requires a directory path\n");
                return 1;
            }
            hacker_dir_arg = argv[++i];
        } else if (strncmp(argv[i], "--hacker-dir=", 13) == 0) {
            hacker_dir_arg = argv[i] + 13;
        } else if (strcmp(argv[i], "--hacker") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "ERROR: --hacker requires a file or directory path\n");
                return 1;
            }
            hacker_auto_arg = argv[++i];
        } else if (strncmp(argv[i], "--hacker=", 9) == 0) {
            hacker_auto_arg = argv[i] + 9;
        } else if (strcmp(argv[i], "--hacker-chunk") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "ERROR: --hacker-chunk requires an integer (1..16)\n");
                return 1;
            }
            hacker_chunk_arg = atoi(argv[++i]);
        } else if (strncmp(argv[i], "--hacker-chunk=", 15) == 0) {
            hacker_chunk_arg = atoi(argv[i] + 15);
        } else if (argv[i][0] == '-') {
            fprintf(stderr, "ERROR: Unknown option `%s`\n", argv[i]);
            print_usage(argv[0]);
            return 1;
        } else {
            file_path_arg = argv[i];
        }
    }

    // Load persistent user config (or reset if --reset-config was passed)
    App_Config saved_cfg;
    if (reset_config_arg) {
        config_reset(&saved_cfg);
        printf("Configuration reset to factory defaults.\n");
    } else {
        config_load(&saved_cfg);
    }

    // Apply saved config first, then let explicit CLI flags override for this session
    fx.enabled_mask = saved_cfg.fx_mask;
    fx_set_intensity(&fx, saved_cfg.fx_intensity);
    spell_set_mode(&spell, saved_cfg.spell_mode);
    editor.word_wrap = saved_cfg.word_wrap;
    editor.wrap_cols = saved_cfg.wrap_cols;
    ht_set_chunk_size(&ht, saved_cfg.hacker_chunk);
    fb.show_hidden = saved_cfg.show_hidden;
    bool start_sound = saved_cfg.sound_enabled;
    bool start_fullscreen = saved_cfg.fullscreen;

    if (hacker_chunk_arg > 0) {
        ht_set_chunk_size(&ht, (size_t)hacker_chunk_arg);
    }

    if (hacker_auto_arg != NULL) {
        File_Type ft = FT_OTHER;
        err = type_of_file(hacker_auto_arg, &ft);
        if (err != 0) {
            fprintf(stderr, "ERROR: Could not inspect `%s`: %s\n", hacker_auto_arg, strerror(err));
            return 1;
        }
        if (ft == FT_DIRECTORY) {
            hacker_dir_arg = hacker_auto_arg;
        } else if (ft == FT_REGULAR) {
            hacker_file_arg = hacker_auto_arg;
        } else {
            fprintf(stderr, "ERROR: `%s` is neither a regular file nor a directory\n", hacker_auto_arg);
            return 1;
        }
    }

    if (fx_arg != NULL) {
        if (!fx_parse_spec(&fx, fx_arg)) {
            fprintf(stderr, "ERROR: Invalid --fx value `%s`. Expected comma-separated: all, none, glitch, crt, pulse, decrypt, flames\n", fx_arg);
            return 1;
        }
    }
    if (fx_intensity_arg > 0.0f) {
        fx_set_intensity(&fx, fx_intensity_arg);
    }
    if (sound_arg >= 0) {
        start_sound = (sound_arg != 0);
    }
    if (spell_arg != NULL) {
        Spell_Mode sm = SPELL_MODE_OFF;
        if (!spell_parse_mode(spell_arg, &sm)) {
            fprintf(stderr, "ERROR: Invalid --spell mode `%s`. Expected: off, pt_BR, en_US, both\n", spell_arg);
            return 1;
        }
        spell_set_mode(&spell, sm);
    }
    if (wrap_arg > 0) {
        editor.word_wrap = true;
        if (wrap_cols_arg > 0) editor.wrap_cols = wrap_cols_arg;
    }
    if (fullscreen_arg) {
        start_fullscreen = true;
    }

    if (lang_arg != NULL) {
        const Language_Spec *forced = language_find_by_name(lang_arg);
        if (forced == NULL) {
            fprintf(stderr, "ERROR: Unknown language `%s`. Use --list-langs to see supported languages.\n", lang_arg);
            return 1;
        }
        editor.lang = forced;
        editor.lang_override = true;
    } else {
        editor.lang = language_plain();
    }

    FT_Library library = {0};

    FT_Error error = FT_Init_FreeType(&library);
    if (error) {
        fprintf(stderr, "ERROR: Could not initialize FreeType2 library\n");
        return 1;
    }

    // TODO: users should be able to customize the font
    char font_file_path[1024];
    if (!resolve_asset_path("fonts/iosevka-regular.ttf", font_file_path, sizeof(font_file_path))) {
        fprintf(stderr, "ERROR: Could not locate font asset `fonts/iosevka-regular.ttf` (searched CWD, executable dir, ~/.local/share/ded, /usr/local/share/ded, /usr/share/ded)\n");
        return 1;
    }

    FT_Face face;
    error = FT_New_Face(library, font_file_path, 0, &face);
    if (error == FT_Err_Unknown_File_Format) {
        fprintf(stderr, "ERROR: `%s` has an unknown format\n", font_file_path);
        return 1;
    } else if (error) {
        fprintf(stderr, "ERROR: Could not load file `%s`\n", font_file_path);
        return 1;
    }

    FT_UInt pixel_size = FREE_GLYPH_FONT_SIZE;
    error = FT_Set_Pixel_Sizes(face, 0, pixel_size);
    if (error) {
        fprintf(stderr, "ERROR: Could not set pixel size to %u\n", pixel_size);
        return 1;
    }

    if (hacker_dir_arg != NULL) {
        err = ht_load_dir(&ht, hacker_dir_arg);
        if (err != 0) {
            fprintf(stderr, "ERROR: Could not scan directory `%s` for Hacker Typer: %s\n",
                    hacker_dir_arg, strerror(err));
            return 1;
        }
        ht.active = true;
        printf("Hacker Typer: loaded %zu file(s) from `%s` (chunk=%zu)\n",
               ht.queue.count, hacker_dir_arg, ht.chunk_size);
    } else if (hacker_file_arg != NULL) {
        err = ht_load_file(&ht, hacker_file_arg);
        if (err != 0) {
            fprintf(stderr, "ERROR: Could not load file `%s` for Hacker Typer: %s\n",
                    hacker_file_arg, strerror(err));
            return 1;
        }
        ht.active = true;
        printf("Hacker Typer: loaded `%s` (chunk=%zu)\n", hacker_file_arg, ht.chunk_size);
    } else if (file_path_arg != NULL) {
        err = editor_load_from_file(&editor, file_path_arg);
        if (err != 0) {
            fprintf(stderr, "ERROR: Could not read file %s: %s\n", file_path_arg, strerror(err));
            return 1;
        }
    }

    const char *dir_path = ".";
    err = fb_open_dir(&fb, dir_path);
    if (err != 0) {
        fprintf(stderr, "ERROR: Could not read directory %s: %s\n", dir_path, strerror(err));
        return 1;
    }

    if (SDL_Init(SDL_INIT_VIDEO) < 0) {
        fprintf(stderr, "ERROR: Could not initialize SDL: %s\n", SDL_GetError());
        return 1;
    }

    audio_init(&audio);
    audio_set_enabled(&audio, start_sound);
    audio_set_volume(&audio, fx.intensity * 0.50f);

    SDL_Window *window =
        SDL_CreateWindow("ded",
                         0, 0,
                         SCREEN_WIDTH, SCREEN_HEIGHT,
                         SDL_WINDOW_RESIZABLE | SDL_WINDOW_OPENGL);
    if (window == NULL) {
        fprintf(stderr, "ERROR: Could not create SDL window: %s\n", SDL_GetError());
        return 1;
    }

    if (start_fullscreen) {
        SDL_SetWindowFullscreen(window, SDL_WINDOW_FULLSCREEN_DESKTOP);
    }

    {
        SDL_Surface *icon_surface = SDL_CreateRGBSurfaceWithFormatFrom(
            (void *)app_icon_rgba,
            APP_ICON_WIDTH,
            APP_ICON_HEIGHT,
            32,
            APP_ICON_WIDTH * 4,
            SDL_PIXELFORMAT_RGBA32);
        if (icon_surface != NULL) {
            SDL_SetWindowIcon(window, icon_surface);
            SDL_FreeSurface(icon_surface);
        }
    }

    {
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);

        int major;
        int minor;
        SDL_GL_GetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, &major);
        SDL_GL_GetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, &minor);
        printf("GL version %d.%d\n", major, minor);
    }

    SDL_GLContext gl_context = SDL_GL_CreateContext(window);
    if (gl_context == NULL) {
        fprintf(stderr, "ERROR: Could not create OpenGL context: %s\n", SDL_GetError());
        return 1;
    }

    GLenum glewErr = glewInit();
    if (GLEW_OK != glewErr) {
        fprintf(stderr, "ERROR: Could not initialize GLEW: %s\n", glewGetErrorString(glewErr));
        return 1;
    }

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    if (GLEW_ARB_debug_output) {
        glEnable(GL_DEBUG_OUTPUT);
        glDebugMessageCallback(MessageCallback, 0);
    } else {
        fprintf(stderr, "WARNING: GLEW_ARB_debug_output is not available");
    }

    simple_renderer_init(&sr);
    free_glyph_atlas_init(&atlas, face);

    editor.atlas = &atlas;
    if (ht.active) {
        ht_begin_current_file_in_editor(window, SDL_GetTicks());
    } else {
        editor_retokenize(&editor);
        if (file_path_arg != NULL) {
            fx_on_file_open(&fx, SDL_GetTicks());
        }
        update_window_title(window, &editor, &fx, &ht);
    }

    bool quit = false;
    bool file_browser = false;
    bool mouse_selecting = false;
    bool prev_dirty = editor.dirty;
    uint64_t last_spell_version = 0;
    while (!quit) {
        const Uint32 start = SDL_GetTicks();
        SDL_Event event = {0};
        while (SDL_PollEvent(&event)) {
            switch (event.type) {
            case SDL_QUIT: {
                quit = true;
            }
            break;

            case SDL_KEYDOWN: {
                if (event.key.keysym.sym == SDLK_q && (event.key.keysym.mod & KMOD_CTRL)) {
                    quit = true;
                    break;
                }
                if (event.key.keysym.sym == SDLK_RETURN && (event.key.keysym.mod & KMOD_ALT)) {
                    Uint32 flags = SDL_GetWindowFlags(window);
                    bool is_fs = (flags & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_FULLSCREEN_DESKTOP)) != 0;
                    SDL_SetWindowFullscreen(window, is_fs ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
                    save_current_config(window);
                    break;
                }
                if (event.key.keysym.sym == SDLK_r &&
                    (event.key.keysym.mod & KMOD_CTRL) &&
                    (event.key.keysym.mod & KMOD_SHIFT)) {
                    reset_to_defaults(window);
                    break;
                }
                if (event.key.keysym.sym == SDLK_F1) {
                    show_help_overlay = !show_help_overlay;
                    break;
                }
                if (show_help_overlay) {
                    SDL_Keycode sym = event.key.keysym.sym;
                    if (sym == SDLK_ESCAPE) {
                        show_help_overlay = false;
                    } else if (sym == SDLK_RIGHT || sym == SDLK_PAGEDOWN || sym == SDLK_TAB) {
                        help_overlay_page = (help_overlay_page + 1) % HELP_OVERLAY_PAGES;
                    } else if (sym == SDLK_LEFT || sym == SDLK_PAGEUP) {
                        help_overlay_page = (help_overlay_page + HELP_OVERLAY_PAGES - 1) % HELP_OVERLAY_PAGES;
                    } else if (sym == SDLK_1) {
                        help_overlay_page = 0;
                    } else if (sym == SDLK_2) {
                        help_overlay_page = 1;
                    }
                    break;
                }
                if (spell_popup.active) {
                    SDL_Keycode sym = event.key.keysym.sym;
                    if (sym == SDLK_ESCAPE) {
                        spell_popup.active = false;
                    } else if (sym >= SDLK_1 && sym <= SDLK_5) {
                        size_t idx = (size_t)(sym - SDLK_1);
                        if (idx < spell_popup.suggestions_count) {
                            editor.selection = true;
                            editor.select_begin = spell_popup.span_begin;
                            editor.cursor = spell_popup.span_end;
                            editor_insert_buf(&editor, spell_popup.suggestions[idx],
                                              strlen(spell_popup.suggestions[idx]));
                            spell_popup.active = false;
                            spell_recheck_now();
                            last_spell_version = editor.edit_version;
                        }
                    } else if (sym == SDLK_a) {
                        spell_add_user_word(&spell, spell_popup.original, strlen(spell_popup.original));
                        spell_popup.active = false;
                        spell_recheck_now();
                    } else if (sym == SDLK_i) {
                        spell_ignore_word(&spell, spell_popup.original, strlen(spell_popup.original));
                        spell_popup.active = false;
                        spell_recheck_now();
                    } else if (sym == SDLK_n || (sym == SDLK_F7 && (event.key.keysym.mod & KMOD_SHIFT))) {
                        spell_jump_next_and_open(window);
                    }
                    break;
                }
                if (md_preview.active) {
                    const SDL_Keymod mod = (SDL_Keymod)event.key.keysym.mod;
                    const bool alt  = (mod & KMOD_ALT) != 0;
                    const bool ctrl = (mod & KMOD_CTRL) != 0;
                    switch (event.key.keysym.sym) {
                    case SDLK_ESCAPE: {
                        md_preview.active = false;
                        update_window_title(window, &editor, &fx, &ht);
                    } break;

                    case SDLK_m: {
                        if (alt) {
                            md_preview.active = false;
                            update_window_title(window, &editor, &fx, &ht);
                        }
                    } break;

                    case SDLK_q: {
                        if (ctrl) quit = true;
                    } break;

                    case SDLK_UP:       md_scroll_by(&md_preview, -180.0f); break;
                    case SDLK_DOWN:     md_scroll_by(&md_preview,  180.0f); break;
                    case SDLK_PAGEUP:   md_scroll_by(&md_preview, -900.0f); break;
                    case SDLK_PAGEDOWN: md_scroll_by(&md_preview,  900.0f); break;
                    case SDLK_HOME:     md_scroll_to_top(&md_preview);      break;
                    case SDLK_END:      md_scroll_to_bottom(&md_preview);   break;

                    case SDLK_F5: {
                        simple_renderer_reload_shaders(&sr);
                    } break;

                    case SDLK_F7: {
                        fx_toggle(&fx, FX_GLITCH);
                        update_window_title(window, &editor, &fx, &ht);
                    } break;

                    case SDLK_F8: {
                        fx_toggle(&fx, FX_CRT_GLOW);
                        update_window_title(window, &editor, &fx, &ht);
                    } break;

                    default:
                        break;
                    }
                    break;
                }
                if (path_prompt.active) {
                    const SDL_Keymod mod = (SDL_Keymod)event.key.keysym.mod;
                    const bool ctrl = (mod & KMOD_CTRL) != 0;
                    switch (event.key.keysym.sym) {
                    case SDLK_ESCAPE: {
                        path_prompt_close();
                    } break;

                    case SDLK_RETURN: {
                        // Null-terminate a temporary copy and submit prompt
                        String_Builder submitted = {0};
                        sb_append_buf(&submitted, path_prompt.input.items, path_prompt.input.count);
                        sb_append_null(&submitted);
                        bool ok = false;
                        if (path_prompt.mode == PROMPT_SAVE_AS) {
                            ok = save_as_from_prompt(window, submitted.items, &path_prompt.error);
                        } else {
                            ok = ht_start_from_path(window, submitted.items, SDL_GetTicks(), &path_prompt.error);
                            if (ok) file_browser = false;
                        }
                        if (ok) {
                            path_prompt_close();
                        }
                        free(submitted.items);
                    } break;

                    case SDLK_BACKSPACE: {
                        path_prompt.error.count = 0;
                        if (ctrl) {
                            while (path_prompt.input.count > 0 &&
                                   path_prompt.input.items[path_prompt.input.count - 1] == '/') {
                                path_prompt.input.count -= 1;
                            }
                            while (path_prompt.input.count > 0 &&
                                   path_prompt.input.items[path_prompt.input.count - 1] != '/') {
                                path_prompt.input.count = utf8_prev_offset(path_prompt.input.items, path_prompt.input.count);
                            }
                        } else if (path_prompt.input.count > 0) {
                            path_prompt.input.count = utf8_prev_offset(path_prompt.input.items, path_prompt.input.count);
                        }
                    } break;

                    case SDLK_u: {
                        if (ctrl) {
                            path_prompt.input.count = 0;
                            path_prompt.error.count = 0;
                        }
                    } break;

                    case SDLK_v: {
                        if (ctrl) {
                            char *clip = SDL_GetClipboardText();
                            if (clip) {
                                for (size_t i = 0; clip[i] != '\0'; ++i) {
                                    if (clip[i] == '\n' || clip[i] == '\r') break;
                                    da_append(&path_prompt.input, clip[i]);
                                }
                                path_prompt.error.count = 0;
                                SDL_free(clip);
                            }
                        }
                    } break;

                    default:
                        break;
                    }
                } else if (file_browser) {
                    const SDL_Keymod mod = (SDL_Keymod)event.key.keysym.mod;
                    const bool shift = (mod & KMOD_SHIFT) != 0;
                    switch (event.key.keysym.sym) {
                    case SDLK_F3:
                    case SDLK_ESCAPE: {
                        file_browser = false;
                    }
                    break;

                    case SDLK_F4: {
                        Uint32 now = SDL_GetTicks();
                        const char *target_path = NULL;
                        if (shift) {
                            // Shift+F4: run Hacker Typer on the entire current directory
                            target_path = fb.dir_path.items;
                        } else if (fb.cursor < fb.files.count) {
                            const char *entry = fb.files.items[fb.cursor];
                            if (strcmp(entry, "..") == 0 || strcmp(entry, ".") == 0) {
                                target_path = fb.dir_path.items;
                            } else {
                                target_path = fb_file_path(&fb);
                            }
                        }
                        if (target_path && ht_start_from_path(window, target_path, now, NULL)) {
                            file_browser = false;
                        }
                    }
                    break;

                    case SDLK_h: {
                        if (event.key.keysym.mod & KMOD_CTRL) {
                            err = fb_toggle_hidden(&fb);
                            if (err != 0) {
                                flash_error("Could not reload directory: %s", strerror(err));
                            }
                        }
                    }
                    break;

                    case SDLK_PERIOD: {
                        err = fb_toggle_hidden(&fb);
                        if (err != 0) {
                            flash_error("Could not reload directory: %s", strerror(err));
                        }
                    }
                    break;

                    case SDLK_UP: {
                        if (fb.cursor > 0) fb.cursor -= 1;
                    }
                    break;

                    case SDLK_DOWN: {
                        if (fb.cursor + 1 < fb.files.count) fb.cursor += 1;
                    }
                    break;

                    case SDLK_RETURN: {
                        const char *file_path = fb_file_path(&fb);
                        if (file_path) {
                            File_Type ft;
                            err = type_of_file(file_path, &ft);
                            if (err != 0) {
                                flash_error("Could not determine type of file %s: %s", file_path, strerror(err));
                            } else {
                                switch (ft) {
                                case FT_DIRECTORY: {
                                    err = fb_change_dir(&fb);
                                    if (err != 0) {
                                        flash_error("Could not change directory to %s: %s", file_path, strerror(err));
                                    }
                                }
                                break;

                                case FT_REGULAR: {
                                    // TODO: before opening a new file make sure you don't have unsaved changes
                                    // And if you do, annoy the user about it. (just like all the other editors do)
                                    err = editor_load_from_file(&editor, file_path);
                                    if (err != 0) {
                                        flash_error("Could not open file %s: %s", file_path, strerror(err));
                                    } else {
                                        ht.active = false;
                                        ht.initialized = false;
                                        editor.undo_disabled = false;
                                        fx_on_file_open(&fx, SDL_GetTicks());
                                        update_window_title(window, &editor, &fx, &ht);
                                        file_browser = false;
                                    }
                                }
                                break;

                                case FT_OTHER: {
                                    flash_error("%s is neither a regular file nor a directory. We can't open it.", file_path);
                                }
                                break;

                                default:
                                    UNREACHABLE("unknown File_Type");
                                }
                            }
                        }
                    }
                    break;
                    }
                } else if (ht.active) {
                    Uint32 now = SDL_GetTicks();
                    switch (event.key.keysym.sym) {
                    case SDLK_ESCAPE: {
                        quit = true;
                    } break;

                    case SDLK_q: {
                        if (event.key.keysym.mod & KMOD_CTRL) {
                            quit = true;
                        }
                    } break;

                    case SDLK_F3: {
                        file_browser = true;
                    } break;

                    case SDLK_F4: {
                        if (event.key.keysym.mod & KMOD_SHIFT) {
                            path_prompt_open(PROMPT_HACKER_PATH);
                        } else {
                            ht_toggle_mode(window, now);
                        }
                    } break;

                    case SDLK_F5: {
                        simple_renderer_reload_shaders(&sr);
                    } break;

                    case SDLK_F6: {
                        cycle_editor_language(&editor, window, &fx, &ht);
                    } break;

                    case SDLK_F7: {
                        fx_toggle(&fx, FX_GLITCH);
                        update_window_title(window, &editor, &fx, &ht);
                    } break;

                    case SDLK_F8: {
                        fx_toggle(&fx, FX_CRT_GLOW);
                        update_window_title(window, &editor, &fx, &ht);
                    } break;

                    case SDLK_F9: {
                        if (event.key.keysym.mod & KMOD_SHIFT) {
                            fx_toggle(&fx, FX_FLAMES);
                        } else {
                            fx_toggle(&fx, FX_CURSOR_PULSE);
                        }
                        update_window_title(window, &editor, &fx, &ht);
                    } break;

                    case SDLK_F10: {
                        fx_toggle(&fx, FX_DECRYPT);
                        update_window_title(window, &editor, &fx, &ht);
                    } break;

                    case SDLK_F11: {
                        fx_adjust_intensity(&fx, -0.25f);
                        audio_set_volume(&audio, fx.intensity * 0.50f);
                        update_window_title(window, &editor, &fx, &ht);
                    } break;

                    case SDLK_F12: {
                        fx_adjust_intensity(&fx, 0.25f);
                        audio_set_volume(&audio, fx.intensity * 0.50f);
                        update_window_title(window, &editor, &fx, &ht);
                    } break;

                    case SDLK_m: {
                        if (event.key.keysym.mod & KMOD_CTRL) {
                            audio_toggle(&audio);
                            if (audio_is_enabled(&audio)) {
                                audio_play(&audio, AUDIO_SOUND_KEY);
                            }
                            printf("Typewriter sound: %s\n", audio_is_enabled(&audio) ? "ON" : "OFF");
                            update_window_title(window, &editor, &fx, &ht);
                        }
                    } break;

                    case SDLK_TAB: {
                        ht_switch_file(window, +1, now);
                    } break;

                    case SDLK_n: {
                        if (event.key.keysym.mod & KMOD_CTRL) {
                            ht_switch_file(window, +1, now);
                        }
                    } break;

                    case SDLK_p: {
                        if (event.key.keysym.mod & KMOD_CTRL) {
                            ht_switch_file(window, -1, now);
                        }
                    } break;

                    case SDLK_LEFTBRACKET: {
                        if (event.key.keysym.mod & KMOD_CTRL) {
                            ht_adjust_chunk_size(&ht, -1);
                            update_window_title(window, &editor, &fx, &ht);
                        }
                    } break;

                    case SDLK_RIGHTBRACKET: {
                        if (event.key.keysym.mod & KMOD_CTRL) {
                            ht_adjust_chunk_size(&ht, +1);
                            update_window_title(window, &editor, &fx, &ht);
                        }
                    } break;

                    case SDLK_BACKSPACE: {
                        editor_backspace(&editor);
                        ht_step_back(&ht);
                        editor.last_stroke = now;
                    } break;

                    case SDLK_RETURN: {
                        ht_feed_keystroke(window, now);
                    } break;

                    default:
                        break;
                    }
                } else if (editor.searching) {
                    const SDL_Keymod mod = (SDL_Keymod)event.key.keysym.mod;
                    const bool ctrl  = (mod & KMOD_CTRL) != 0;
                    const bool shift = (mod & KMOD_SHIFT) != 0;
                    const bool alt   = (mod & KMOD_ALT) != 0;
                    String_Builder *active_field = (editor.search_replace_mode && editor.search_focus_replace)
                        ? &editor.replace
                        : &editor.search;
                    bool editing_find = (active_field == &editor.search);

                    switch (event.key.keysym.sym) {
                    case SDLK_ESCAPE: {
                        editor_stop_search(&editor);
                    } break;

                    case SDLK_TAB: {
                        if (!editor.search_replace_mode) {
                            editor.search_replace_mode = true;
                            editor.search_focus_replace = true;
                        } else {
                            editor.search_focus_replace = !editor.search_focus_replace;
                        }
                    } break;

                    case SDLK_f: {
                        if (ctrl) {
                            editor.search_focus_replace = false;
                        }
                    } break;

                    case SDLK_h: {
                        if (ctrl) {
                            editor.search_replace_mode = true;
                            editor.search_focus_replace = true;
                        }
                    } break;

                    case SDLK_c: {
                        if (alt) {
                            editor.search_case_sensitive = !editor.search_case_sensitive;
                            find_on_query_changed(&editor);
                        }
                    } break;

                    case SDLK_a: {
                        if (alt && editor.search_replace_mode) {
                            size_t replaced = editor_replace_all(&editor);
                            printf("Replaced %zu occurrence(s)\n", replaced);
                        }
                    } break;

                    case SDLK_RETURN: {
                        if (ctrl && editor.search_replace_mode) {
                            size_t replaced = editor_replace_all(&editor);
                            printf("Replaced %zu occurrence(s)\n", replaced);
                        } else if (editor.search_replace_mode && editor.search_focus_replace) {
                            editor_replace_current(&editor);
                        } else {
                            editor_find_next(&editor, !shift);
                        }
                    } break;

                    case SDLK_BACKSPACE: {
                        if (ctrl) {
                            active_field->count = 0;
                        } else if (active_field->count > 0) {
                            active_field->count = utf8_prev_offset(active_field->items, active_field->count);
                        }
                        if (editing_find) find_on_query_changed(&editor);
                    } break;

                    case SDLK_u: {
                        if (ctrl) {
                            active_field->count = 0;
                            if (editing_find) find_on_query_changed(&editor);
                        }
                    } break;

                    case SDLK_v: {
                        if (ctrl) {
                            char *clip = SDL_GetClipboardText();
                            if (clip) {
                                for (size_t i = 0; clip[i] != '\0'; ++i) {
                                    if (clip[i] == '\n' || clip[i] == '\r') break;
                                    da_append(active_field, clip[i]);
                                }
                                SDL_free(clip);
                                if (editing_find) find_on_query_changed(&editor);
                            }
                        }
                    } break;

                    default:
                        break;
                    }
                } else {
                    const SDL_Keymod mod = (SDL_Keymod)event.key.keysym.mod;
                    const bool ctrl  = (mod & KMOD_CTRL) != 0;
                    const bool shift = (mod & KMOD_SHIFT) != 0;
                    const bool alt   = (mod & KMOD_ALT) != 0;

                    switch (event.key.keysym.sym) {
                    case SDLK_q: {
                        if (ctrl) {
                            quit = true;
                        }
                    } break;

                    case SDLK_s: {
                        if (alt) {
                            spell_cycle_mode(&spell);
                            if (spell_is_active(&spell)) {
                                spell_recheck_now();
                                last_spell_version = editor.edit_version;
                            }
                            printf("Spell check: %s\n", spell_mode_name(spell.mode));
                            update_window_title(window, &editor, &fx, &ht);
                        } else if (ctrl) {
                            if (shift || editor.file_path.count == 0) {
                                path_prompt_open(PROMPT_SAVE_AS);
                            } else {
                                err = editor_save(&editor);
                                if (err != 0) {
                                    flash_error("Could not save currently edited file: %s", strerror(err));
                                } else {
                                    update_window_title(window, &editor, &fx, &ht);
                                }
                            }
                        }
                    } break;

                    case SDLK_PERIOD: {
                        if (ctrl) {
                            spell_open_at_cursor(window);
                        }
                    } break;

                    case SDLK_z: {
                        if (alt) {
                            editor_toggle_word_wrap(&editor);
                            printf("Word wrap: %s (%zu cols)\n",
                                   editor.word_wrap ? "ON" : "OFF", editor.wrap_cols);
                            update_window_title(window, &editor, &fx, &ht);
                        } else if (ctrl) {
                            editor.scroll_y = 0.0f;
                            if (shift) {
                                editor_redo(&editor);
                            } else {
                                editor_undo(&editor);
                            }
                            editor.last_stroke = SDL_GetTicks();
                        }
                    } break;

                    case SDLK_y: {
                        if (ctrl) {
                            editor.scroll_y = 0.0f;
                            editor_redo(&editor);
                            editor.last_stroke = SDL_GetTicks();
                        }
                    } break;

                    case SDLK_x: {
                        if (ctrl) {
                            editor.scroll_y = 0.0f;
                            editor_clipboard_cut(&editor);
                            editor.last_stroke = SDL_GetTicks();
                        }
                    } break;

                    case SDLK_m: {
                        if (alt) {
                            editor_stop_search(&editor);
                            md_preview.active = true;
                            md_reset_scroll(&md_preview);
                            update_window_title(window, &editor, &fx, &ht);
                        } else if (ctrl) {
                            audio_toggle(&audio);
                            if (audio_is_enabled(&audio)) {
                                audio_play(&audio, AUDIO_SOUND_KEY);
                            }
                            printf("Typewriter sound: %s\n", audio_is_enabled(&audio) ? "ON" : "OFF");
                            update_window_title(window, &editor, &fx, &ht);
                        }
                    } break;

                    case SDLK_F4: {
                        if (shift) {
                            path_prompt_open(PROMPT_HACKER_PATH);
                        } else {
                            ht_toggle_mode(window, SDL_GetTicks());
                        }
                    } break;

                    case SDLK_HOME: {
                        editor.scroll_y = 0.0f;
                        editor_update_selection(&editor, shift);
                        if (ctrl) {
                            editor_move_to_begin(&editor);
                        } else {
                            editor_move_to_line_begin(&editor);
                        }
                        editor.last_stroke = SDL_GetTicks();
                    } break;

                    case SDLK_END: {
                        editor.scroll_y = 0.0f;
                        editor_update_selection(&editor, shift);
                        if (ctrl) {
                            editor_move_to_end(&editor);
                        } else {
                            editor_move_to_line_end(&editor);
                        }
                        editor.last_stroke = SDL_GetTicks();
                    } break;

                    case SDLK_PAGEUP: {
                        editor.scroll_y = 0.0f;
                        editor_update_selection(&editor, shift);
                        for (int i = 0; i < 20; ++i) editor_move_line_up(&editor);
                        editor.last_stroke = SDL_GetTicks();
                    } break;

                    case SDLK_PAGEDOWN: {
                        editor.scroll_y = 0.0f;
                        editor_update_selection(&editor, shift);
                        for (int i = 0; i < 20; ++i) editor_move_line_down(&editor);
                        editor.last_stroke = SDL_GetTicks();
                    } break;

                    case SDLK_BACKSPACE: {
                        editor.scroll_y = 0.0f;
                        if (ctrl) {
                            editor_delete_word_left(&editor);
                        } else {
                            editor_backspace(&editor);
                        }
                        audio_play(&audio, AUDIO_SOUND_SPACE);
                        editor.last_stroke = SDL_GetTicks();
                    }
                    break;

                    case SDLK_F2: {
                        if (shift || editor.file_path.count == 0) {
                            path_prompt_open(PROMPT_SAVE_AS);
                        } else {
                            err = editor_save(&editor);
                            if (err != 0) {
                                flash_error("Could not save currently edited file: %s", strerror(err));
                            } else {
                                update_window_title(window, &editor, &fx, &ht);
                            }
                        }
                    }
                    break;

                    case SDLK_F3: {
                        file_browser = true;
                    }
                    break;

                    case SDLK_F5: {
                        simple_renderer_reload_shaders(&sr);
                    }
                    break;

                    case SDLK_F6: {
                        cycle_editor_language(&editor, window, &fx, &ht);
                    }
                    break;

                    case SDLK_F7: {
                        if (shift) {
                            spell_jump_next_and_open(window);
                        } else {
                            fx_toggle(&fx, FX_GLITCH);
                            update_window_title(window, &editor, &fx, &ht);
                        }
                    }
                    break;

                    case SDLK_F8: {
                        fx_toggle(&fx, FX_CRT_GLOW);
                        update_window_title(window, &editor, &fx, &ht);
                    }
                    break;

                    case SDLK_F9: {
                        if (shift) {
                            fx_toggle(&fx, FX_FLAMES);
                        } else {
                            fx_toggle(&fx, FX_CURSOR_PULSE);
                        }
                        update_window_title(window, &editor, &fx, &ht);
                    }
                    break;

                    case SDLK_F10: {
                        fx_toggle(&fx, FX_DECRYPT);
                        update_window_title(window, &editor, &fx, &ht);
                    }
                    break;

                    case SDLK_F11: {
                        fx_adjust_intensity(&fx, -0.25f);
                        audio_set_volume(&audio, fx.intensity * 0.50f);
                        update_window_title(window, &editor, &fx, &ht);
                    }
                    break;

                    case SDLK_F12: {
                        fx_adjust_intensity(&fx, 0.25f);
                        audio_set_volume(&audio, fx.intensity * 0.50f);
                        update_window_title(window, &editor, &fx, &ht);
                    }
                    break;

                    case SDLK_RETURN: {
                        editor.scroll_y = 0.0f;
                        if (editor.searching) {
                            editor_stop_search(&editor);
                        } else {
                            editor_insert_newline(&editor);
                            Uint32 now = SDL_GetTicks();
                            editor.last_stroke = now;
                            fx_on_newline(&fx, editor_cursor_world_pos(&editor, &atlas), now);
                            audio_play(&audio, AUDIO_SOUND_RETURN);
                        }
                    }
                    break;

                    case SDLK_DELETE: {
                        editor.scroll_y = 0.0f;
                        if (ctrl) {
                            editor_delete_word_right(&editor);
                        } else {
                            editor_delete(&editor);
                        }
                        audio_play(&audio, AUDIO_SOUND_SPACE);
                        editor.last_stroke = SDL_GetTicks();
                    }
                    break;

                    case SDLK_f: {
                        if (ctrl) {
                            editor.scroll_y = 0.0f;
                            editor_open_find(&editor, false);
                        }
                    }
                    break;

                    case SDLK_h: {
                        if (ctrl) {
                            editor.scroll_y = 0.0f;
                            editor_open_find(&editor, true);
                        }
                    }
                    break;

                    case SDLK_ESCAPE: {
                        editor_stop_search(&editor);
                        editor_update_selection(&editor, shift);
                    }
                    break;

                    case SDLK_a: {
                        if (ctrl) {
                            editor_select_all(&editor);
                        }
                    }
                    break;

                    case SDLK_TAB: {
                        editor.scroll_y = 0.0f;
                        if (shift) {
                            editor_indent_lines(&editor, true);
                        } else if (editor_selection_spans_lines(&editor)) {
                            editor_indent_lines(&editor, false);
                        } else {
                            editor_insert_indent(&editor);
                        }
                        audio_play(&audio, AUDIO_SOUND_SPACE);
                        editor.last_stroke = SDL_GetTicks();
                    }
                    break;

                    case SDLK_c: {
                        if (ctrl) {
                            editor_clipboard_copy(&editor);
                        }
                    }
                    break;

                    case SDLK_v: {
                        if (ctrl) {
                            editor.scroll_y = 0.0f;
                            editor_clipboard_paste(&editor);
                            editor.last_stroke = SDL_GetTicks();
                        }
                    }
                    break;

                    case SDLK_UP: {
                        editor.scroll_y = 0.0f;
                        editor_update_selection(&editor, shift);
                        if (ctrl) {
                            editor_move_paragraph_up(&editor);
                        } else {
                            editor_move_line_up(&editor);
                        }
                        editor.last_stroke = SDL_GetTicks();
                    }
                    break;

                    case SDLK_DOWN: {
                        editor.scroll_y = 0.0f;
                        editor_update_selection(&editor, shift);
                        if (ctrl) {
                            editor_move_paragraph_down(&editor);
                        } else {
                            editor_move_line_down(&editor);
                        }
                        editor.last_stroke = SDL_GetTicks();
                    }
                    break;

                    case SDLK_LEFT: {
                        editor.scroll_y = 0.0f;
                        if (!shift && !ctrl && editor_collapse_selection(&editor, -1)) {
                            // Collapsed selection to left edge
                        } else {
                            editor_update_selection(&editor, shift);
                            if (ctrl) {
                                editor_move_word_left(&editor);
                            } else {
                                editor_move_char_left(&editor);
                            }
                        }
                        editor.last_stroke = SDL_GetTicks();
                    }
                    break;

                    case SDLK_RIGHT: {
                        editor.scroll_y = 0.0f;
                        if (!shift && !ctrl && editor_collapse_selection(&editor, +1)) {
                            // Collapsed selection to right edge
                        } else {
                            editor_update_selection(&editor, shift);
                            if (ctrl) {
                                editor_move_word_right(&editor);
                            } else {
                                editor_move_char_right(&editor);
                            }
                        }
                        editor.last_stroke = SDL_GetTicks();
                    }
                    break;
                    }
                }
            }
            break;

            case SDL_MOUSEBUTTONDOWN: {
                if (!file_browser && !ht.active && event.button.button == SDL_BUTTON_LEFT) {
                    size_t pos = editor_position_from_screen(
                        &editor, &atlas, &sr,
                        (float)event.button.x, (float)event.button.y);
                    editor_stop_search(&editor);
                    bool shift = (SDL_GetModState() & KMOD_SHIFT) != 0;
                    if (event.button.clicks >= 3) {
                        editor_select_line_at(&editor, pos);
                        mouse_selecting = false;
                    } else if (event.button.clicks == 2) {
                        editor_select_word_at(&editor, pos);
                        mouse_selecting = false;
                    } else {
                        if (shift) {
                            editor_update_selection(&editor, true);
                            editor.cursor = pos;
                        } else {
                            editor.selection = false;
                            editor.select_begin = pos;
                            editor.cursor = pos;
                        }
                        mouse_selecting = true;
                    }
                    editor.last_stroke = SDL_GetTicks();
                }
            }
            break;

            case SDL_MOUSEMOTION: {
                if (mouse_selecting && !file_browser && !ht.active) {
                    size_t pos = editor_position_from_screen(
                        &editor, &atlas, &sr,
                        (float)event.motion.x, (float)event.motion.y);
                    editor.cursor = pos;
                    editor.selection = (editor.select_begin != editor.cursor);
                    editor.last_stroke = SDL_GetTicks();
                }
            }
            break;

            case SDL_MOUSEBUTTONUP: {
                if (event.button.button == SDL_BUTTON_LEFT) {
                    mouse_selecting = false;
                }
            }
            break;

            case SDL_MOUSEWHEEL: {
                if (md_preview.active) {
                    md_scroll_by(&md_preview, -(float)event.wheel.y * 220.0f);
                } else if (!file_browser && !ht.active) {
                    editor.scroll_y += (float)event.wheel.y * FREE_GLYPH_FONT_SIZE * 2.5f;
                    // Clamp scroll offset relative to document height
                    float cursor_y = editor_cursor_world_pos(&editor, &atlas).y;
                    float top_limit = -cursor_y;
                    float bottom_limit = -(float)editor.visual_lines.count * FREE_GLYPH_FONT_SIZE - cursor_y;
                    if (editor.scroll_y > top_limit) editor.scroll_y = top_limit;
                    if (editor.scroll_y < bottom_limit) editor.scroll_y = bottom_limit;
                }
            }
            break;

            case SDL_TEXTINPUT: {
                if (show_help_overlay || spell_popup.active || md_preview.active) {
                    // Ignore text input while modal overlay is visible
                } else if (path_prompt.active) {
                    const char *text = event.text.text;
                    size_t text_len = strlen(text);
                    if (text_len > 0) {
                        sb_append_buf(&path_prompt.input, text, text_len);
                        path_prompt.error.count = 0;
                    }
                } else if (file_browser) {
                    // Nothing for now
                } else if (ht.active) {
                    // Any printable key reveals the next chunk of real source code
                    ht_feed_keystroke(window, SDL_GetTicks());
                } else if (editor.searching) {
                    const char *text = event.text.text;
                    size_t text_len = strlen(text);
                    if (text_len > 0) {
                        String_Builder *active_field = (editor.search_replace_mode && editor.search_focus_replace)
                            ? &editor.replace
                            : &editor.search;
                        sb_append_buf(active_field, text, text_len);
                        if (active_field == &editor.search) {
                            find_on_query_changed(&editor);
                        }
                    }
                } else {
                    const char *text = event.text.text;
                    size_t text_len = strlen(text);
                    if (text_len > 0) {
                        editor.scroll_y = 0.0f;
                        editor_insert_buf(&editor, (char *)text, text_len);
                        Uint32 now = SDL_GetTicks();
                        editor.last_stroke = now;
                        fx_on_keystroke(&fx, editor_cursor_world_pos(&editor, &atlas),
                                        hex_to_vec4f(0xFFDD33FF), now);
                        if (text_len == 1 && text[0] == ' ') {
                            audio_play(&audio, AUDIO_SOUND_SPACE);
                        } else {
                            audio_play(&audio, AUDIO_SOUND_KEY);
                        }
                    }
                }
            }
            break;
            }
        }

        if (editor.dirty != prev_dirty) {
            prev_dirty = editor.dirty;
            update_window_title(window, &editor, &fx, &ht);
        }

        if (spell_is_active(&spell) && !ht.active) {
            if (editor.edit_version != last_spell_version) {
                last_spell_version = editor.edit_version;
                spell.needs_recheck = true;
                spell.dirty_since_ms = start;
            }
            if (spell.needs_recheck && (start - spell.dirty_since_ms >= 200)) {
                spell_recheck_now();
            }
        }

        int w, h;
        SDL_GetWindowSize(window, &w, &h);
        glViewport(0, 0, w, h);

        fx_update(&fx, DELTA_TIME, start);
        sr.camera_shake = fx.camera_shake;

        float crt_amount = 0.0f;
        float glitch_amount = 0.0f;
        float pulse_amount = 0.0f;
        fx_get_post_params(&fx, &crt_amount, &glitch_amount, &pulse_amount);
        bool use_post = (crt_amount > 0.001f) || (glitch_amount > 0.001f) || (pulse_amount > 0.001f);

        simple_renderer_begin_post(&sr, w, h, use_post);

        Vec4f bg = hex_to_vec4f(0x181818FF);
        glClearColor(bg.x, bg.y, bg.z, bg.w);
        glClear(GL_COLOR_BUFFER_BIT);

        if (file_browser) {
            fb_render(&fb, window, &atlas, &sr);
        } else if (md_preview.active) {
            md_render(&md_preview, editor.data.items, editor.data.count, window, &atlas, &sr);
        } else {
            editor_render(window, &atlas, &sr, &editor, &fx, ht.active ? NULL : &spell);
        }

        if (path_prompt.active) {
            path_prompt_render(&path_prompt, w, h, &atlas, &sr);
        }
        if (editor.searching) {
            find_replace_render(&editor, w, h, &atlas, &sr);
        }
        if (spell_popup.active) {
            spell_popup_render(w, h, &atlas, &sr);
        }
        if (show_help_overlay) {
            help_overlay_render(w, h, &atlas, &sr);
        }

        simple_renderer_end_post(&sr, crt_amount, glitch_amount, pulse_amount);

        SDL_GL_SwapWindow(window);

        const Uint32 duration = SDL_GetTicks() - start;
        const Uint32 delta_time_ms = 1000 / FPS;
        if (duration < delta_time_ms) {
            SDL_Delay(delta_time_ms - duration);
        }
    }

    // Persist current user preferences before exiting
    save_current_config(window);

    // Immediately pause audio and close window so i3/WM never waits on a suspended PipeWire/PulseAudio thread
    audio_set_enabled(&audio, false);
    SDL_GL_DeleteContext(gl_context);
    SDL_DestroyWindow(window);

    md_free(&md_preview);
    spell_free(&spell);
    free(path_prompt.input.items);
    free(path_prompt.error.items);
    ht_free(&ht);

    fflush(stdout);
    fflush(stderr);
#ifndef _WIN32
    _exit(0);
#else
    audio_shutdown(&audio);
    SDL_Quit();
    return 0;
#endif
}

// TODO: ability to search within file browser
// Very useful when you have a lot of files
// TODO: ability to remove trailing whitespaces

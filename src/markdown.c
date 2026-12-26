#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "./markdown.h"
#include "./common.h"
#include "./language.h"
#include "./lexer.h"

void md_init(Markdown_Preview *md)
{
    memset(md, 0, sizeof(*md));
}

void md_free(Markdown_Preview *md)
{
    free(md->rects.items);
    free(md->spans.items);
    memset(md, 0, sizeof(*md));
}

void md_reset_scroll(Markdown_Preview *md)
{
    md->scroll_y = 0.0f;
    md->target_scroll_y = 0.0f;
}

void md_scroll_by(Markdown_Preview *md, float delta_world_y)
{
    md->target_scroll_y += delta_world_y;
    if (md->target_scroll_y < 0.0f) md->target_scroll_y = 0.0f;
}

void md_scroll_to_top(Markdown_Preview *md)
{
    md->target_scroll_y = 0.0f;
}

void md_scroll_to_bottom(Markdown_Preview *md)
{
    if (md->content_height > 400.0f) {
        md->target_scroll_y = md->content_height - 400.0f;
    }
}

static void md_push_rect(Markdown_Preview *md, Vec2f pos, Vec2f size, Vec4f color)
{
    Md_Rect r = { .pos = pos, .size = size, .color = color };
    da_append(&md->rects, r);
}

static void md_push_span(
    Markdown_Preview *md,
    const char *text,
    size_t len,
    Vec2f pos,
    Vec4f color,
    float scale,
    bool bold,
    bool italic)
{
    if (len == 0) return;
    Md_Span s = {
        .text = text,
        .len = len,
        .pos = pos,
        .color = color,
        .scale = scale,
        .bold = bold,
        .italic = italic,
    };
    da_append(&md->spans, s);
}

static bool is_horizontal_rule(const char *line, size_t len)
{
    size_t count = 0;
    char ch = 0;
    for (size_t i = 0; i < len; ++i) {
        if (line[i] == ' ' || line[i] == '\t') continue;
        if (line[i] != '-' && line[i] != '*' && line[i] != '_') return false;
        if (ch == 0) ch = line[i];
        else if (line[i] != ch) return false;
        count++;
    }
    return count >= 3;
}

static Vec4f md_token_color(Token_Kind kind)
{
    switch (kind) {
    case TOKEN_PREPROC: return hex_to_vec4f(0x95A99FFF);
    case TOKEN_KEYWORD:
    case TOKEN_TAG:     return hex_to_vec4f(0xFFDD33FF);
    case TOKEN_TYPE:    return hex_to_vec4f(0x96A6C8FF);
    case TOKEN_NUMBER:  return hex_to_vec4f(0x9E95C7FF);
    case TOKEN_COMMENT: return hex_to_vec4f(0xCC8C3CFF);
    case TOKEN_STRING:  return hex_to_vec4f(0x73C936FF);
    default:            return hex_to_vec4f(0xE4E4EFFF);
    }
}

// Emit a single styled run with automatic word-wrap inside [left_x .. right_x]
static void md_emit_wrapped_run(
    Markdown_Preview *md,
    const Free_Glyph_Atlas *atlas,
    const char *text,
    size_t len,
    float left_x,
    float right_x,
    float *cur_x,
    float *cur_y,
    float line_step,
    Vec4f color,
    float scale,
    bool bold,
    bool italic,
    bool pill_bg,
    bool underline)
{
    size_t i = 0;
    while (i < len) {
        // Consume next word + any following spaces as a unit
        size_t wstart = i;
        while (i < len && text[i] != ' ' && text[i] != '\t') {
            i = utf8_next_offset(text, len, i);
        }
        size_t wend = i;
        while (i < len && (text[i] == ' ' || text[i] == '\t')) {
            i += 1;
        }
        size_t seg_end = i;

        float word_w = free_glyph_atlas_measure_styled(atlas, text + wstart, wend - wstart, scale);
        float seg_w  = free_glyph_atlas_measure_styled(atlas, text + wstart, seg_end - wstart, scale);
        float pad    = pill_bg ? 10.0f * scale : 0.0f;

        if (*cur_x > left_x && *cur_x + word_w + pad * 2.0f > right_x) {
            *cur_x = left_x;
            *cur_y -= line_step;
            // Skip leading spaces at wrap boundary
            if (wstart == wend) continue;
        }

        if (pill_bg && wend > wstart) {
            float pill_h = (float)FREE_GLYPH_FONT_SIZE * scale * 0.92f;
            md_push_rect(md,
                         vec2f(*cur_x - 4.0f * scale, *cur_y - 10.0f * scale),
                         vec2f(word_w + 8.0f * scale, pill_h),
                         hex_to_vec4f(0x252A38FF));
        }
        if (underline && wend > wstart) {
            md_push_rect(md,
                         vec2f(*cur_x, *cur_y - 8.0f * scale),
                         vec2f(word_w, 3.0f * scale),
                         color);
        }

        md_push_span(md, text + wstart, seg_end - wstart, vec2f(*cur_x, *cur_y), color, scale, bold, italic);
        *cur_x += seg_w;
    }
}

// Parse inline Markdown (**bold**, *italic*, `code`, [link](url)) and emit wrapped spans
static void md_emit_inline(
    Markdown_Preview *md,
    const Free_Glyph_Atlas *atlas,
    const char *text,
    size_t len,
    float left_x,
    float right_x,
    float *cur_x,
    float *cur_y,
    float line_step,
    Vec4f base_color,
    float scale,
    bool base_bold,
    bool base_italic)
{
    size_t i = 0;
    size_t plain_start = 0;

    while (i < len) {
        // 1. Inline code: `...`
        if (text[i] == '`') {
            const char *close = memchr(text + i + 1, '`', len - i - 1);
            if (close) {
                if (i > plain_start) {
                    md_emit_wrapped_run(md, atlas, text + plain_start, i - plain_start,
                                        left_x, right_x, cur_x, cur_y, line_step,
                                        base_color, scale, base_bold, base_italic, false, false);
                }
                size_t code_len = (size_t)(close - (text + i + 1));
                md_emit_wrapped_run(md, atlas, text + i + 1, code_len,
                                    left_x, right_x, cur_x, cur_y, line_step,
                                    hex_to_vec4f(0x73C936FF), scale * 0.95f, false, false, true, false);
                i = (size_t)(close - text) + 1;
                plain_start = i;
                continue;
            }
        }

        // 2. Bold: **...** or __...__
        if (i + 1 < len && ((text[i] == '*' && text[i + 1] == '*') || (text[i] == '_' && text[i + 1] == '_'))) {
            char m = text[i];
            size_t j = i + 2;
            while (j + 1 < len && !(text[j] == m && text[j + 1] == m)) j++;
            if (j + 1 < len) {
                if (i > plain_start) {
                    md_emit_wrapped_run(md, atlas, text + plain_start, i - plain_start,
                                        left_x, right_x, cur_x, cur_y, line_step,
                                        base_color, scale, base_bold, base_italic, false, false);
                }
                md_emit_wrapped_run(md, atlas, text + i + 2, j - (i + 2),
                                    left_x, right_x, cur_x, cur_y, line_step,
                                    hex_to_vec4f(0xFFFFFFFF), scale, true, base_italic, false, false);
                i = j + 2;
                plain_start = i;
                continue;
            }
        }

        // 3. Italic: *...*
        if (text[i] == '*' && (i + 1 < len && text[i + 1] != ' ' && text[i + 1] != '*')) {
            const char *close = memchr(text + i + 1, '*', len - i - 1);
            if (close && close > text + i + 1) {
                if (i > plain_start) {
                    md_emit_wrapped_run(md, atlas, text + plain_start, i - plain_start,
                                        left_x, right_x, cur_x, cur_y, line_step,
                                        base_color, scale, base_bold, base_italic, false, false);
                }
                size_t it_len = (size_t)(close - (text + i + 1));
                md_emit_wrapped_run(md, atlas, text + i + 1, it_len,
                                    left_x, right_x, cur_x, cur_y, line_step,
                                    hex_to_vec4f(0xD8E0F2FF), scale, base_bold, true, false, false);
                i = (size_t)(close - text) + 1;
                plain_start = i;
                continue;
            }
        }

        // 4. Link: [label](url)
        if (text[i] == '[') {
            const char *close_br = memchr(text + i + 1, ']', len - i - 1);
            if (close_br && (size_t)(close_br - text) + 1 < len && close_br[1] == '(') {
                const char *url_start = close_br + 2;
                const char *close_par = memchr(url_start, ')', len - (size_t)(url_start - text));
                if (close_par) {
                    if (i > plain_start) {
                        md_emit_wrapped_run(md, atlas, text + plain_start, i - plain_start,
                                            left_x, right_x, cur_x, cur_y, line_step,
                                            base_color, scale, base_bold, base_italic, false, false);
                    }
                    size_t lbl_len = (size_t)(close_br - (text + i + 1));
                    md_emit_wrapped_run(md, atlas, text + i + 1, lbl_len,
                                        left_x, right_x, cur_x, cur_y, line_step,
                                        hex_to_vec4f(0x6CB6FFFF), scale, base_bold, base_italic, false, true);
                    i = (size_t)(close_par - text) + 1;
                    plain_start = i;
                    continue;
                }
            }
        }

        i = utf8_next_offset(text, len, i);
    }

    if (len > plain_start) {
        md_emit_wrapped_run(md, atlas, text + plain_start, len - plain_start,
                            left_x, right_x, cur_x, cur_y, line_step,
                            base_color, scale, base_bold, base_italic, false, false);
    }
}

void md_render(
    Markdown_Preview *md,
    const char *src,
    size_t src_len,
    SDL_Window *window,
    Free_Glyph_Atlas *atlas,
    Simple_Renderer *sr)
{
    int w, h;
    SDL_GetWindowSize(window, &w, &h);
    if (w <= 0 || h <= 0) return;

    md->rects.count = 0;
    md->spans.count = 0;

    // Comfortable centered page width in world units
    const float page_w = 1850.0f;
    const float margin_x = 120.0f;
    float scale = (float)w / (page_w + margin_x * 2.0f);
    if (scale < 0.25f) scale = 0.25f;
    if (scale > 0.65f) scale = 0.65f;

    float left_x  = -page_w * 0.5f;
    float right_x =  page_w * 0.5f;

    const float base_step = 82.0f;
    float y = 0.0f;

    // Parse lines and build batched rects & spans
    size_t pos = 0;
    while (pos < src_len) {
        size_t line_start = pos;
        while (pos < src_len && src[pos] != '\n') pos++;
        size_t line_end = pos;
        if (pos < src_len && src[pos] == '\n') pos++;
        if (line_end > line_start && src[line_end - 1] == '\r') line_end--;

        const char *line = src + line_start;
        size_t len = line_end - line_start;

        // Trim leading spaces count (for indented lists / fences)
        size_t lead = 0;
        while (lead < len && line[lead] == ' ') lead++;
        const char *trimmed = line + lead;
        size_t tlen = len - lead;

        // Blank line -> paragraph spacing
        if (tlen == 0) {
            y -= base_step * 0.55f;
            continue;
        }

        // 1. Fenced code block: ```lang ... ```
        if (tlen >= 3 && trimmed[0] == '`' && trimmed[1] == '`' && trimmed[2] == '`') {
            char lang_name[32] = {0};
            size_t ln = 0;
            for (size_t k = 3; k < tlen && ln + 1 < sizeof(lang_name); ++k) {
                if (isspace((unsigned char)trimmed[k])) break;
                lang_name[ln++] = trimmed[k];
            }
            const Language_Spec *code_lang = lang_name[0] ? language_find_by_name(lang_name) : language_plain();
            if (!code_lang) code_lang = language_plain();

            size_t code_begin = pos;
            size_t code_end = src_len;
            size_t code_lines = 0;
            while (pos < src_len) {
                size_t ls = pos;
                while (pos < src_len && src[pos] != '\n') pos++;
                size_t le = pos;
                if (pos < src_len && src[pos] == '\n') pos++;
                size_t lpad = 0;
                while (ls + lpad < le && src[ls + lpad] == ' ') lpad++;
                if (le - (ls + lpad) >= 3 &&
                    src[ls + lpad] == '`' && src[ls + lpad + 1] == '`' && src[ls + lpad + 2] == '`') {
                    code_end = ls;
                    break;
                }
                code_lines++;
            }

            const float code_scale = 0.86f;
            const float code_step  = 68.0f;
            const float box_pad_y  = 34.0f;
            const float box_pad_x  = 36.0f;
            float box_h = (float)(code_lines > 0 ? code_lines : 1) * code_step + box_pad_y * 2.0f;
            float box_top = y + 36.0f;
            float box_bottom = box_top - box_h;

            md_push_rect(md, vec2f(left_x, box_bottom), vec2f(page_w, box_h), hex_to_vec4f(0x101218FF));
            md_push_rect(md, vec2f(left_x, box_bottom), vec2f(6.0f, box_h), hex_to_vec4f(0x96A6C8FF));

            // Syntax-highlight code block using ded's own multi-language Lexer!
            Lexer lex = lexer_new(atlas, src + code_begin, code_end - code_begin, code_lang);
            Token tok = lexer_next(&lex);
            while (tok.kind != TOKEN_END) {
                float tx = left_x + box_pad_x + tok.position.x * code_scale;
                float ty = (box_top - box_pad_y - 46.0f) + (tok.position.y / (float)FREE_GLYPH_FONT_SIZE) * code_step;
                md_push_span(md, tok.text, tok.text_len, vec2f(tx, ty), md_token_color(tok.kind), code_scale, false, false);
                tok = lexer_next(&lex);
            }

            y = box_bottom - base_step * 0.75f;
            continue;
        }

        // 2. Headings (# .. ####)
        if (trimmed[0] == '#') {
            size_t level = 0;
            while (level < tlen && level < 4 && trimmed[level] == '#') level++;
            if (level < tlen && trimmed[level] == ' ') {
                const char *htext = trimmed + level + 1;
                size_t hlen = tlen - level - 1;

                static const float hscales[5] = { 1.0f, 1.65f, 1.38f, 1.18f, 1.06f };
                static const uint32_t hcolors[5] = {
                    0xE4E4EFFF, 0xFFDD33FF, 0x96A6C8FF, 0x73C936FF, 0x95A99FFF
                };
                float hs = hscales[level];
                float hstep = base_step * hs;
                if (y < 0.0f) y -= base_step * 0.45f; // extra breathing room above heading

                float cx = left_x;
                md_emit_inline(md, atlas, htext, hlen, left_x, right_x, &cx, &y, hstep,
                               hex_to_vec4f(hcolors[level]), hs, true, false);
                if (level <= 2) {
                    md_push_rect(md, vec2f(left_x, y - 22.0f), vec2f(page_w, level == 1 ? 4.0f : 2.0f),
                                 hex_to_vec4f(level == 1 ? 0x3A3F52FF : 0x2A2F3DFF));
                    y -= 20.0f;
                }
                y -= base_step * 0.95f;
                continue;
            }
        }

        // 3. Horizontal rule (--- / *** / ___)
        if (is_horizontal_rule(trimmed, tlen)) {
            md_push_rect(md, vec2f(left_x, y + 12.0f), vec2f(page_w, 3.0f), hex_to_vec4f(0x383E50FF));
            y -= base_step * 0.85f;
            continue;
        }

        // 4. Blockquote (> ...)
        if (trimmed[0] == '>') {
            size_t qoff = 1;
            if (qoff < tlen && trimmed[qoff] == ' ') qoff++;
            float q_start_y = y;
            float q_left = left_x + 48.0f;
            float cx = q_left;
            md_emit_inline(md, atlas, trimmed + qoff, tlen - qoff, q_left, right_x - 24.0f,
                           &cx, &y, base_step, hex_to_vec4f(0xC0C8DAFF), 1.0f, false, true);
            float q_h = (q_start_y - y) + base_step * 0.95f;
            md_push_rect(md, vec2f(left_x + 8.0f, y - 16.0f), vec2f(page_w - 16.0f, q_h), hex_to_vec4f(0x1E212CFF));
            md_push_rect(md, vec2f(left_x + 8.0f, y - 16.0f), vec2f(8.0f, q_h), hex_to_vec4f(0xCC8C3CFF));
            y -= base_step;
            continue;
        }

        // 5. Unordered list (- / * / +) & task checkboxes (- [ ] / - [x])
        if (tlen >= 2 && (trimmed[0] == '-' || trimmed[0] == '*' || trimmed[0] == '+') && trimmed[1] == ' ') {
            float indent = (float)(lead / 2) * 44.0f;
            const char *item = trimmed + 2;
            size_t ilen = tlen - 2;

            bool is_task = (ilen >= 4 && item[0] == '[' && (item[1] == ' ' || item[1] == 'x' || item[1] == 'X') &&
                            item[2] == ']' && item[3] == ' ');
            if (is_task) {
                bool checked = (item[1] == 'x' || item[1] == 'X');
                float bx = left_x + indent + 12.0f;
                float by = y + 6.0f;
                float bs = 32.0f;
                md_push_rect(md, vec2f(bx, by), vec2f(bs, bs),
                             checked ? hex_to_vec4f(0x73C936FF) : hex_to_vec4f(0x4A5268FF));
                if (!checked) {
                    md_push_rect(md, vec2f(bx + 4.0f, by + 4.0f), vec2f(bs - 8.0f, bs - 8.0f), hex_to_vec4f(0x181818FF));
                }
                item += 4;
                ilen -= 4;
            } else {
                md_push_rect(md, vec2f(left_x + indent + 20.0f, y + 18.0f), vec2f(12.0f, 12.0f), hex_to_vec4f(0xFFDD33FF));
            }

            float text_left = left_x + indent + 60.0f;
            float cx = text_left;
            md_emit_inline(md, atlas, item, ilen, text_left, right_x, &cx, &y, base_step,
                           hex_to_vec4f(0xE4E4EFFF), 1.0f, false, false);
            y -= base_step;
            continue;
        }

        // 6. Ordered list (1. / 2. ...)
        size_t digits = 0;
        while (digits < tlen && isdigit((unsigned char)trimmed[digits])) digits++;
        if (digits > 0 && digits + 1 < tlen && trimmed[digits] == '.' && trimmed[digits + 1] == ' ') {
            float indent = (float)(lead / 2) * 44.0f;
            float num_x = left_x + indent + 8.0f;
            md_push_span(md, trimmed, digits + 1, vec2f(num_x, y), hex_to_vec4f(0xFFDD33FF), 1.0f, true, false);
            float num_w = free_glyph_atlas_measure_styled(atlas, trimmed, digits + 1, 1.0f);
            float text_left = num_x + num_w + 22.0f;
            float cx = text_left;
            md_emit_inline(md, atlas, trimmed + digits + 2, tlen - digits - 2,
                           text_left, right_x, &cx, &y, base_step,
                           hex_to_vec4f(0xE4E4EFFF), 1.0f, false, false);
            y -= base_step;
            continue;
        }

        // 7. Regular paragraph line
        float cx = left_x;
        md_emit_inline(md, atlas, trimmed, tlen, left_x, right_x, &cx, &y, base_step,
                       hex_to_vec4f(0xE4E4EFFF), 1.0f, false, false);
        y -= base_step;
    }

    md->content_height = -y + 200.0f;

    // Clamp scroll & smooth interpolation
    float view_h = (float)h / scale;
    float max_scroll = md->content_height - view_h + 160.0f;
    if (max_scroll < 0.0f) max_scroll = 0.0f;
    if (md->target_scroll_y > max_scroll) md->target_scroll_y = max_scroll;
    if (md->target_scroll_y < 0.0f) md->target_scroll_y = 0.0f;
    md->scroll_y += (md->target_scroll_y - md->scroll_y) * 10.0f * DELTA_TIME;

    // Setup preview camera (top of document near top of screen with comfortable padding)
    Vec2f saved_pos   = sr->camera_pos;
    float saved_scale = sr->camera_scale;

    sr->resolution   = vec2f((float)w, (float)h);
    sr->time         = (float)SDL_GetTicks() / 1000.0f;
    sr->camera_scale = scale;
    sr->camera_pos   = vec2f(0.0f, -md->scroll_y - view_h * 0.5f + 130.0f);

    float view_min_y = sr->camera_pos.y - view_h * 0.5f - 200.0f;
    float view_max_y = sr->camera_pos.y + view_h * 0.5f + 200.0f;

    // Pass 1: all visible backgrounds, dividers, pills, checkboxes, underlines
    simple_renderer_set_shader(sr, SHADER_FOR_COLOR);
    for (size_t i = 0; i < md->rects.count; ++i) {
        Md_Rect r = md->rects.items[i];
        if (r.pos.y + r.size.y < view_min_y || r.pos.y > view_max_y) continue;
        simple_renderer_solid_rect(sr, r.pos, r.size, r.color);
    }
    simple_renderer_flush(sr);

    // Pass 2: all visible styled text spans
    simple_renderer_set_shader(sr, SHADER_FOR_TEXT);
    for (size_t i = 0; i < md->spans.count; ++i) {
        Md_Span s = md->spans.items[i];
        if (s.pos.y < view_min_y || s.pos.y > view_max_y) continue;
        Vec2f p = s.pos;
        free_glyph_atlas_render_styled(atlas, sr, s.text, s.len, &p, s.color, s.scale, s.bold, s.italic);
    }
    simple_renderer_flush(sr);

    sr->camera_pos   = saved_pos;
    sr->camera_scale = saved_scale;
}

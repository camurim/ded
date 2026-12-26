#include <assert.h>
#include <stdbool.h>
#include "./common.h"
#include "./free_glyph.h"

#define ATLAS_MAX_ROW_WIDTH 2048
#define ATLAS_GLYPH_PAD     2

static bool is_supported_glyph(int codepoint)
{
    return (codepoint >= 32 && codepoint < 127) || (codepoint >= 160 && codepoint < 256);
}

static size_t map_codepoint_to_metric(uint32_t cp)
{
    if (cp < GLYPH_METRICS_CAPACITY && is_supported_glyph((int)cp)) {
        return (size_t)cp;
    }
    return '?';
}

void free_glyph_atlas_init(Free_Glyph_Atlas *atlas, FT_Face face)
{
    FT_Int32 load_flags = FT_LOAD_RENDER | FT_LOAD_TARGET_(FT_RENDER_MODE_SDF);

    // Pass 1: compute 2D shelf layout dimensions
    FT_UInt pen_x = ATLAS_GLYPH_PAD;
    FT_UInt pen_y = ATLAS_GLYPH_PAD;
    FT_UInt row_h = 0;
    FT_UInt max_w = 0;

    for (int i = 0; i < GLYPH_METRICS_CAPACITY; ++i) {
        if (!is_supported_glyph(i)) continue;

        if (FT_Load_Char(face, (FT_ULong)i, load_flags)) {
            fprintf(stderr, "ERROR: could not load glyph of character U+%04X\n", i);
            exit(1);
        }

        FT_UInt bw = face->glyph->bitmap.width;
        FT_UInt bh = face->glyph->bitmap.rows;

        if (pen_x + bw + ATLAS_GLYPH_PAD > ATLAS_MAX_ROW_WIDTH) {
            if (pen_x > max_w) max_w = pen_x;
            pen_x = ATLAS_GLYPH_PAD;
            pen_y += row_h + ATLAS_GLYPH_PAD;
            row_h = 0;
        }

        pen_x += bw + ATLAS_GLYPH_PAD;
        if (bh > row_h) row_h = bh;
    }

    if (pen_x > max_w) max_w = pen_x;
    atlas->atlas_width  = max_w;
    atlas->atlas_height = pen_y + row_h + ATLAS_GLYPH_PAD;

    glActiveTexture(GL_TEXTURE0);
    glGenTextures(1, &atlas->glyphs_texture);
    glBindTexture(GL_TEXTURE_2D, atlas->glyphs_texture);

    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(
        GL_TEXTURE_2D,
        0,
        GL_RED,
        (GLsizei) atlas->atlas_width,
        (GLsizei) atlas->atlas_height,
        0,
        GL_RED,
        GL_UNSIGNED_BYTE,
        NULL);

    // Clear texture to 0 so padding borders have clean SDF background
    size_t zero_size = (size_t)atlas->atlas_width * (size_t)atlas->atlas_height;
    unsigned char *zeros = calloc(1, zero_size);
    if (zeros) {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0,
                        (GLsizei)atlas->atlas_width, (GLsizei)atlas->atlas_height,
                        GL_RED, GL_UNSIGNED_BYTE, zeros);
        free(zeros);
    }

    // Pass 2: upload glyphs into 2D atlas and record UV metrics
    pen_x = ATLAS_GLYPH_PAD;
    pen_y = ATLAS_GLYPH_PAD;
    row_h = 0;

    for (int i = 0; i < GLYPH_METRICS_CAPACITY; ++i) {
        if (!is_supported_glyph(i)) continue;

        if (FT_Load_Char(face, (FT_ULong)i, load_flags)) {
            fprintf(stderr, "ERROR: could not load glyph of character U+%04X\n", i);
            exit(1);
        }

        FT_UInt bw = face->glyph->bitmap.width;
        FT_UInt bh = face->glyph->bitmap.rows;

        if (pen_x + bw + ATLAS_GLYPH_PAD > ATLAS_MAX_ROW_WIDTH) {
            pen_x = ATLAS_GLYPH_PAD;
            pen_y += row_h + ATLAS_GLYPH_PAD;
            row_h = 0;
        }

        atlas->metrics[i].ax = (float)(face->glyph->advance.x >> 6);
        atlas->metrics[i].ay = (float)(face->glyph->advance.y >> 6);
        atlas->metrics[i].bw = (float)bw;
        atlas->metrics[i].bh = (float)bh;
        atlas->metrics[i].bl = (float)face->glyph->bitmap_left;
        atlas->metrics[i].bt = (float)face->glyph->bitmap_top;
        atlas->metrics[i].tx = (float)pen_x / (float)atlas->atlas_width;
        atlas->metrics[i].ty = (float)pen_y / (float)atlas->atlas_height;

        if (bw > 0 && bh > 0 && face->glyph->bitmap.buffer != NULL) {
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            glTexSubImage2D(
                GL_TEXTURE_2D,
                0,
                (GLint)pen_x,
                (GLint)pen_y,
                (GLsizei)bw,
                (GLsizei)bh,
                GL_RED,
                GL_UNSIGNED_BYTE,
                face->glyph->bitmap.buffer);
        }

        pen_x += bw + ATLAS_GLYPH_PAD;
        if (bh > row_h) row_h = bh;
    }
}

float free_glyph_atlas_cursor_pos(const Free_Glyph_Atlas *atlas, const char *text, size_t text_size, Vec2f pos, size_t col)
{
    size_t i = 0;
    while (i < text_size) {
        if (i >= col) {
            return pos.x;
        }

        uint32_t cp = 0;
        size_t step = utf8_decode(text + i, text_size - i, &cp);
        if (step == 0) break;

        size_t glyph_index = map_codepoint_to_metric(cp);
        Glyph_Metric metric = atlas->metrics[glyph_index];
        pos.x += metric.ax;
        pos.y += metric.ay;
        i += step;
    }

    return pos.x;
}

void free_glyph_atlas_measure_line_sized(Free_Glyph_Atlas *atlas, const char *text, size_t text_size, Vec2f *pos)
{
    size_t i = 0;
    while (i < text_size) {
        uint32_t cp = 0;
        size_t step = utf8_decode(text + i, text_size - i, &cp);
        if (step == 0) break;

        size_t glyph_index = map_codepoint_to_metric(cp);
        Glyph_Metric metric = atlas->metrics[glyph_index];
        pos->x += metric.ax;
        pos->y += metric.ay;
        i += step;
    }
}

void free_glyph_atlas_render_line_sized(Free_Glyph_Atlas *atlas, Simple_Renderer *sr, const char *text, size_t text_size, Vec2f *pos, Vec4f color)
{
    size_t i = 0;
    while (i < text_size) {
        uint32_t cp = 0;
        size_t step = utf8_decode(text + i, text_size - i, &cp);
        if (step == 0) break;

        size_t glyph_index = map_codepoint_to_metric(cp);
        Glyph_Metric metric = atlas->metrics[glyph_index];
        float x2 = pos->x + metric.bl;
        float y2 = -pos->y - metric.bt;
        float w  = metric.bw;
        float h  = metric.bh;

        pos->x += metric.ax;
        pos->y += metric.ay;

        if (w > 0.0f && h > 0.0f) {
            simple_renderer_image_rect(
                sr,
                vec2f(x2, -y2),
                vec2f(w, -h),
                vec2f(metric.tx, metric.ty),
                vec2f(metric.bw / (float) atlas->atlas_width, metric.bh / (float) atlas->atlas_height),
                color);
        }

        i += step;
    }
}

float free_glyph_atlas_measure_styled(const Free_Glyph_Atlas *atlas, const char *text, size_t text_size, float scale)
{
    float width = 0.0f;
    size_t i = 0;
    while (i < text_size) {
        uint32_t cp = 0;
        size_t step = utf8_decode(text + i, text_size - i, &cp);
        if (step == 0) break;
        Glyph_Metric metric = atlas->metrics[map_codepoint_to_metric(cp)];
        width += metric.ax * scale;
        i += step;
    }
    return width;
}

static void emit_glyph_quad_styled(
    Simple_Renderer *sr,
    float x, float top_y, float w, float h,
    Vec2f uvp, Vec2f uvs,
    Vec4f color,
    float italic_skew)
{
    // p0=top-left, p1=top-right, p2=bottom-left, p3=bottom-right (matching simple_renderer_image_rect)
    Vec2f p0 = vec2f(x + italic_skew, top_y);
    Vec2f p1 = vec2f(x + w + italic_skew, top_y);
    Vec2f p2 = vec2f(x, top_y - h);
    Vec2f p3 = vec2f(x + w, top_y - h);

    Vec2f uv0 = uvp;
    Vec2f uv1 = vec2f(uvp.x + uvs.x, uvp.y);
    Vec2f uv2 = vec2f(uvp.x, uvp.y + uvs.y);
    Vec2f uv3 = vec2f(uvp.x + uvs.x, uvp.y + uvs.y);

    simple_renderer_quad(sr, p0, p1, p2, p3, color, color, color, color, uv0, uv1, uv2, uv3);
}

void free_glyph_atlas_render_styled(
    const Free_Glyph_Atlas *atlas,
    Simple_Renderer *sr,
    const char *text,
    size_t text_size,
    Vec2f *pos,
    Vec4f color,
    float scale,
    bool bold,
    bool italic)
{
    size_t i = 0;
    while (i < text_size) {
        uint32_t cp = 0;
        size_t step = utf8_decode(text + i, text_size - i, &cp);
        if (step == 0) break;

        Glyph_Metric metric = atlas->metrics[map_codepoint_to_metric(cp)];
        float x2    = pos->x + metric.bl * scale;
        float top_y = pos->y + metric.bt * scale;
        float w     = metric.bw * scale;
        float h     = metric.bh * scale;

        pos->x += metric.ax * scale;
        pos->y += metric.ay * scale;

        if (w > 0.0f && h > 0.0f) {
            Vec2f uvp = vec2f(metric.tx, metric.ty);
            Vec2f uvs = vec2f(metric.bw / (float)atlas->atlas_width,
                              metric.bh / (float)atlas->atlas_height);
            float skew = italic ? (h * 0.22f) : 0.0f;

            emit_glyph_quad_styled(sr, x2, top_y, w, h, uvp, uvs, color, skew);
            if (bold) {
                emit_glyph_quad_styled(sr, x2 + 1.8f * scale, top_y, w, h, uvp, uvs, color, skew);
            }
        }

        i += step;
    }
}

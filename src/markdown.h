#ifndef MARKDOWN_H_
#define MARKDOWN_H_

#include <stdbool.h>
#include <stddef.h>
#include <SDL2/SDL.h>
#include "./la.h"
#include "./free_glyph.h"
#include "./simple_renderer.h"

typedef struct {
    Vec2f pos;
    Vec2f size;
    Vec4f color;
} Md_Rect;

typedef struct {
    Md_Rect *items;
    size_t count;
    size_t capacity;
} Md_Rects;

typedef struct {
    const char *text;
    size_t len;
    Vec2f pos;
    Vec4f color;
    float scale;
    bool bold;
    bool italic;
} Md_Span;

typedef struct {
    Md_Span *items;
    size_t count;
    size_t capacity;
} Md_Spans;

typedef struct {
    bool active;
    float scroll_y;        // current smooth vertical scroll (world units, >= 0)
    float target_scroll_y; // target vertical scroll
    float content_height;  // total laid-out document height in world units

    Md_Rects rects;
    Md_Spans spans;
} Markdown_Preview;

void md_init(Markdown_Preview *md);
void md_free(Markdown_Preview *md);
void md_reset_scroll(Markdown_Preview *md);
void md_scroll_by(Markdown_Preview *md, float delta_world_y);
void md_scroll_to_top(Markdown_Preview *md);
void md_scroll_to_bottom(Markdown_Preview *md);

// Parse and render Markdown into the current OpenGL viewport (2 batched draw calls).
void md_render(
    Markdown_Preview *md,
    const char *src,
    size_t src_len,
    SDL_Window *window,
    Free_Glyph_Atlas *atlas,
    Simple_Renderer *sr);

#endif // MARKDOWN_H_

#ifndef EFFECTS_H_
#define EFFECTS_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <SDL2/SDL.h>
#include "./la.h"
#include "./simple_renderer.h"

typedef enum {
    FX_NONE         = 0,
    FX_GLITCH       = 1u << 0, // Subtle chromatic aberration, slice jitter & character flicker on bursts
    FX_CRT_GLOW     = 1u << 1, // Phosphor glow, CRT scanlines & cinematic vignette
    FX_CURSOR_PULSE = 1u << 2, // WPM-reactive line glow, cursor impact wave & particle sparks
    FX_DECRYPT      = 1u << 3, // Scramble/decrypt reveal animation when opening a file
    FX_FLAMES       = 1u << 4, // Additive rising flames & embers at the cursor (Power Mode)
    FX_ALL          = FX_GLITCH | FX_CRT_GLOW | FX_CURSOR_PULSE | FX_DECRYPT | FX_FLAMES,
} Effect_Flags;

#define FX_PARTICLES_CAP 512
#define FX_FLAMES_CAP    512
#define FX_WPM_WINDOW    32

typedef struct {
    Vec2f pos;
    Vec2f vel;
    Vec4f color;
    float life;
    float max_life;
    float size;
} Fx_Particle;

typedef struct {
    Vec2f pos;
    Vec2f vel;
    float life;
    float max_life;
    float size;
    float seed;
    bool is_ember;
} Fx_Flame;

typedef struct {
    uint32_t enabled_mask;
    float intensity; // [0.25 .. 2.0], default 1.0

    // WPM & cursor pulse state
    Uint32 stroke_times[FX_WPM_WINDOW];
    size_t stroke_head;
    size_t stroke_count;
    float wpm;
    float pulse_energy;
    float impact_radius;
    Vec2f impact_origin;
    Vec4f accent_color;

    // Glitch & micro-shake state
    float glitch_energy;
    Vec2f camera_shake;
    uint32_t rng_state;

    // File-open decrypt/scramble transition
    bool decrypt_active;
    float decrypt_progress; // 0.0 -> 1.0
    float decrypt_duration; // seconds

    // Fixed-size particle & flame pools (zero allocations per frame)
    Fx_Particle particles[FX_PARTICLES_CAP];
    size_t particles_count;

    Fx_Flame flames[FX_FLAMES_CAP];
    size_t flames_count;

    float time;
} Effects_System;

void fx_init(Effects_System *fx);
bool fx_parse_spec(Effects_System *fx, const char *spec);
void fx_set_intensity(Effects_System *fx, float intensity);
void fx_adjust_intensity(Effects_System *fx, float delta);
void fx_toggle(Effects_System *fx, Effect_Flags flag);
bool fx_is_enabled(const Effects_System *fx, Effect_Flags flag);
void fx_format_status(const Effects_System *fx, char *buf, size_t buf_cap);

// Event hooks (decoupled from text buffer logic)
void fx_on_keystroke(Effects_System *fx, Vec2f cursor_pos, Vec4f accent_color, Uint32 now_ms);
void fx_on_newline(Effects_System *fx, Vec2f cursor_pos, Uint32 now_ms);
void fx_on_file_open(Effects_System *fx, Uint32 now_ms);

// Per-frame update & render hooks
void fx_update(Effects_System *fx, float dt, Uint32 now_ms);
void fx_render_behind_text(const Effects_System *fx, Simple_Renderer *sr, Vec2f cursor_pos, float line_height);
void fx_render_over_text(const Effects_System *fx, Simple_Renderer *sr);

// Non-destructive text transform for FX_DECRYPT and subtle FX_GLITCH flicker.
// Returns either `src` untouched or `scratch` with transformed characters.
const char *fx_transform_token_text(
    const Effects_System *fx,
    const char *src,
    size_t len,
    float token_y,
    float view_max_y,
    float view_min_y,
    char *scratch,
    size_t scratch_cap);

// GPU post-processing parameters computed from current effect state
void fx_get_post_params(const Effects_System *fx, float *crt_amount, float *glitch_amount, float *pulse_amount);

#endif // EFFECTS_H_

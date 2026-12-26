#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "./effects.h"
#include "./common.h"

#define FX_PI 3.14159265358979323846f

static uint32_t fx_rand_u32(uint32_t *state)
{
    uint32_t x = *state;
    if (x == 0) x = 0xDEADBEEFu;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static float fx_rand_range(uint32_t *state, float lo, float hi)
{
    float t = (float)(fx_rand_u32(state) & 0xFFFFFFu) / (float)0x1000000u;
    return lo + t * (hi - lo);
}

static uint32_t fx_hash_u32(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

static float fx_clampf(float v, float lo, float hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static bool str_eq_ci_range(const char *a, size_t a_len, const char *b)
{
    size_t b_len = strlen(b);
    if (a_len != b_len) return false;
    for (size_t i = 0; i < a_len; ++i) {
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) {
            return false;
        }
    }
    return true;
}

void fx_init(Effects_System *fx)
{
    memset(fx, 0, sizeof(*fx));
    fx->enabled_mask = FX_CURSOR_PULSE | FX_DECRYPT;
    fx->intensity = 1.0f;
    fx->accent_color = hex_to_vec4f(0xFFDD33FF);
    fx->rng_state = 0x1337C0DEu;
    fx->decrypt_duration = 0.65f;
}

bool fx_parse_spec(Effects_System *fx, const char *spec)
{
    if (!spec || spec[0] == '\0') return false;

    uint32_t mask = FX_NONE;
    const char *p = spec;
    while (*p != '\0') {
        while (*p == ',' || isspace((unsigned char)*p)) p++;
        if (*p == '\0') break;

        const char *start = p;
        while (*p != '\0' && *p != ',') p++;
        const char *end = p;
        while (end > start && isspace((unsigned char)end[-1])) end--;
        size_t len = (size_t)(end - start);

        if (str_eq_ci_range(start, len, "all")) {
            mask |= FX_ALL;
        } else if (str_eq_ci_range(start, len, "none") || str_eq_ci_range(start, len, "off")) {
            mask = FX_NONE;
        } else if (str_eq_ci_range(start, len, "glitch")) {
            mask |= FX_GLITCH;
        } else if (str_eq_ci_range(start, len, "crt") || str_eq_ci_range(start, len, "glow") ||
                   str_eq_ci_range(start, len, "scanlines")) {
            mask |= FX_CRT_GLOW;
        } else if (str_eq_ci_range(start, len, "pulse") || str_eq_ci_range(start, len, "cursor") ||
                   str_eq_ci_range(start, len, "wpm")) {
            mask |= FX_CURSOR_PULSE;
        } else if (str_eq_ci_range(start, len, "decrypt") || str_eq_ci_range(start, len, "scramble")) {
            mask |= FX_DECRYPT;
        } else if (str_eq_ci_range(start, len, "flames") || str_eq_ci_range(start, len, "flame") ||
                   str_eq_ci_range(start, len, "fire")) {
            mask |= FX_FLAMES;
        } else {
            return false;
        }
    }

    fx->enabled_mask = mask;
    return true;
}

void fx_set_intensity(Effects_System *fx, float intensity)
{
    fx->intensity = fx_clampf(intensity, 0.25f, 2.0f);
}

void fx_adjust_intensity(Effects_System *fx, float delta)
{
    fx_set_intensity(fx, fx->intensity + delta);
}

void fx_toggle(Effects_System *fx, Effect_Flags flag)
{
    fx->enabled_mask ^= (uint32_t)flag;
    if ((fx->enabled_mask & FX_DECRYPT) && flag == FX_DECRYPT) {
        fx->decrypt_active = true;
        fx->decrypt_progress = 0.0f;
    }
    if (!(fx->enabled_mask & FX_GLITCH)) {
        fx->glitch_energy = 0.0f;
        fx->camera_shake = vec2fs(0.0f);
    }
    if (!(fx->enabled_mask & FX_CURSOR_PULSE)) {
        fx->pulse_energy = 0.0f;
        fx->particles_count = 0;
    }
    if (!(fx->enabled_mask & FX_FLAMES)) {
        fx->flames_count = 0;
    }
}

bool fx_is_enabled(const Effects_System *fx, Effect_Flags flag)
{
    return (fx->enabled_mask & (uint32_t)flag) != 0;
}

void fx_format_status(const Effects_System *fx, char *buf, size_t buf_cap)
{
    if (buf_cap == 0) return;
    if (fx->enabled_mask == FX_NONE) {
        snprintf(buf, buf_cap, "FX:off");
        return;
    }
    char tags[64] = {0};
    if (fx->enabled_mask & FX_GLITCH)       strncat(tags, "G", sizeof(tags) - strlen(tags) - 1);
    if (fx->enabled_mask & FX_CRT_GLOW)     strncat(tags, "C", sizeof(tags) - strlen(tags) - 1);
    if (fx->enabled_mask & FX_CURSOR_PULSE) strncat(tags, "P", sizeof(tags) - strlen(tags) - 1);
    if (fx->enabled_mask & FX_DECRYPT)      strncat(tags, "D", sizeof(tags) - strlen(tags) - 1);
    if (fx->enabled_mask & FX_FLAMES)       strncat(tags, "F", sizeof(tags) - strlen(tags) - 1);
    snprintf(buf, buf_cap, "FX:%s %.0f%%", tags, fx->intensity * 100.0f);
}

static void fx_spawn_sparks(Effects_System *fx, Vec2f origin, Vec4f color, size_t count, float speed_scale)
{
    for (size_t i = 0; i < count; ++i) {
        if (fx->particles_count >= FX_PARTICLES_CAP) break;

        float angle = fx_rand_range(&fx->rng_state, 0.0f, 2.0f * FX_PI);
        float speed = fx_rand_range(&fx->rng_state, 60.0f, 240.0f) * speed_scale * fx->intensity;
        float life  = fx_rand_range(&fx->rng_state, 0.16f, 0.42f);

        Fx_Particle p = {0};
        p.pos = vec2f(origin.x + fx_rand_range(&fx->rng_state, -4.0f, 4.0f),
                      origin.y + fx_rand_range(&fx->rng_state, 8.0f, 48.0f));
        p.vel = vec2f(cosf(angle) * speed, sinf(angle) * speed + 45.0f);
        p.color = color;
        p.life = life;
        p.max_life = life;
        p.size = fx_rand_range(&fx->rng_state, 3.0f, 6.5f) * fx_clampf(fx->intensity, 0.6f, 1.4f);

        fx->particles[fx->particles_count++] = p;
    }
}

static void fx_spawn_flames(Effects_System *fx, Vec2f origin, size_t flame_count, size_t ember_count, float heat)
{
    float scale = fx_clampf(fx->intensity, 0.4f, 1.8f);

    for (size_t i = 0; i < flame_count; ++i) {
        if (fx->flames_count >= FX_FLAMES_CAP) break;

        Fx_Flame f = {0};
        f.pos = vec2f(
            origin.x + fx_rand_range(&fx->rng_state, -14.0f, 14.0f),
            origin.y + fx_rand_range(&fx->rng_state, 6.0f, 44.0f));
        f.vel = vec2f(
            fx_rand_range(&fx->rng_state, -36.0f, 36.0f),
            fx_rand_range(&fx->rng_state, 95.0f, 220.0f) * heat * scale);
        f.max_life = fx_rand_range(&fx->rng_state, 0.24f, 0.56f);
        f.life = f.max_life;
        f.size = fx_rand_range(&fx->rng_state, 10.0f, 22.0f) * scale;
        f.seed = fx_rand_range(&fx->rng_state, 0.0f, 6.28318f);
        f.is_ember = false;

        fx->flames[fx->flames_count++] = f;
    }

    for (size_t i = 0; i < ember_count; ++i) {
        if (fx->flames_count >= FX_FLAMES_CAP) break;

        Fx_Flame e = {0};
        e.pos = vec2f(
            origin.x + fx_rand_range(&fx->rng_state, -10.0f, 10.0f),
            origin.y + fx_rand_range(&fx->rng_state, 16.0f, 52.0f));
        e.vel = vec2f(
            fx_rand_range(&fx->rng_state, -75.0f, 75.0f),
            fx_rand_range(&fx->rng_state, 180.0f, 340.0f) * heat * scale);
        e.max_life = fx_rand_range(&fx->rng_state, 0.42f, 0.85f);
        e.life = e.max_life;
        e.size = fx_rand_range(&fx->rng_state, 3.0f, 5.5f) * scale;
        e.seed = fx_rand_range(&fx->rng_state, 0.0f, 6.28318f);
        e.is_ember = true;

        fx->flames[fx->flames_count++] = e;
    }
}

static void fx_record_stroke_wpm(Effects_System *fx, Uint32 now_ms)
{
    fx->stroke_times[fx->stroke_head] = now_ms;
    fx->stroke_head = (fx->stroke_head + 1) % FX_WPM_WINDOW;
    if (fx->stroke_count < FX_WPM_WINDOW) {
        fx->stroke_count += 1;
    }

    if (fx->stroke_count >= 2) {
        size_t oldest_idx = (fx->stroke_count < FX_WPM_WINDOW) ? 0 : fx->stroke_head;
        Uint32 oldest = fx->stroke_times[oldest_idx];
        Uint32 elapsed_ms = now_ms > oldest ? (now_ms - oldest) : 1;
        if (elapsed_ms < 250) elapsed_ms = 250;
        // Standard WPM = (chars / 5) / (elapsed_ms / 60000)
        float instant_wpm = ((float)(fx->stroke_count - 1) / 5.0f) * (60000.0f / (float)elapsed_ms);
        fx->wpm = fx->wpm * 0.7f + fx_clampf(instant_wpm, 0.0f, 260.0f) * 0.3f;
    }
}

void fx_on_keystroke(Effects_System *fx, Vec2f cursor_pos, Vec4f accent_color, Uint32 now_ms)
{
    fx_record_stroke_wpm(fx, now_ms);
    fx->accent_color = accent_color;

    float wpm_factor = fx_clampf(fx->wpm / 90.0f, 0.25f, 1.5f);

    if (fx->enabled_mask & FX_CURSOR_PULSE) {
        fx->pulse_energy = fx_clampf(fx->pulse_energy + 0.30f * wpm_factor, 0.0f, 1.0f);
        fx->impact_origin = cursor_pos;
        fx->impact_radius = 4.0f;
        size_t spark_count = (size_t)(2 + (int)(3.0f * wpm_factor * fx->intensity));
        if (spark_count > 10) spark_count = 10;
        fx_spawn_sparks(fx, cursor_pos, accent_color, spark_count, 0.7f + 0.35f * wpm_factor);
    }

    if (fx->enabled_mask & FX_FLAMES) {
        size_t fcount = (size_t)(5 + (int)(7.0f * wpm_factor * fx->intensity));
        if (fcount > 16) fcount = 16;
        size_t ecount = (size_t)(1 + (int)(2.0f * wpm_factor));
        if (ecount > 4) ecount = 4;
        fx_spawn_flames(fx, cursor_pos, fcount, ecount, 0.75f + 0.35f * wpm_factor);
    }

    if (fx->enabled_mask & FX_GLITCH) {
        // Trigger subtle glitch spikes when typing in fast bursts
        if (fx->wpm > 55.0f || (fx_rand_u32(&fx->rng_state) % 100) < 12) {
            float boost = (fx->wpm > 80.0f) ? 0.35f : 0.16f;
            fx->glitch_energy = fx_clampf(fx->glitch_energy + boost, 0.0f, 1.0f);
        }
    }
}

void fx_on_newline(Effects_System *fx, Vec2f cursor_pos, Uint32 now_ms)
{
    fx_record_stroke_wpm(fx, now_ms);

    if (fx->enabled_mask & FX_CURSOR_PULSE) {
        fx->pulse_energy = 1.0f;
        fx->impact_origin = cursor_pos;
        fx->impact_radius = 6.0f;
        fx_spawn_sparks(fx, cursor_pos, fx->accent_color, 10, 1.25f);
    }

    if (fx->enabled_mask & FX_FLAMES) {
        fx_spawn_flames(fx, cursor_pos, 18, 6, 1.3f);
    }

    if (fx->enabled_mask & FX_GLITCH) {
        fx->glitch_energy = fx_clampf(fx->glitch_energy + 0.30f, 0.0f, 1.0f);
    }
}

void fx_on_file_open(Effects_System *fx, Uint32 now_ms)
{
    UNUSED(now_ms);
    if (fx->enabled_mask & FX_DECRYPT) {
        fx->decrypt_active = true;
        fx->decrypt_progress = 0.0f;
    }
    if (fx->enabled_mask & FX_GLITCH) {
        fx->glitch_energy = 0.75f;
    }
}

void fx_update(Effects_System *fx, float dt, Uint32 now_ms)
{
    fx->time += dt;

    // Decay WPM smoothly when idle
    if (fx->stroke_count > 0) {
        size_t newest_idx = (fx->stroke_head + FX_WPM_WINDOW - 1) % FX_WPM_WINDOW;
        Uint32 idle_ms = now_ms - fx->stroke_times[newest_idx];
        if (idle_ms > 1200) {
            fx->wpm *= expf(-2.5f * dt);
            if (fx->wpm < 0.5f) fx->wpm = 0.0f;
        }
    }

    // Decay cursor pulse & expand impact wave
    if (fx->pulse_energy > 0.001f) {
        fx->pulse_energy *= expf(-4.5f * dt);
        fx->impact_radius += 260.0f * dt * fx->intensity;
    } else {
        fx->pulse_energy = 0.0f;
    }

    // Decay glitch energy and compute micro camera shake
    if ((fx->enabled_mask & FX_GLITCH) && fx->glitch_energy > 0.005f) {
        fx->glitch_energy *= expf(-8.0f * dt);
        float amp = fx->glitch_energy * 5.0f * fx->intensity;
        fx->camera_shake.x = fx_rand_range(&fx->rng_state, -amp, amp);
        fx->camera_shake.y = fx_rand_range(&fx->rng_state, -amp * 0.5f, amp * 0.5f);
    } else {
        fx->glitch_energy = 0.0f;
        fx->camera_shake = vec2fs(0.0f);
    }

    // Advance decrypt/scramble reveal wave
    if (fx->decrypt_active) {
        float duration = fx->decrypt_duration / fx_clampf(fx->intensity, 0.5f, 1.5f);
        if (duration < 0.25f) duration = 0.25f;
        fx->decrypt_progress += dt / duration;
        if (fx->decrypt_progress >= 1.0f) {
            fx->decrypt_progress = 1.0f;
            fx->decrypt_active = false;
        }
    }

    // Update particle pool in-place (swap-remove)
    for (size_t i = 0; i < fx->particles_count; ) {
        Fx_Particle *p = &fx->particles[i];
        p->life -= dt;
        if (p->life <= 0.0f) {
            fx->particles[i] = fx->particles[fx->particles_count - 1];
            fx->particles_count -= 1;
            continue;
        }
        p->vel.y -= 380.0f * dt; // subtle gravity
        p->pos.x += p->vel.x * dt;
        p->pos.y += p->vel.y * dt;
        ++i;
    }

    // Update flame & ember pool in-place (buoyant rise + organic turbulence)
    for (size_t i = 0; i < fx->flames_count; ) {
        Fx_Flame *f = &fx->flames[i];
        f->life -= dt;
        if (f->life <= 0.0f) {
            fx->flames[i] = fx->flames[fx->flames_count - 1];
            fx->flames_count -= 1;
            continue;
        }
        float turb = sinf(fx->time * 13.0f + f->seed) * (f->is_ember ? 70.0f : 42.0f);
        f->vel.x *= expf(-2.4f * dt);
        if (!f->is_ember) {
            f->vel.y += 190.0f * dt; // thermal buoyancy
        } else {
            f->vel.y *= expf(-1.2f * dt);
        }
        f->pos.x += (f->vel.x + turb) * dt;
        f->pos.y += f->vel.y * dt;
        ++i;
    }
}

void fx_render_behind_text(const Effects_System *fx, Simple_Renderer *sr, Vec2f cursor_pos, float line_height)
{
    if (!(fx->enabled_mask & FX_CURSOR_PULSE)) return;

    simple_renderer_set_shader(sr, SHADER_FOR_COLOR);

    // 1. Subtle active-line highlight bar whose glow scales with typing WPM & pulse
    float wpm_norm = fx_clampf(fx->wpm / 110.0f, 0.0f, 1.0f);
    float base_alpha = (0.06f + 0.14f * fx->pulse_energy + 0.06f * wpm_norm) * fx_clampf(fx->intensity, 0.25f, 1.5f);
    Vec4f line_color = vec4f(
        fx->accent_color.x * 0.55f + 0.15f,
        fx->accent_color.y * 0.55f + 0.15f,
        fx->accent_color.z * 0.55f + 0.25f,
        fx_clampf(base_alpha, 0.0f, 0.35f)
    );
    simple_renderer_solid_rect(sr, vec2f(-64.0f, cursor_pos.y), vec2f(4096.0f, line_height), line_color);

    // 2. Expanding horizontal cursor impact wave on keystroke
    if (fx->pulse_energy > 0.02f) {
        float wave_w = fx->impact_radius * 2.2f;
        float wave_alpha = fx->pulse_energy * 0.28f * fx_clampf(fx->intensity, 0.25f, 1.5f);
        Vec4f wave_color = vec4f(
            fx->accent_color.x,
            fx->accent_color.y,
            fx->accent_color.z,
            fx_clampf(wave_alpha, 0.0f, 0.45f)
        );
        simple_renderer_solid_rect(
            sr,
            vec2f(fx->impact_origin.x - wave_w * 0.5f, fx->impact_origin.y),
            vec2f(wave_w, line_height),
            wave_color);
    }

    simple_renderer_flush(sr);
}

static Vec4f fx_flame_color(float t, bool is_ember)
{
    // Blackbody fire ramp: white-hot core (1.0) -> gold -> vivid orange -> crimson -> fade (0.0)
    if (is_ember) {
        float flicker = 0.65f + 0.35f * sinf(t * 24.0f);
        return vec4f(1.0f, 0.55f + 0.40f * t, 0.12f * t, fx_clampf(t * 1.15f * flicker, 0.0f, 0.95f));
    }
    if (t > 0.72f) {
        float k = (t - 0.72f) / 0.28f;
        return vec4f(1.0f, 0.88f + 0.10f * k, 0.30f + 0.55f * k, 0.65f);
    } else if (t > 0.42f) {
        float k = (t - 0.42f) / 0.30f;
        return vec4f(1.0f, 0.45f + 0.43f * k, 0.08f + 0.22f * k, 0.58f);
    } else if (t > 0.15f) {
        float k = (t - 0.15f) / 0.27f;
        return vec4f(0.85f + 0.15f * k, 0.12f + 0.33f * k, 0.04f, 0.48f * (0.4f + 0.6f * k));
    } else {
        float k = t / 0.15f;
        return vec4f(0.65f, 0.08f, 0.02f, 0.20f * k);
    }
}

void fx_render_over_text(const Effects_System *fx, Simple_Renderer *sr)
{
    if ((fx->enabled_mask & FX_CURSOR_PULSE) && fx->particles_count > 0) {
        simple_renderer_set_shader(sr, SHADER_FOR_COLOR);
        for (size_t i = 0; i < fx->particles_count; ++i) {
            const Fx_Particle *p = &fx->particles[i];
            float alpha = fx_clampf(p->life / p->max_life, 0.0f, 1.0f);
            float sz = p->size * (0.4f + 0.6f * alpha);
            Vec4f c = vec4f(p->color.x, p->color.y, p->color.z, alpha * 0.85f);
            simple_renderer_solid_rect(sr, vec2f(p->pos.x - sz * 0.5f, p->pos.y - sz * 0.5f), vec2f(sz, sz), c);
        }
        simple_renderer_flush(sr);
    }

    // Additive-blended rising flames & glowing embers
    if ((fx->enabled_mask & FX_FLAMES) && fx->flames_count > 0) {
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);
        simple_renderer_set_shader(sr, SHADER_FOR_COLOR);
        for (size_t i = 0; i < fx->flames_count; ++i) {
            const Fx_Flame *f = &fx->flames[i];
            float t = fx_clampf(f->life / f->max_life, 0.0f, 1.0f);
            Vec4f c = fx_flame_color(t, f->is_ember);
            float w = f->size * (f->is_ember ? (0.5f + 0.5f * t) : (0.35f + 0.75f * t));
            float h = f->is_ember ? w : (w * (1.25f + 0.45f * (1.0f - t))); // elongated flame tongue
            simple_renderer_solid_rect(sr, vec2f(f->pos.x - w * 0.5f, f->pos.y - h * 0.5f), vec2f(w, h), c);
        }
        simple_renderer_flush(sr);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    }
}

static const char FX_SCRAMBLE_ALPHABET[] = "0123456789ABCDEF#$%&@*+=-<>?/|~";

const char *fx_transform_token_text(
    const Effects_System *fx,
    const char *src,
    size_t len,
    float token_y,
    float view_max_y,
    float view_min_y,
    char *scratch,
    size_t scratch_cap)
{
    if (!fx || len == 0 || len >= scratch_cap) return src;

    bool do_decrypt = (fx->enabled_mask & FX_DECRYPT) && fx->decrypt_active;
    bool do_glitch  = (fx->enabled_mask & FX_GLITCH) && fx->glitch_energy > 0.22f;

    if (!do_decrypt && !do_glitch) return src;

    const size_t alpha_len = sizeof(FX_SCRAMBLE_ALPHABET) - 1;
    uint32_t time_bucket = (uint32_t)(fx->time * 28.0f);
    uint32_t row_seed = (uint32_t)((int)(-token_y));

    if (do_decrypt) {
        // Normalize vertical position inside visible viewport [0.0 top .. 1.0 bottom]
        float span = view_max_y - view_min_y;
        float row_norm = (span > 1.0f) ? fx_clampf((view_max_y - token_y) / span, 0.0f, 1.0f) : 0.0f;

        bool changed = false;
        for (size_t i = 0; i < len; ++i) {
            char c = src[i];
            if (isspace((unsigned char)c) || (unsigned char)c >= 0x80) {
                scratch[i] = c;
                continue;
            }
            uint32_t h = fx_hash_u32(row_seed * 131u + (uint32_t)i * 17u);
            float jitter = (float)(h & 0xFFu) / 255.0f * 0.22f;
            float reveal_at = row_norm * 0.65f + jitter;
            if (fx->decrypt_progress < reveal_at) {
                uint32_t ch = fx_hash_u32(h ^ (time_bucket * 2654435761u));
                scratch[i] = FX_SCRAMBLE_ALPHABET[ch % alpha_len];
                changed = true;
            } else {
                scratch[i] = c;
            }
        }
        return changed ? scratch : src;
    }

    // Subtle character flicker on high glitch burst
    uint32_t threshold = (uint32_t)(fx->glitch_energy * fx->intensity * 18.0f); // ~0..36 out of 1000
    if (threshold == 0) return src;

    bool changed = false;
    for (size_t i = 0; i < len; ++i) {
        char c = src[i];
        uint32_t h = fx_hash_u32(row_seed * 97u + (uint32_t)i * 31u + time_bucket * 17u);
        if (!isspace((unsigned char)c) && (unsigned char)c < 0x80 && (h % 1000u) < threshold) {
            scratch[i] = FX_SCRAMBLE_ALPHABET[(h >> 8) % alpha_len];
            changed = true;
        } else {
            scratch[i] = c;
        }
    }
    return changed ? scratch : src;
}

void fx_get_post_params(const Effects_System *fx, float *crt_amount, float *glitch_amount, float *pulse_amount)
{
    if (crt_amount) {
        *crt_amount = (fx->enabled_mask & FX_CRT_GLOW) ? fx->intensity : 0.0f;
    }
    if (glitch_amount) {
        *glitch_amount = (fx->enabled_mask & FX_GLITCH) ? (fx->glitch_energy * fx->intensity) : 0.0f;
    }
    if (pulse_amount) {
        *pulse_amount = (fx->enabled_mask & FX_CURSOR_PULSE) ? (fx->pulse_energy * fx->intensity) : 0.0f;
    }
}

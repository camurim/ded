#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "./audio.h"

#define AUDIO_SAMPLE_RATE 44100
#define AUDIO_PI          3.14159265358979323846f

static uint32_t audio_rand_u32(uint32_t *state)
{
    uint32_t x = *state;
    if (x == 0) x = 0xCAFEBABEu;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static float audio_rand_signed(uint32_t *state)
{
    float u = (float)(audio_rand_u32(state) & 0xFFFFFFu) / (float)0x800000u;
    return u - 1.0f; // [-1.0 .. +1.0)
}

static float audio_rand_range(uint32_t *state, float lo, float hi)
{
    float t = (float)(audio_rand_u32(state) & 0xFFFFFFu) / (float)0x1000000u;
    return lo + t * (hi - lo);
}

static float audio_clampf(float v, float lo, float hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

// Synthesize crisp mechanical key strike (~38 ms)
static void synth_key_click(Audio_Buffer *buf)
{
    const size_t n = (size_t)(AUDIO_SAMPLE_RATE * 0.038f);
    buf->samples = calloc(n, sizeof(float));
    if (!buf->samples) return;
    buf->count = n;

    uint32_t rng = 0x11223344u;
    float lp = 0.0f;
    float prev_noise = 0.0f;

    for (size_t i = 0; i < n; ++i) {
        float t = (float)i / (float)AUDIO_SAMPLE_RATE;
        float noise = audio_rand_signed(&rng);

        // High-pass metallic snap (typebar hitting platen)
        float hp = noise - prev_noise;
        prev_noise = noise;
        float snap = hp * expf(-t * 320.0f) * 0.55f;

        // Short keycap/lever body thump
        lp = lp * 0.82f + noise * 0.18f;
        float body = (sinf(2.0f * AUDIO_PI * 260.0f * t) * 0.45f + lp * 0.65f) * expf(-t * 140.0f);

        // Subtle secondary mechanical rebound ~7 ms later
        float rebound = 0.0f;
        if (t > 0.007f) {
            float tr = t - 0.007f;
            rebound = hp * expf(-tr * 420.0f) * 0.25f;
        }

        buf->samples[i] = tanhf((snap + body + rebound) * 1.35f) * 0.72f;
    }
}

// Synthesize deeper spacebar / backspace thock (~52 ms)
static void synth_space_thock(Audio_Buffer *buf)
{
    const size_t n = (size_t)(AUDIO_SAMPLE_RATE * 0.052f);
    buf->samples = calloc(n, sizeof(float));
    if (!buf->samples) return;
    buf->count = n;

    uint32_t rng = 0x55667788u;
    float lp = 0.0f;

    for (size_t i = 0; i < n; ++i) {
        float t = (float)i / (float)AUDIO_SAMPLE_RATE;
        float noise = audio_rand_signed(&rng);
        lp = lp * 0.88f + noise * 0.12f;

        float thump = sinf(2.0f * AUDIO_PI * 145.0f * t) * expf(-t * 95.0f) * 0.65f;
        float clack = lp * expf(-t * 160.0f) * 0.85f;
        float click = noise * expf(-t * 450.0f) * 0.30f;

        buf->samples[i] = tanhf((thump + clack + click) * 1.25f) * 0.78f;
    }
}

// Synthesize classic carriage return slide + metallic bell "ding!" (~320 ms)
static void synth_carriage_return(Audio_Buffer *buf)
{
    const size_t n = (size_t)(AUDIO_SAMPLE_RATE * 0.320f);
    buf->samples = calloc(n, sizeof(float));
    if (!buf->samples) return;
    buf->count = n;

    uint32_t rng = 0x99AABBCCu;
    float lp = 0.0f;

    for (size_t i = 0; i < n; ++i) {
        float t = (float)i / (float)AUDIO_SAMPLE_RATE;
        float noise = audio_rand_signed(&rng);
        lp = lp * 0.85f + noise * 0.15f;

        // Brief mechanical ratchet slide at the start (~45 ms)
        float ratchet_env = expf(-t * 65.0f) * (0.6f + 0.4f * sinf(2.0f * AUDIO_PI * 110.0f * t));
        float slide = lp * ratchet_env * 0.35f;

        // Metallic typewriter bell "ding!" starting at t = 18 ms
        float bell = 0.0f;
        if (t >= 0.018f) {
            float tb = t - 0.018f;
            float env1 = expf(-tb * 11.5f);
            float env2 = expf(-tb * 18.0f);
            float env3 = expf(-tb * 28.0f);
            // Smooth 1 ms attack to avoid click
            float attack = tb < 0.001f ? (tb / 0.001f) : 1.0f;
            bell = attack * (
                sinf(2.0f * AUDIO_PI * 2180.0f * tb) * env1 * 0.42f +
                sinf(2.0f * AUDIO_PI * 4390.0f * tb) * env2 * 0.22f +
                sinf(2.0f * AUDIO_PI * 6120.0f * tb) * env3 * 0.11f
            );
        }

        buf->samples[i] = tanhf((slide + bell) * 1.15f) * 0.65f;
    }
}

static void audio_callback(void *userdata, Uint8 *stream, int len)
{
    Typewriter_Audio *audio = (Typewriter_Audio *)userdata;
    float *out = (float *)stream;
    size_t frame_count = (size_t)len / sizeof(float);

    memset(out, 0, (size_t)len);

    if (!audio->enabled || audio->volume <= 0.001f) {
        for (size_t v = 0; v < AUDIO_MAX_VOICES; ++v) {
            audio->voices[v].active = false;
        }
        return;
    }

    for (size_t v = 0; v < AUDIO_MAX_VOICES; ++v) {
        Audio_Voice *voice = &audio->voices[v];
        if (!voice->active) continue;

        const Audio_Buffer *buf = &audio->buffers[voice->kind];
        if (!buf->samples || buf->count == 0) {
            voice->active = false;
            continue;
        }

        float gain = voice->gain * audio->volume;
        for (size_t i = 0; i < frame_count; ++i) {
            size_t idx = (size_t)voice->pos;
            if (idx >= buf->count) {
                voice->active = false;
                break;
            }
            float frac = voice->pos - (float)idx;
            float s0 = buf->samples[idx];
            float s1 = (idx + 1 < buf->count) ? buf->samples[idx + 1] : 0.0f;
            out[i] += (s0 + (s1 - s0) * frac) * gain;
            voice->pos += voice->rate;
        }
    }

    // Soft limiter to prevent clipping during fast Hacker Typer bursts
    for (size_t i = 0; i < frame_count; ++i) {
        if (out[i] > 0.9f || out[i] < -0.9f) {
            out[i] = tanhf(out[i]);
        }
    }
}

static bool audio_ensure_device_open(Typewriter_Audio *audio)
{
    if (audio->initialized && audio->device != 0) return true;

    if ((SDL_WasInit(SDL_INIT_AUDIO) & SDL_INIT_AUDIO) == 0) {
        if (SDL_InitSubSystem(SDL_INIT_AUDIO) < 0) {
            fprintf(stderr, "WARNING: Audio subsystem unavailable (%s); typewriter sound disabled.\n", SDL_GetError());
            return false;
        }
    }

    SDL_AudioSpec desired = {0};
    desired.freq = AUDIO_SAMPLE_RATE;
    desired.format = AUDIO_F32SYS;
    desired.channels = 1;
    desired.samples = 512; // ~11.6 ms low-latency buffer
    desired.callback = audio_callback;
    desired.userdata = audio;

    audio->device = SDL_OpenAudioDevice(NULL, 0, &desired, NULL, 0);
    if (audio->device == 0) {
        fprintf(stderr, "WARNING: Could not open audio device (%s); typewriter sound disabled.\n", SDL_GetError());
        return false;
    }

    audio->initialized = true;
    return true;
}

void audio_init(Typewriter_Audio *audio)
{
    memset(audio, 0, sizeof(*audio));
    audio->enabled = false; // OFF by default; device is opened lazily on first enable
    audio->volume = 0.55f;
    audio->rng_state = 0x517CC1B7u;

    synth_key_click(&audio->buffers[AUDIO_SOUND_KEY]);
    synth_space_thock(&audio->buffers[AUDIO_SOUND_SPACE]);
    synth_carriage_return(&audio->buffers[AUDIO_SOUND_RETURN]);
}

void audio_shutdown(Typewriter_Audio *audio)
{
    audio->enabled = false;
    if (audio->initialized && audio->device != 0) {
        SDL_PauseAudioDevice(audio->device, 1);
        SDL_CloseAudioDevice(audio->device);
        audio->device = 0;
        audio->initialized = false;
    }
    for (int i = 0; i < AUDIO_SOUND_COUNT; ++i) {
        free(audio->buffers[i].samples);
        audio->buffers[i].samples = NULL;
        audio->buffers[i].count = 0;
    }
}

void audio_set_enabled(Typewriter_Audio *audio, bool enabled)
{
    if (enabled) {
        if (!audio_ensure_device_open(audio)) {
            audio->enabled = false;
            return;
        }
        audio->enabled = true;
        SDL_PauseAudioDevice(audio->device, 0);
    } else {
        audio->enabled = false;
        if (audio->initialized && audio->device != 0) {
            SDL_PauseAudioDevice(audio->device, 1);
        }
    }
}

void audio_toggle(Typewriter_Audio *audio)
{
    audio_set_enabled(audio, !audio->enabled);
}

bool audio_is_enabled(const Typewriter_Audio *audio)
{
    return audio->enabled;
}

void audio_set_volume(Typewriter_Audio *audio, float volume)
{
    audio->volume = audio_clampf(volume, 0.0f, 1.0f);
}

void audio_play(Typewriter_Audio *audio, Audio_Sound_Kind kind)
{
    if (!audio->initialized || !audio->enabled) return;
    if (kind < 0 || kind >= AUDIO_SOUND_COUNT) return;

    float rate = 1.0f;
    float gain = 1.0f;
    if (kind == AUDIO_SOUND_KEY) {
        rate = audio_rand_range(&audio->rng_state, 0.90f, 1.12f);
        gain = audio_rand_range(&audio->rng_state, 0.85f, 1.05f);
    } else if (kind == AUDIO_SOUND_SPACE) {
        rate = audio_rand_range(&audio->rng_state, 0.94f, 1.06f);
        gain = 1.0f;
    } else if (kind == AUDIO_SOUND_RETURN) {
        rate = audio_rand_range(&audio->rng_state, 0.98f, 1.02f);
        gain = 0.95f;
    }

    SDL_LockAudioDevice(audio->device);
    // Find free voice slot, or steal the oldest active voice
    size_t slot = 0;
    float max_pos = -1.0f;
    bool found_free = false;
    for (size_t i = 0; i < AUDIO_MAX_VOICES; ++i) {
        if (!audio->voices[i].active) {
            slot = i;
            found_free = true;
            break;
        }
        if (audio->voices[i].pos > max_pos) {
            max_pos = audio->voices[i].pos;
            slot = i;
        }
    }
    (void)found_free;

    audio->voices[slot].active = true;
    audio->voices[slot].kind = kind;
    audio->voices[slot].pos = 0.0f;
    audio->voices[slot].rate = rate;
    audio->voices[slot].gain = gain;
    SDL_UnlockAudioDevice(audio->device);
}

#ifndef AUDIO_H_
#define AUDIO_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <SDL2/SDL.h>

typedef enum {
    AUDIO_SOUND_KEY = 0,
    AUDIO_SOUND_SPACE,
    AUDIO_SOUND_RETURN,
    AUDIO_SOUND_COUNT,
} Audio_Sound_Kind;

#define AUDIO_MAX_VOICES 16

typedef struct {
    float *samples;
    size_t count;
} Audio_Buffer;

typedef struct {
    bool active;
    Audio_Sound_Kind kind;
    float pos;      // fractional sample index (supports pitch variation)
    float rate;     // playback speed multiplier (e.g. 0.92 .. 1.08)
    float gain;
} Audio_Voice;

typedef struct {
    SDL_AudioDeviceID device;
    bool initialized;
    bool enabled;   // starts false (OFF by default)
    float volume;   // 0.0 .. 1.0

    Audio_Buffer buffers[AUDIO_SOUND_COUNT];
    Audio_Voice voices[AUDIO_MAX_VOICES];
    uint32_t rng_state;
} Typewriter_Audio;

// Initialize audio buffers and open SDL audio device (gracefully degrades if no audio device).
void audio_init(Typewriter_Audio *audio);
void audio_shutdown(Typewriter_Audio *audio);

void audio_set_enabled(Typewriter_Audio *audio, bool enabled);
void audio_toggle(Typewriter_Audio *audio);
bool audio_is_enabled(const Typewriter_Audio *audio);
void audio_set_volume(Typewriter_Audio *audio, float volume);

void audio_play(Typewriter_Audio *audio, Audio_Sound_Kind kind);

#endif // AUDIO_H_

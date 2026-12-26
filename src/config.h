#ifndef CONFIG_H_
#define CONFIG_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "./effects.h"
#include "./spell.h"

typedef struct {
    uint32_t fx_mask;
    float fx_intensity;
    bool sound_enabled;
    Spell_Mode spell_mode;
    bool word_wrap;
    size_t wrap_cols;
    bool show_hidden;
    size_t hacker_chunk;
    bool fullscreen;
} App_Config;

void config_defaults(App_Config *cfg);
bool config_get_path(char *out_buf, size_t out_cap, bool create_dir);
bool config_load(App_Config *cfg);
bool config_save(const App_Config *cfg);
bool config_reset(App_Config *cfg);

#endif // CONFIG_H_

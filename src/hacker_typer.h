#ifndef HACKER_TYPER_H_
#define HACKER_TYPER_H_

#include <stdbool.h>
#include <stddef.h>
#include "./common.h"

#define HT_DEFAULT_CHUNK_SIZE 3
#define HT_MIN_CHUNK_SIZE     1
#define HT_MAX_CHUNK_SIZE     16
#define HT_MAX_FILE_BYTES     (2 * 1024 * 1024) // 2 MB cap per file

typedef struct {
    char **items;
    size_t count;
    size_t capacity;
} Ht_File_Queue;

typedef struct {
    bool active;
    bool initialized;

    Ht_File_Queue queue;
    size_t current_file_index;

    String_Builder source;
    size_t source_cursor;

    size_t chunk_size;
} Hacker_Typer;

void ht_init(Hacker_Typer *ht);
void ht_free(Hacker_Typer *ht);
void ht_set_chunk_size(Hacker_Typer *ht, size_t chunk_size);
void ht_adjust_chunk_size(Hacker_Typer *ht, int delta);

// Load either a single file or recursively scan a project directory
Errno ht_load_file(Hacker_Typer *ht, const char *file_path);
Errno ht_load_dir(Hacker_Typer *ht, const char *dir_path);

// Load current file into `ht->source` and reset `ht->source_cursor`
Errno ht_load_current_file(Hacker_Typer *ht);

// Advance/rewind in the file queue (wraps around)
Errno ht_next_file(Hacker_Typer *ht);
Errno ht_prev_file(Hacker_Typer *ht);

// Current file path in queue (or NULL if empty)
const char *ht_current_path(const Hacker_Typer *ht);

// True when current file has been completely revealed
bool ht_at_file_end(const Hacker_Typer *ht);

// Extract next chunk of real code into `out_buf` (returns bytes written, 0 if at EOF).
// Sets `*out_has_newline` if the chunk included a newline.
size_t ht_next_chunk(Hacker_Typer *ht, char *out_buf, size_t out_cap, bool *out_has_newline);

// Step back 1 character when user presses Backspace
void ht_step_back(Hacker_Typer *ht);

// Helpers exposed for testing/filtering
bool ht_is_ignored_dir_name(const char *name);
bool ht_is_binary_extension(const char *file_path);
bool ht_buffer_looks_binary(const char *buf, size_t len);

#endif // HACKER_TYPER_H_

#ifndef BP_SUPPORT_MP3_PCM_H
#define BP_SUPPORT_MP3_PCM_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    int16_t *samples;
    size_t bytes;
    int channels;
    int sample_rate;
} bp_mp3_pcm_t;

/* Output must be empty; on failure it remains empty. Caller owns samples. */
bool bp_mp3_pcm_decode(const uint8_t *input, size_t size, bp_mp3_pcm_t *out);
bool bp_mp3_pcm_load(const char *path, bp_mp3_pcm_t *out);
#endif

/* BPB MP3 frame-loader implementation by wahltho (2026); CDDL-1.0. */

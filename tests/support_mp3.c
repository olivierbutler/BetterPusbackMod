#include "../src/support/mp3_pcm.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int
main(int argc, char **argv)
{
    assert(argc == 5);
    bp_mp3_pcm_t pcm = {0};
    assert(bp_mp3_pcm_load(argv[1], &pcm));
    assert(pcm.bytes == strtoull(argv[2], NULL, 10));
    assert(pcm.channels == atoi(argv[3]));
    assert(pcm.sample_rate == atoi(argv[4]));
    uint64_t hash = UINT64_C(14695981039346656037);
    for (size_t i = 0; i < pcm.bytes; ++i) {
        hash ^= ((uint8_t *)pcm.samples)[i];
        hash *= UINT64_C(1099511628211);
    }
    printf("MP3 PCM %zu %d %d %016llx\n", pcm.bytes, pcm.channels,
        pcm.sample_rate, (unsigned long long)hash);
    free(pcm.samples);
    FILE *f = fopen(argv[1], "rb");
    assert(f && !fseek(f, 0, SEEK_END));
    long len = ftell(f);
    assert(len > 1 && !fseek(f, 0, SEEK_SET));
    uint8_t *input = malloc(len);
    assert(input && fread(input, 1, len, f) == (size_t)len);
    fclose(f);
    memset(&pcm, 0, sizeof(pcm));
    assert(!bp_mp3_pcm_decode(input, 1, &pcm));
    assert(!bp_mp3_pcm_decode(input, len - 1, &pcm));
    assert(!pcm.samples && !pcm.bytes);
    assert(!bp_mp3_pcm_decode((const uint8_t *)"not an mp3", 10, &pcm));
    /* A complete MPEG-1 mono frame with an impossible granule bit count. */
    uint8_t invalid[104] = {0xff, 0xfb, 0x10, 0xc0};
    invalid[6] = 0xff; invalid[7] = 0xf0;
    assert(!bp_mp3_pcm_decode(invalid, sizeof(invalid), &pcm));
    /* Tag size/metadata detection occurs at the end of real frames. */
    uint8_t *tagged = calloc(1, (size_t)len + 160);
    assert(tagged);
    memcpy(tagged, input, len);
    memcpy(tagged + len, "APETAGEX", 8);
    tagged[len + 8] = 0xd0; tagged[len + 9] = 0x07;
    tagged[len + 12] = 32;
    memcpy(tagged + len + 32, "TAG", 3);
    assert(bp_mp3_pcm_decode(tagged, len + 160, &pcm));
    assert(pcm.bytes == strtoull(argv[2], NULL, 10));
    free(pcm.samples);
    free(tagged);
    /* A fixed small corpus of altered encoded bytes must never crash. */
    uint32_t prng = UINT32_C(0xac31f42d);
    size_t trial_size = (size_t)len < 4096 ? (size_t)len : 4096;
    uint8_t *trial = malloc(trial_size);
    assert(trial);
    for (unsigned i = 0; i < 128; ++i) {
        memcpy(trial, input, trial_size);
        for (unsigned n = 0; n < 4; ++n) {
            prng = prng * UINT32_C(1664525) + UINT32_C(1013904223);
            trial[(prng >> 8) % trial_size] ^= (uint8_t)(prng | 1);
        }
        memset(&pcm, 0, sizeof(pcm));
        if (bp_mp3_pcm_decode(trial, trial_size, &pcm))
            free(pcm.samples);
        else
            assert(!pcm.samples && !pcm.bytes);
    }
    free(trial);
    free(input);
    return 0;
}

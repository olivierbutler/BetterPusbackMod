/* Valid audio only: exercise the pinned frame decoder, not its broken loader. */
#include "minimp3.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    assert(argc == 5);
    FILE *f = fopen(argv[1], "rb");
    assert(f && !fseek(f, 0, SEEK_END));
    long length = ftell(f);
    assert(length > 0 && !fseek(f, 0, SEEK_SET));
    uint8_t *input = calloc(1, (size_t)length + 64);
    assert(input && fread(input, 1, length, f) == (size_t)length);
    fclose(f);
    mp3_decoder_t dec = mp3_create();
    assert(dec);
    int16_t pcm[MP3_MAX_SAMPLES_PER_FRAME];
    long pos = 0;
    size_t bytes = 0;
    uint64_t hash = UINT64_C(14695981039346656037);
    int channels = atoi(argv[3]), rate = atoi(argv[4]);
    while (pos < length) {
        mp3_info_t info = {0};
        int n = mp3_decode((mp3_decoder_t *)dec, input + pos,
            (int)(length - pos), pcm, &info);
        assert(n > 0 && n <= length - pos && info.audio_bytes > 0 &&
            info.audio_bytes <= (int)sizeof(pcm) && info.channels == channels &&
            info.sample_rate == rate);
        for (int i = 0; i < info.audio_bytes; ++i) {
            hash ^= ((uint8_t *)pcm)[i];
            hash *= UINT64_C(1099511628211);
        }
        bytes += (size_t)info.audio_bytes;
        pos += n;
    }
    mp3_done((mp3_decoder_t *)dec);
    free(input);
    assert(bytes == strtoull(argv[2], NULL, 10));
    printf("MP3 PCM %zu %d %d %016llx\n", bytes, channels, rate,
        (unsigned long long)hash);
    return 0;
}

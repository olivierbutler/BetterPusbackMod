#include "mp3_pcm.h"
#include "minimp3.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t
read_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
        ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* APEv2 size includes its footer but excludes its optional header. */
static bool
at_ape_tag(const uint8_t *p, size_t remaining)
{
    if (remaining >= 128 && memcmp(p + remaining - 128, "TAG", 3) == 0)
        remaining -= 128;
    if (remaining < 32)
        return false;
    const uint8_t *footer = p + remaining - 32;
    if (memcmp(footer, "APETAGEX", 8) != 0 ||
        read_le32(footer + 8) != 2000)
        return false;
    size_t tag_size = read_le32(footer + 12);
    if (tag_size < 32)
        return false;
    if (tag_size == remaining)
        return true;
    return remaining >= 64 && tag_size == remaining - 32 &&
        memcmp(p, "APETAGEX", 8) == 0 &&
        read_le32(p + 8) == 2000 && read_le32(p + 12) == tag_size;
}

bool
bp_mp3_pcm_decode(const uint8_t *input, size_t size, bp_mp3_pcm_t *out)
{
    bp_mp3_pcm_t pcm = {0};
    size_t pos = 0, capacity = 0;
    int16_t frame[MP3_MAX_SAMPLES_PER_FRAME];
    mp3_decoder_t decoder;
    bool ok = false;

    if (!input || !out || size == 0 || size > INT_MAX)
        return false;
    /* Skip a leading ID3v2 tag, not arbitrary junk between frames. */
    if (size >= 10 && memcmp(input, "ID3", 3) == 0) {
        size_t tag = 0;
        if (input[3] < 2 || input[3] > 4)
            return false;
        for (size_t i = 6; i < 10; ++i) {
            if (input[i] & 0x80)
                return false;
            tag = (tag << 7) | input[i];
        }
        pos = 10 + tag + ((input[3] == 4 && (input[5] & 0x10)) ? 10 : 0);
        if (pos >= size)
            return false;
    }
    if (pos >= size || !(decoder = mp3_create()))
        return false;

    while (pos < size) {
        /* Recognize ID3v1 only at a frame boundary. */
        if (pcm.bytes && size - pos == 128 &&
            memcmp(input + pos, "TAG", 3) == 0)
            break;
        if (pcm.bytes && at_ape_tag(input + pos, size - pos))
            break;
        mp3_info_t info = {0};
        int consumed = mp3_decode(decoder, input + pos, (int)(size - pos),
            frame, &info);
        if (consumed <= 0 || (size_t)consumed > size - pos ||
            (info.channels != 1 && info.channels != 2) ||
            info.sample_rate <= 0 || info.sample_rate > 48000 ||
            info.audio_bytes <= 0 || (size_t)info.audio_bytes > sizeof(frame) ||
            info.audio_bytes % (2 * info.channels) != 0)
            goto done;
        if (!pcm.bytes) {
            pcm.channels = info.channels;
            pcm.sample_rate = info.sample_rate;
        } else if (pcm.channels != info.channels ||
            pcm.sample_rate != info.sample_rate) {
            goto done;
        }
        if ((size_t)info.audio_bytes > (size_t)INT_MAX - pcm.bytes)
            goto done;
        size_t needed = pcm.bytes + (size_t)info.audio_bytes;
        if (needed > capacity) {
            size_t next = capacity ? capacity : sizeof(frame);
            while (next < needed)
                next = next > INT_MAX / 2 ? INT_MAX : next * 2;
            void *p = realloc(pcm.samples, next);
            if (!p)
                goto done;
            pcm.samples = p;
            capacity = next;
        }
        memcpy((uint8_t *)pcm.samples + pcm.bytes, frame, info.audio_bytes);
        pcm.bytes = needed;
        pos += (size_t)consumed;
    }
    ok = pcm.bytes != 0;
done:
    mp3_done(decoder);
    if (ok)
        *out = pcm;
    else
        free(pcm.samples);
    return ok;
}

bool
bp_mp3_pcm_load(const char *path, bp_mp3_pcm_t *out)
{
    FILE *fp = fopen(path, "rb");
    uint8_t *data = NULL;
    long length;
    bool ok = false;
    if (!fp)
        return false;
    if (!fseek(fp, 0, SEEK_END) && (length = ftell(fp)) > 0 &&
        length <= INT_MAX && !fseek(fp, 0, SEEK_SET) &&
        (data = malloc((size_t)length)) &&
        fread(data, 1, (size_t)length, fp) == (size_t)length)
        ok = bp_mp3_pcm_decode(data, (size_t)length, out);
    free(data);
    fclose(fp);
    return ok;
}

/* BPB MP3 frame-loader implementation by wahltho (2026); CDDL-1.0. */

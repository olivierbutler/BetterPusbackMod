#ifndef BP_SUPPORT_MINIMP3_H
#define BP_SUPPORT_MINIMP3_H

#define MP3_MAX_SAMPLES_PER_FRAME (1152*2)

typedef struct _mp3_info {
    int sample_rate;
    int channels;
    int audio_bytes;  // generated amount of audio per frame
} mp3_info_t;

typedef void* mp3_decoder_t;

#define mp3_create bp_support_mp3_create
#define mp3_decode bp_support_mp3_decode
#define mp3_done bp_support_mp3_done
extern mp3_decoder_t mp3_create(void);
extern int mp3_decode(mp3_decoder_t dec, const void *buf, int bytes, signed short *out, mp3_info_t *info);
extern void mp3_done(mp3_decoder_t dec);
#define mp3_free(dec) do { mp3_done(dec); dec = NULL; } while(0)

#endif//BP_SUPPORT_MINIMP3_H

/* Modified for BPB by wahltho (2026); LGPL-2.1-or-later. */

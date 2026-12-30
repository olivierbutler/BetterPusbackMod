/*
 * CDDL HEADER START
 *
 * The contents of this file are subject to the terms of the
 * Common Development and Distribution License, Version 1.0 only
 * (the "License").  You may not use this file except in compliance
 * with the License.
 *
 * You can obtain a copy of the license in the file COPYING
 * or http://www.opensource.org/licenses/CDDL-1.0.
 * See the License for the specific language governing permissions
 * and limitations under the License.
 *
 * When distributing Covered Code, include this CDDL HEADER in each
 * file and include the License file COPYING.
 * If applicable, add the following below this CDDL HEADER, with the
 * fields enclosed by brackets "[]" replaced with your own identifying
 * information: Portions Copyright [yyyy] [name of copyright owner]
 *
 * CDDL HEADER END
 */
/*
 * Copyright 2019 Saso Kiselkov. All rights reserved.
 */

#include <stdio.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

#include <alc.h>
#include <alext.h>
#include <efx.h>

#include <opusfile.h>

#include "base.h"
#include "riff.h"
#include "clock.h"
#include "audio.h"
#include "mp3_pcm.h"

#define	WAVE_ID	FOURCC("WAVE")
#define	FMT_ID	FOURCC("fmt ")
#define	DATA_ID	FOURCC("data")

#define	READ_BUFSZ	((1024 * 1024) / sizeof (opus_int16))	/* bytes */

#define	WAV_OP_PARAM(al_op, al_param_name, err_ret, ...) \
	do { \
		ALuint err; \
		alc_t sav; \
		memset(&sav, 0, sizeof (sav)); \
		if (wav == NULL || wav->alsrc == 0) \
			return err_ret; \
		VERIFY(ctx_save(wav->alc, &sav)); \
		al_op(wav->alsrc, al_param_name, __VA_ARGS__); \
		if ((err = alGetError()) != AL_NO_ERROR) { \
			logMsg("Error performing " #al_op "(" #al_param_name \
			    ") on WAV %s, error 0x%x.", wav->name, err); \
			VERIFY(ctx_restore(wav->alc, &sav)); \
			return err_ret; \
		} \
		VERIFY(ctx_restore(wav->alc, &sav)); \
	} while (0)

#define	WAV_SET_PARAM(al_op, al_param_name, ...) \
	WAV_OP_PARAM(al_op, al_param_name, , __VA_ARGS__)

struct alc {
	ALCdevice	*dev;
	ALCcontext	*ctx;
	bool_t		thr_local;
};

/*
 * ctx_save/ctx_restore must be used to bracket all OpenAL calls. This makes
 * sure private contexts are handled properly (when in use). If shared
 * contexts are used, these functions are no-ops.
 */
static bool_t
ctx_save(alc_t *alc, alc_t *sav)
{
	ALuint err;

	ASSERT(sav != NULL);

	/* Thread-local contexts do not switch */
	if (alc != NULL && alc->thr_local)
		return (B_TRUE);

	(void) alGetError(); /* cleanup after other OpenAL users */

	if (alc != NULL && alc->ctx == NULL)
		return (B_TRUE);

	sav->ctx = alcGetCurrentContext();
	/* Avoid ctx_save recursion */
	if (alc != NULL && sav->ctx == alc->ctx)
		return (B_TRUE);

	if (sav->ctx != NULL) {
		sav->dev = alcGetContextsDevice(sav->ctx);
		VERIFY(sav->dev != NULL);
	} else {
		sav->dev = NULL;
	}

	if (alc != NULL) {
		ASSERT(alc->ctx != NULL);
		ALCboolean switched = alcMakeContextCurrent(alc->ctx);
		if ((err = alcGetError(alc->dev)) != ALC_NO_ERROR || !switched) {
			logMsg("Error switching to my audio context (0x%x)",
			    err);
			(void)alcMakeContextCurrent(sav->ctx);
			return (B_FALSE);
		}
	}

	return (B_TRUE);
}

static bool_t
ctx_restore(alc_t *alc, alc_t *sav)
{
	ALuint err;

	ASSERT(sav != NULL);

	/* Thread-local contexts do not switch, or nothing to restore */
	if (alc != NULL && (alc->thr_local || alc->ctx == NULL))
		return (B_TRUE);

	/* Avoid ctx_restore recursion */
	if (alc != NULL && sav->ctx == alc->ctx)
		return (B_TRUE);

	if (sav->ctx != NULL) {
		ALCboolean switched = alcMakeContextCurrent(sav->ctx);
		VERIFY(sav->dev != NULL);
		if ((err = alcGetError(sav->dev)) != ALC_NO_ERROR || !switched) {
			logMsg("Error restoring shared audio context (0x%x)",
			    err);
			return (B_FALSE);
		}
	} else if (alc != NULL && !alcMakeContextCurrent(NULL)) {
		return (B_FALSE);
	}

	return (B_TRUE);
}

char **
openal_list_output_devs(size_t *num_p)
{
	char **devs = NULL;
	size_t num = 0;

	for (const char *device = alcGetString(NULL, ALC_ALL_DEVICES_SPECIFIER);
	    device != NULL && *device != 0; device += strlen(device) + 1) {
		devs = realloc(devs, (num + 1) * sizeof (*devs));
		devs[num] = strdup(device);
		num++;
	}

	*num_p = num;
	return (devs);
}

alc_t *
openal_init(const char *devname, bool_t shared)
{
	return (openal_init2(devname, shared, NULL, B_FALSE));
}

alc_t *
openal_init2(const char *devname, bool_t shared, const int *attrs,
    bool_t thr_local)
{
	alc_t	*alc;
	alc_t	sav;

	VERIFY(!shared || !thr_local);
	/* Clear error state */
	if (shared)
		alGetError();

	memset(&sav, 0, sizeof (sav));
	if (!thr_local && !ctx_save(NULL, &sav))
		return (NULL);

	alc = safe_calloc(1, sizeof (*alc));
	alc->thr_local = thr_local;

	if (!shared || sav.ctx == NULL) {
		ALCdevice *dev = NULL;
		ALCcontext *ctx = NULL;
		ALuint err;

		dev = alcOpenDevice(devname);
		if (dev == NULL) {
			logMsg("Cannot init audio system: device open failed.");
			free(alc);
			if (!thr_local)
				(void) ctx_restore(NULL, &sav);
			return (B_FALSE);
		}
		ctx = alcCreateContext(dev, attrs);
		if ((err = alcGetError(dev)) != ALC_NO_ERROR || ctx == NULL) {
			logMsg("Cannot init audio system: create context "
			    "failed (0x%x)", err);
			if (ctx != NULL)
				alcDestroyContext(ctx);
			alcCloseDevice(dev);
			free(alc);
			(void) ctx_restore(NULL, &sav);
			return (B_FALSE);
		}
		VERIFY(ctx != NULL);
		/* No current context, install our own */
		if (!thr_local && shared && sav.ctx == NULL) {
			sav.ctx = ctx;
			sav.dev = dev;
			ALCboolean installed = alcMakeContextCurrent(sav.ctx);
			VERIFY(sav.dev != NULL);
			if ((err = alcGetError(sav.dev)) != ALC_NO_ERROR || !installed) {
				logMsg("Error installing shared audio context "
				    "(0x%x)", err);
				alcMakeContextCurrent(NULL);
				alcDestroyContext(ctx);
				alcCloseDevice(dev);
				free(alc);
				return (B_FALSE);
			}
		}
		if (!shared) {
			alc->dev = dev;
			alc->ctx = ctx;
		}
		if (thr_local) {
			VERIFY3U(alcSetThreadContext(ctx), ==, ALC_TRUE);
		}
	}

	if (!thr_local && !ctx_restore(alc, &sav)) {
		if (!shared) {
			alcDestroyContext(alc->ctx);
			alcCloseDevice(alc->dev);
		}
		free(alc);
		return (NULL);
	}

	return (alc);
}

void
openal_fini(alc_t *alc)
{
	ASSERT(alc != NULL);

	if (alc->thr_local)
		alcSetThreadContext(NULL);
	if (alc->dev != NULL) {
		alcDestroyContext(alc->ctx);
		alcCloseDevice(alc->dev);
	}
	free(alc);
}

static bool_t
check_audio_fmt(const wav_fmt_hdr_t *fmt, const char *filename)
{
	/* format support check */
	if (fmt->datafmt != 1 ||
	    (fmt->n_channels != 1 && fmt->n_channels != 2) ||
	    (fmt->bps != 8 && fmt->bps != 16)) {
		logMsg("Error loading WAV file \"%s\": unsupported audio "
		    "format.", filename);
		return (B_FALSE);
	}
	return (B_TRUE);
}

static void
wav_delete_al_bufs(wav_t *wav)
{
	if (wav->alsrc != 0) {
		alSourceStop(wav->alsrc);
		alDeleteSources(1, &wav->alsrc);
		wav->alsrc = 0;
	}
	if (wav->albuf != 0) {
		alDeleteBuffers(1, &wav->albuf);
		wav->albuf = 0;
	}
}

static bool_t
wav_gen_al_bufs(wav_t *wav, const void *buf, size_t bufsz, const char *filename)
{
	ALuint err;
	ALfloat zeroes[3] = { 0.0, 0.0, 0.0 };
	alc_t sav = {0};

	if (!ctx_save(wav->alc, &sav))
		return (B_FALSE);

	alGenBuffers(1, &wav->albuf);
	if ((err = alGetError()) != AL_NO_ERROR) {
		logMsg("Error loading WAV file %s: alGenBuffers failed (0x%x).",
		    filename, err);
		goto failed;
	}
	if (wav->fmt.bps == 16) {
		alBufferData(wav->albuf, wav->fmt.n_channels == 2 ?
		    AL_FORMAT_STEREO16 : AL_FORMAT_MONO16, buf, bufsz,
		    wav->fmt.srate);
	} else {
		alBufferData(wav->albuf, wav->fmt.n_channels == 2 ?
		    AL_FORMAT_STEREO8 : AL_FORMAT_MONO8, buf, bufsz,
		    wav->fmt.srate);
	}

	if ((err = alGetError()) != AL_NO_ERROR) {
		logMsg("Error loading WAV file %s: alBufferData failed (0x%x).",
		    filename, err);
		goto failed;
	}

	alGenSources(1, &wav->alsrc);
	if ((err = alGetError()) != AL_NO_ERROR) {
		logMsg("Error loading WAV file %s: alGenSources failed (0x%x).",
		    filename, err);
		goto failed;
	}
#define	CHECK_ERROR(stmt) \
	do { \
		stmt; \
		if ((err = alGetError()) != AL_NO_ERROR) { \
			logMsg("Error loading WAV file %s, \"%s\" failed " \
			    "with error 0x%x", filename, #stmt, err); \
			goto failed; \
		} \
	} while (0)
	CHECK_ERROR(alSourcei(wav->alsrc, AL_BUFFER, wav->albuf));
	CHECK_ERROR(alSourcef(wav->alsrc, AL_PITCH, 1.0));
	CHECK_ERROR(alSourcef(wav->alsrc, AL_GAIN, 1.0));
	CHECK_ERROR(alSourcei(wav->alsrc, AL_LOOPING, 0));
	CHECK_ERROR(alSourcefv(wav->alsrc, AL_POSITION, zeroes));
	CHECK_ERROR(alSourcefv(wav->alsrc, AL_VELOCITY, zeroes));

	if (ctx_restore(wav->alc, &sav))
		return (B_TRUE);

	/* A failed restore is a failed load; delete only in our own context. */
	alc_t tmp = {0};
	if (ctx_save(wav->alc, &tmp))
		wav_delete_al_bufs(wav);
	(void)ctx_restore(wav->alc, &sav);
	return (B_FALSE);
failed:
	wav_delete_al_bufs(wav);
	if (!ctx_restore(wav->alc, &sav))
		(void)ctx_restore(wav->alc, &sav);
	return (B_FALSE);
}

static wav_t *
wav_load_opus(const char *filename, alc_t *alc)
{
	wav_t *wav;
	int error;
	OggOpusFile *file = op_open_file(filename, &error);
	const OpusHead *head;
	unsigned sz = 0, cap = 0;
	opus_int16 *pcm = NULL;

	if (file == NULL) {
		logMsg("Error reading OPUS file \"%s\": op_open_file error %d",
		    filename, error);
		return (NULL);
	}
	head = op_head(file, 0);
	VERIFY(head != NULL);

	wav = safe_calloc(1, sizeof (*wav));
	wav->alc = alc;

	/* fake a wav_fmt_hdr_t from the OpusHead object */
	wav->fmt.datafmt = 1;
	wav->fmt.n_channels = head->channel_count;
	wav->fmt.srate = 48000;		/* Opus always outputs 48 kHz! */
	wav->fmt.bps = 16;
	wav->fmt.byte_rate = (wav->fmt.srate * wav->fmt.bps *
	    wav->fmt.n_channels) / 8;

	if (!check_audio_fmt(&wav->fmt, filename))
		goto errout;
	for (int link = 0; link < op_link_count(file); ++link) {
		const OpusHead *link_head = op_head(file, link);
		if (link_head == NULL ||
		    link_head->channel_count != wav->fmt.n_channels)
			goto errout;
	}

	for (;;) {
		int op_read_sz, link;

		/*
		 * opusfile asks us to keep at least 120ms of buffer space
		 * available, so /8 gives us 125ms
		 */
		if (sz + ((wav->fmt.srate * wav->fmt.n_channels) / 8) >= cap) {
			if (cap > INT_MAX / sizeof (*pcm) - READ_BUFSZ)
				goto errout;
			cap += READ_BUFSZ;
			opus_int16 *next = realloc(pcm, cap * sizeof (*pcm));
			if (next == NULL)
				goto errout;
			pcm = next;
		}
		op_read_sz = op_read(file, &pcm[sz], cap - sz, &link);
		if (op_read_sz > 0) {
			const OpusHead *link_head = op_head(file, link);
			if (link_head == NULL ||
			    link_head->channel_count != wav->fmt.n_channels)
				goto errout;
			sz += op_read_sz * wav->fmt.n_channels;
		} else
			break;
	}
	wav->duration = ((double)((sz - head->pre_skip) /
	    wav->fmt.n_channels)) / wav->fmt.srate;

	if (head->pre_skip >= sz || !wav_gen_al_bufs(wav,
	    &pcm[head->pre_skip], (sz - head->pre_skip) * sizeof (*pcm), filename))
		goto errout;

	free(pcm);
	op_free(file);

	return (wav);
errout:
	free(pcm);
	if (wav != NULL)
		wav_free(wav);
	if (file != NULL)
		op_free(file);
	return (NULL);
}

static wav_t *
wav_load_mp3(const char *filename, alc_t *alc)
{
	bp_mp3_pcm_t pcm = {0};
	wav_t *wav;

	if (!bp_mp3_pcm_load(filename, &pcm)) {
		logMsg("Error decoding MP3 file %s", filename);
		return (NULL);
	}
	wav = safe_calloc(1, sizeof (*wav));
	wav->alc = alc;
	wav->fmt.datafmt = 1;
	wav->fmt.n_channels = pcm.channels;
	wav->fmt.srate = pcm.sample_rate;
	wav->fmt.bps = 16;
	wav->fmt.byte_rate = pcm.sample_rate * pcm.channels * 2;
	wav->duration = (double)(pcm.bytes / (2 * pcm.channels)) /
	    pcm.sample_rate;
	if (!wav_gen_al_bufs(wav, pcm.samples, pcm.bytes, filename)) {
		wav_free(wav);
		wav = NULL;
	}
	free(pcm.samples);
	return (wav);
}

static wav_t *
wav_load_wav(const char *filename, alc_t *alc)
{
	wav_t *wav = NULL;
	FILE *fp;
	size_t filesz;
	riff_chunk_t *riff = NULL;
	uint8_t *filebuf = NULL;
	riff_chunk_t *chunk;
	int sample_sz;

	if ((fp = fopen(filename, "rb")) == NULL) {
		logMsg("Error loading WAV file \"%s\": can't open file: %s",
		    filename, strerror(errno));
		return (NULL);
	}

	long length;
	if (fseek(fp, 0, SEEK_END) != 0 || (length = ftell(fp)) <= 0 ||
	    length > INT_MAX || fseek(fp, 0, SEEK_SET) != 0)
		goto errout;
	filesz = (size_t)length;

	if ((wav = safe_calloc(1, sizeof (*wav))) == NULL)
		goto errout;
	wav->alc = alc;
	if ((filebuf = safe_malloc(filesz)) == NULL)
		goto errout;
	if (fread(filebuf, 1, filesz, fp) != filesz)
		goto errout;
	if ((riff = riff_parse(WAVE_ID, filebuf, filesz)) == NULL) {
		logMsg("Error loading WAV file \"%s\": file doesn't appear "
		    "to be valid RIFF.", filename);
		goto errout;
	}

	chunk = riff_find_chunk(riff, FMT_ID, 0);
	if (chunk == NULL || chunk->datasz < sizeof (wav->fmt)) {
		logMsg("Error loading WAV file \"%s\": file missing or "
		    "malformed `fmt ' chunk.", filename);
		goto errout;
	}
	memcpy(&wav->fmt, chunk->data, sizeof (wav->fmt));
	if (riff->bswap) {
		wav->fmt.datafmt = BSWAP16(wav->fmt.datafmt);
		wav->fmt.n_channels = BSWAP16(wav->fmt.n_channels);
		wav->fmt.srate = BSWAP32(wav->fmt.srate);
		wav->fmt.byte_rate = BSWAP32(wav->fmt.byte_rate);
		wav->fmt.bps = BSWAP16(wav->fmt.bps);
	}

	if (!check_audio_fmt(&wav->fmt, filename))
		goto errout;

	/*
	 * Check the DATA chunk is present and contains the correct number
	 * of samples.
	 */
	sample_sz = (wav->fmt.n_channels * wav->fmt.bps) / 8;
	chunk = riff_find_chunk(riff, DATA_ID, 0);
	if (chunk == NULL || (chunk->datasz & (sample_sz - 1)) != 0) {
		logMsg("Error loading WAV file %s: `data' chunk missing or "
		    "contains bad number of samples.", filename);
		goto errout;
	}

	wav->duration = ((double)(chunk->datasz / sample_sz)) / wav->fmt.srate;

	/* BSWAP the samples if necessary */
	if (riff->bswap && wav->fmt.bps == 16) {
		for (uint16_t *s = (uint16_t *)chunk->data;
		    (uint8_t *)s < chunk->data + chunk->datasz;
		    s++)
			*s = BSWAP16(*s);
	}

	if (!wav_gen_al_bufs(wav, chunk->data, chunk->datasz, filename))
		goto errout;

	riff_free_chunk(riff);
	free(filebuf);
	fclose(fp);

	return (wav);

errout:
	if (riff != NULL)
		riff_free_chunk(riff);
	if (filebuf != NULL)
		free(filebuf);
	wav_free(wav);
	fclose(fp);

	return (NULL);
}

/*
 * Loads a WAV file from a file and returns a buffered representation
 * ready to be passed to OpenAL. Currently we only support mono or
 * stereo raw PCM (uncompressed) WAV files.
 */
wav_t *
wav_load(const char *filename, const char *descr_name, alc_t *alc)
{
	const char *dot = strrchr(filename, '.');
	wav_t *wav;

	ASSERT(alc != NULL);

	if (dot != NULL && (strcmp(&dot[1], "opus") == 0 ||
	    strcmp(&dot[1], "OPUS") == 0)) {
		wav = wav_load_opus(filename, alc);
	} else if (dot != NULL && (strcmp(&dot[1], "mp3") == 0 ||
	    strcmp(&dot[1], "MP3") == 0)) {
		wav = wav_load_mp3(filename, alc);
	} else {
		wav = wav_load_wav(filename, alc);
	}
	if (wav != NULL) {
		wav->name = strdup(descr_name);

		/* set up some defaults */
		wav->cone_outer = 360;
		wav->cone_inner = 360;
		wav->ref_dist = 1.0;
		wav->max_dist = 1e10;
		wav->rolloff_fact = 1.0;
		wav->gain = 1.0;
		wav->pitch = 1.0;
	}

	return (wav);
}

/*
 * Destroys a WAV file as returned by wav_load().
 */
void
wav_free(wav_t *wav)
{
	alc_t sav = {0};

	if (wav == NULL)
		return;

	free(wav->name);
	if (wav->alsrc != 0 || wav->albuf != 0) {
		if (ctx_save(wav->alc, &sav)) {
			wav_delete_al_bufs(wav);
			if (!ctx_restore(wav->alc, &sav))
				(void)ctx_restore(wav->alc, &sav);
		} else {
			logMsg("Could not switch audio context for clip teardown");
		}
	}

	free(wav);
}

/*
 * Sets the audio gain (volume) of a WAV file from 0.0 (silent) to 1.0
 * (full volume).
 */
void
wav_set_gain(wav_t *wav, float gain)
{
	/* This MUST go first, because if `wav' is NULL, we want to return */
	WAV_SET_PARAM(alSourcef, AL_GAIN, gain);
	wav->gain = gain;
}

float
wav_get_gain(wav_t *wav)
{
	if (wav == NULL)
		return (0);
	return (wav->gain);
}

/*
 * Sets the whether the WAV will loop continuously while playing.
 */
void
wav_set_loop(wav_t *wav, bool_t loop)
{
	WAV_SET_PARAM(alSourcei, AL_LOOPING, loop);
	wav->loop = loop;
}

bool_t
wav_get_loop(wav_t *wav)
{
	if (wav == NULL)
		return (B_FALSE);
	return (wav->loop);
}

void
wav_set_pitch(wav_t *wav, float pitch)
{
	WAV_SET_PARAM(alSourcef, AL_PITCH, pitch);
	wav->pitch = pitch;
}

float
wav_get_pitch(wav_t *wav)
{
	if (wav == NULL)
		return (0);
	return (wav->pitch);
}

bool_t
wav_play(wav_t *wav)
{
	ALuint err;
	alc_t sav = {0};

	if (wav == NULL)
		return (B_FALSE);

	VERIFY(ctx_save(wav->alc, &sav));

	alSourcePlay(wav->alsrc);
	if ((err = alGetError()) != AL_NO_ERROR) {
		logMsg("Can't play sound: alSourcePlay failed (0x%x).", err);
		VERIFY(ctx_restore(wav->alc, &sav));
		return (B_FALSE);
	}
	wav->play_start = microclock();

	VERIFY(ctx_restore(wav->alc, &sav));

	return (B_TRUE);
}

bool_t
wav_is_playing(wav_t *wav)
{
	return (wav != NULL && wav->play_start != 0 && (wav_get_loop(wav) ||
	    USEC2SEC(microclock() - wav->play_start) < wav->duration));
}

/*
 * Stops playback of a WAV file started via wav_play and resets the
 * playback position back to the start of the file.
 */
void
wav_stop(wav_t *wav)
{
	ALuint err;
	alc_t sav = {0};

	if (wav == NULL || wav->alsrc == 0)
		return;

	VERIFY(ctx_save(wav->alc, &sav));
	alSourceStop(wav->alsrc);
	if ((err = alGetError()) != AL_NO_ERROR)
		logMsg("Can't stop sound, alSourceStop failed (0x%x).", err);
	VERIFY(ctx_restore(wav->alc, &sav));
	wav->play_start = 0;
}

/* BPB P1-P5 support adaptations by wahltho (2026); see support/README.md. */

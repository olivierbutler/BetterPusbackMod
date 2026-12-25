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
 * Copyright 2017 Saso Kiselkov. All rights reserved.
 */

#ifndef	BP_SUPPORT_AUDIO_H
#define	BP_SUPPORT_AUDIO_H

#include <stdint.h>

#include <al.h>

#include "geom.h"
#include "base.h"

#define openal_list_output_devs bp_support_openal_list_output_devs
#define openal_init bp_support_openal_init
#define openal_init2 bp_support_openal_init2
#define openal_fini bp_support_openal_fini
#define wav_load bp_support_wav_load
#define wav_free bp_support_wav_free
#define wav_set_gain bp_support_wav_set_gain
#define wav_get_gain bp_support_wav_get_gain
#define wav_set_loop bp_support_wav_set_loop
#define wav_get_loop bp_support_wav_get_loop
#define wav_set_pitch bp_support_wav_set_pitch
#define wav_get_pitch bp_support_wav_get_pitch
#define wav_play bp_support_wav_play
#define wav_is_playing bp_support_wav_is_playing
#define wav_stop bp_support_wav_stop


#ifdef	__cplusplus
extern "C" {
#endif

typedef struct alc alc_t;

typedef struct wav_fmt_hdr {
	uint16_t	datafmt;	/* PCM = 1 */
	uint16_t	n_channels;
	uint32_t	srate;		/* sample rate in Hz */
	uint32_t	byte_rate;	/* (srate * bps * #channels) / 8 */
	uint16_t	padding;	/* unused */
	uint16_t	bps;		/* bits per sample */
} wav_fmt_hdr_t;

typedef struct wav_s {
	char		*name;
	wav_fmt_hdr_t	fmt;
	double		duration;	/* in seconds */
	alc_t		*alc;
	ALuint		albuf;
	ALuint		alsrc;

	vect3_t		dir;
	double		cone_inner;
	double		cone_outer;
	double		gain_outer;

	vect3_t		pos;
	vect3_t		vel;
	bool_t		loop;
	double		ref_dist;
	double		max_dist;
	double		rolloff_fact;
	float		gain;
	float		pitch;

	uint64_t	play_start;
} wav_t;

API_EXPORT char **openal_list_output_devs(size_t *num_p);
API_EXPORT alc_t *openal_init(const char *devname, bool_t shared);
API_EXPORT alc_t *openal_init2(const char *devname, bool_t shared,
    const int *attrs, bool_t thr_local);
API_EXPORT void openal_fini(alc_t *alc);

API_EXPORT wav_t *wav_load(const char *filename, const char *descr_name,
    alc_t *alc);
API_EXPORT void wav_free(wav_t *wav);

API_EXPORT void wav_set_gain(wav_t *wav, float gain);
API_EXPORT float wav_get_gain(wav_t *wav);
API_EXPORT void wav_set_loop(wav_t *wav, bool_t loop);
API_EXPORT bool_t wav_get_loop(wav_t *wav);
API_EXPORT void wav_set_pitch(wav_t *wav, float pitch);
API_EXPORT float wav_get_pitch(wav_t *wav);
API_EXPORT bool_t wav_play(wav_t *wav);
API_EXPORT bool_t wav_is_playing(wav_t *wav);
API_EXPORT void wav_stop(wav_t *wav);

#ifdef	__cplusplus
}
#endif

#endif	/* BP_SUPPORT_AUDIO_H */

/* BPB P1-P5 support adaptations by wahltho (2026); see support/README.md. */

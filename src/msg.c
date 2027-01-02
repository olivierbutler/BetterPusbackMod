/*
 * CDDL HEADER START
 *
 * This file and its contents are supplied under the terms of the
 * Common Development and Distribution License ("CDDL"), version 1.0.
 * You may only use this file in accordance with the terms of version
 * 1.0 of the CDDL.
 *
 * A full copy of the text of the CDDL should have accompanied this
 * source.  A copy of the CDDL is also available via the Internet at
 * http://www.illumos.org/license/CDDL.
 *
 * CDDL HEADER END
*/
/*
 * Copyright 2017 Saso Kiselkov. All rights reserved.
 */

#include <string.h>
#include <errno.h>

#include <XPLMUtilities.h>

#include <acfutils/assert.h>
#include <acfutils/crc64.h>
#include <acfutils/dr.h>
#include <acfutils/helpers.h>
#include <acfutils/icao2cc.h>
#include <acfutils/intl.h>
#include <acfutils/log.h>
#include <acfutils/time.h>
#include <acfutils/wav.h>

#include "cfg.h"
#include "msg.h"
#include "xplane.h"

typedef struct {
    const char *const filename;
    wav_t *wav;
} msg_info_t;

static msg_info_t msgs[MSG_NUM_MSGS] = {
        {.filename = "plan_start.opus", .wav = NULL},
        {.filename = "plan_end.opus", .wav = NULL},
        {.filename = "driving_up.opus", .wav = NULL},
        {.filename = "ready2conn.opus", .wav = NULL},
        {.filename = "ready2conn_nopark.opus", .wav = NULL},
        {.filename = "winch.opus", .wav = NULL},
        {.filename = "connected.opus", .wav = NULL},
        {.filename = "start_pb.opus", .wav = NULL},
        {.filename = "start_tow.opus", .wav = NULL},
        {.filename = "start_pb_nostart.opus", .wav = NULL},
        {.filename = "start_tow_nostart.opus", .wav = NULL},
        {.filename = "op_complete.opus", .wav = NULL},
        {.filename = "disco.opus", .wav = NULL},
        {.filename = "done_right.opus", .wav = NULL},
        {.filename = "done_left.opus", .wav = NULL}
};

static bool_t inited = B_FALSE;
static dr_t sound_on;
static message_t last_msg = 0;
static uint64_t message_sequence = 0;
static uint64_t caption_started_us = 0;
static bool_t caption_issued = B_FALSE;
static alc_t *alc = NULL;

/*
 * This examines an optional "cc_aliases.cfg" file in our messages directory.
 * This can used to remap a country code to another code to for example
 * utilize the second country's audio set as a common set. One example of
 * this is en_GB, which also applies in British overseas territories.
 */
static void
alias_cc(const char *cc, char aliased_cc[3]) {
    char *path = mkpathname(bp_xpdir, bp_plugindir, "data", "msgs",
                            "cc_aliases.cfg", NULL);
    FILE *fp = fopen(path, "r");
    char cc_in[8], cc_out[8];

    free(path);
    if (fp == NULL)
        goto errout;

    while (!feof(fp)) {
        if (fscanf(fp, "%7s %7s", cc_in, cc_out) != 2)
            break;
        if (*cc_in == '#') {
            int c;
            do {
                c = fgetc(fp);
            } while (c != '\n' && c != '\r' && c != EOF);
            continue;
        }
        if (strcmp(cc, cc_in) == 0) {
            strlcpy(aliased_cc, cc_out, 3);
            fclose(fp);
            return;
        }
    }

    fclose(fp);
    errout:
    strlcpy(aliased_cc, cc, 3);
}

static char *
msg_pack_variant_select(char *base) {
    char **variants = NULL;
    size_t num = 0, pick = 0;
    char *winner;
    char *dname = mkpathname(bp_xpdir, bp_plugindir, "data", "msgs", NULL);
    DIR *dp = opendir(dname);
    int n = strlen(base);

    if (dp == NULL) {
        logMsg(BP_ERROR_LOG "Error opening %s: %s", dname, strerror(errno));
        free(dname);
        return (base);
    }
    for (struct dirent *de = readdir(dp); de != NULL; de = readdir(dp)) {
        if (strcmp(de->d_name, base) == 0 ||
            (strncmp(de->d_name, base, n) == 0 &&
             de->d_name[n] == '(')) {
            variants = realloc(variants,
                               (num + 1) * sizeof(*variants));
            variants[num++] = strdup(de->d_name);
        }
    }
    closedir(dp);

    free(dname);
    free(base);

    ASSERT(num != 0);
    ASSERT(variants);

    pick = crc64_rand() % num;
    winner = variants[pick];
    variants[pick] = NULL;
    for (size_t i = 0; i < num; i++)
        free(variants[i]);
    free(variants);

    return (winner);
}

bool_t
mgs_initiated(void) {
    return inited;
}

bool_t
msg_init(const char *my_lang, const char *icao, lang_pref_t lang_pref) {
    const char *arpt_cc = icao2cc(icao);
    const char *arpt_lang = icao2lang(icao);
    enum {
        MAX_MATCHES = 4
    };
    char match_set[MAX_MATCHES][8] = {{0},
                                      {0},
                                      {0},
                                      {0}};
    char *msg_dir_name = NULL;
    char cc[3];
    char base_lang[3];
    const char *radio_dev = NULL;
    bool_t shared_ctx = B_FALSE;

    (void) conf_get_str(bp_conf, "radio_device", &radio_dev);
    (void) conf_get_b(bp_conf, "shared_ctx", &shared_ctx);

    ASSERT(!inited);

    alc = openal_init(radio_dev, shared_ctx);
    if (alc == NULL)
        goto errout;

    if (arpt_cc != NULL)
        alias_cc(arpt_cc, cc);
    else
        strcpy(cc, "XX");

    switch (lang_pref) {
        case LANG_PREF_MATCH_REAL:
            /*
             * For match real our preference order is:
             * 1) try "base_lang_CC" for a country-local accent
             * 2) if arpt_lang equals the base language, try the base
             *    language for generic fallback
             * 3) try "en_CC" for country-local English accent
             * 4) try "en-arpt_lang" for generic English accent of local
             *    language
             */
            
            // Only copy the base language (first two characters) to match_set[1]
            memcpy(base_lang, my_lang, 2);
            base_lang[2] = '\0';

            snprintf(match_set[0], sizeof(*match_set), "%s_%s",
                        base_lang, cc);
                if (strcmp(arpt_lang, base_lang) == 0)
                    strlcpy(match_set[1], base_lang, sizeof(*match_set));
            snprintf(match_set[2], sizeof(*match_set), "en_%s", cc);
            snprintf(match_set[3], sizeof(*match_set), "en-%s", arpt_lang);
            CTASSERT(MAX_MATCHES > 3);
            break;
        case LANG_PREF_NATIVE:
            /*
             * For native, our preference order is:
             * 1) try "my_lang", ignoring any local accent
             * 2) try "my_lang_CC" for country-local accent
             */
            strlcpy(match_set[0], my_lang, sizeof(*match_set));
            snprintf(match_set[1], sizeof(*match_set), "%s_%s",
                     my_lang, cc);
            CTASSERT(MAX_MATCHES > 1);
            break;
        default:
            /*
             * For match-English, preference order is:
             * 1) try "en_CC" for country-local English accent
             * 2) try "en-arpt_lang" for generic English accent of local
             *	language
             */
            VERIFY3U(lang_pref, ==, LANG_PREF_MATCH_ENGLISH);
            snprintf(match_set[0], sizeof(*match_set), "en_%s", cc);
            snprintf(match_set[1], sizeof(*match_set), "en-%s", arpt_lang);
            CTASSERT(MAX_MATCHES > 1);
            break;
    };

    for (int i = 0; i < MAX_MATCHES; i++) {
        char *path;
        bool_t isdir;

        if (*match_set[i] == 0)
            continue;
        path = mkpathname(bp_xpdir, bp_plugindir, "data", "msgs",
                          match_set[i], NULL);
        if (file_exists(path, &isdir) && isdir) {
            free(path);
            msg_dir_name = strdup(match_set[i]);
            break;
        }
        free(path);
    }

    if (msg_dir_name == NULL) {
        /* final fallback for everything: generic English */
        msg_dir_name = strdup("en");
    }

    /*
     * To support multiple sound pack variants, we look through data/msgs
     * again to look for variations of 'msg_dir_name(XYZ)', where
     * msg_dir_name is the message directory we selected above. If there
     * are multiple matching ones, we randomly select one.
     */
    msg_dir_name = msg_pack_variant_select(msg_dir_name);

    for (message_t msg = 0; msg < MSG_NUM_MSGS; msg++) {
        char *path = mkpathname(bp_xpdir, bp_plugindir, "data",
                                "msgs", msg_dir_name, msgs[msg].filename, NULL);
        msgs[msg].wav = wav_load(path, msgs[msg].filename, alc);
        if (msgs[msg].wav == NULL) {
            logMsg(BP_ERROR_LOG "initialization error, unable "
                                "to load sound file %s (prefdir: %s)", path,
                   msg_dir_name);
            free(path);
            goto errout;
        }
        free(path);
    }

    free(msg_dir_name);
    fdr_find(&sound_on, "sim/operation/sound/sound_on");

    inited = B_TRUE;

    return (B_TRUE);
    errout:
    free(msg_dir_name);
    for (message_t msg = 0; msg < MSG_NUM_MSGS; msg++) {
        if (msgs[msg].wav != NULL) {
            wav_free(msgs[msg].wav);
            msgs[msg].wav = NULL;
        }
    }
    if (alc != NULL) {
        openal_fini(alc);
        alc = NULL;
    }
    return (B_FALSE);
}

static alc_t *preview_alc = NULL;
static wav_t *preview_wav = NULL;
static int preview_last_clip = -1;
static char preview_last_dir[32] = "";

void
msg_preview_fini(void) {
    if (preview_wav != NULL) {
        wav_stop(preview_wav);
        wav_free(preview_wav);
        preview_wav = NULL;
    }
    if (preview_alc != NULL) {
        openal_fini(preview_alc);
        preview_alc = NULL;
    }
    preview_last_clip = -1;
    preview_last_dir[0] = '\0';
}

static bool_t
preview_dir_has_clip(const char *dir_name, const char *filename) {
    char *path = mkpathname(bp_xpdir, bp_plugindir, "data", "msgs",
                            dir_name, filename, NULL);
    bool_t ok = file_exists(path, NULL);
    free(path);
    return (ok);
}

static void
preview_pool_add(const char **pool, int *count, int max_count,
                 const char *dir_name, const char *filename) {
    if (*count >= max_count || dir_name == NULL || dir_name[0] == '\0')
        return;
    for (int i = 0; i < *count; i++) {
        if (strcmp(pool[i], dir_name) == 0)
            return;
    }
    if (preview_dir_has_clip(dir_name, filename)) {
        pool[*count] = dir_name;
        (*count)++;
    }
}

static const char *
resolve_preview_voice_dir(const char *filename) {
    static const char *const kEnglishDirs[] = {
        "en(brittany)", "en(catstrator)", "en(jonfly)",
        "en_GB", "en_AU", "en_BR", "en_JM", "en_JM(2)", "en_SE",
        "en-de", "en-es", "en-fr", "en-pt", "en-ru", "en"
    };
    static char custom_dir[32];
    static char base_dir[8];
    const char *pool[20];
    int pool_count = 0;
    const char *lang = NULL;
    int lang_pref = LANG_PREF_MATCH_REAL;

    if (bp_conf != NULL) {
        (void) conf_get_str(bp_conf, "lang", &lang);
        (void) conf_get_i(bp_conf, "lang_pref", &lang_pref);
    }

    // Resolve "X-Plane's language" ("xp_l") to the active simulator language code
    if (lang == NULL || lang[0] == '\0' || strcmp(lang, "xp_l") == 0) {
        lang = acfutils_xplang2code(XPLMGetLanguage());
    }

    // When a non-English language is selected and Ground Crew Audio is not forced to English,
    // preview only native voice pack(s) matching the selected language.
    if (lang_pref != LANG_PREF_MATCH_ENGLISH &&
        lang != NULL && lang[0] != '\0' && strncmp(lang, "en", 2) != 0) {
        strlcpy(custom_dir, lang, sizeof(custom_dir));
        preview_pool_add(pool, &pool_count, (int) ARRAY_NUM_ELEM(pool),
                         custom_dir, filename);
        if (strlen(lang) > 2) {
            base_dir[0] = lang[0];
            base_dir[1] = lang[1];
            base_dir[2] = '\0';
            preview_pool_add(pool, &pool_count, (int) ARRAY_NUM_ELEM(pool),
                             base_dir, filename);
        }
        if (strncmp(lang, "pt", 2) == 0) {
            preview_pool_add(pool, &pool_count, (int) ARRAY_NUM_ELEM(pool),
                             "pt", filename);
            preview_pool_add(pool, &pool_count, (int) ARRAY_NUM_ELEM(pool),
                             "pt_BR", filename);
        } else if (strncmp(lang, "zh", 2) == 0) {
            preview_pool_add(pool, &pool_count, (int) ARRAY_NUM_ELEM(pool),
                             "zh", filename);
            preview_pool_add(pool, &pool_count, (int) ARRAY_NUM_ELEM(pool),
                             "zh_CN", filename);
        }
    }

    // Otherwise (English selected, "English at all airports", or no native pack for that UI lang),
    // randomize across all installed English voice speakers (including regional/accented packs).
    if (pool_count == 0) {
        for (size_t i = 0; i < ARRAY_NUM_ELEM(kEnglishDirs); i++) {
            preview_pool_add(pool, &pool_count, (int) ARRAY_NUM_ELEM(pool),
                             kEnglishDirs[i], filename);
        }
    }

    if (pool_count == 0)
        return ("en");

    int pick = (int) (crc64_rand() % (uint64_t) pool_count);
    if (pool_count > 1 && strcmp(pool[pick], preview_last_dir) == 0) {
        pick = (pick + 1 + (int) (crc64_rand() % (uint64_t) (pool_count - 1))) % pool_count;
    }
    strlcpy(preview_last_dir, pool[pick], sizeof(preview_last_dir));
    return (pool[pick]);
}

void
msg_preview_volume(float vol) {
    static const message_t kPreviewMsgs[] = {
        MSG_DRIVING_UP,
        MSG_PLAN_START,
        MSG_PLAN_END,
        MSG_RDY2CONN,
        MSG_CONNECTED,
        MSG_DISCO,
        MSG_OP_COMPLETE
    };
    const int count = (int) ARRAY_NUM_ELEM(kPreviewMsgs);
    int pick;

    if (vol <= 0.005f)
        return;

    pick = (int) (crc64_rand() % (uint64_t) count);
    if (pick == preview_last_clip && count > 1)
        pick = (pick + 1 + (int) (crc64_rand() % (uint64_t) (count - 1))) % count;
    preview_last_clip = pick;

    const message_t msg = kPreviewMsgs[pick];

    if (inited && msgs[msg].wav != NULL) {
        for (message_t m = 0; m < MSG_NUM_MSGS; m++) {
            if (msgs[m].wav != NULL)
                wav_stop(msgs[m].wav);
        }
        wav_set_gain(msgs[msg].wav, (double) (vol * vol));
        (void) wav_play(msgs[msg].wav);
        return;
    }
    if (preview_alc == NULL) {
        const char *radio_dev = NULL;
        bool_t shared_ctx = B_FALSE;
        if (bp_conf != NULL) {
            (void) conf_get_str(bp_conf, "radio_device", &radio_dev);
            (void) conf_get_b(bp_conf, "shared_ctx", &shared_ctx);
        }
        preview_alc = openal_init(radio_dev, shared_ctx);
        if (preview_alc == NULL)
            return;
    }
    if (preview_wav != NULL) {
        wav_stop(preview_wav);
        wav_free(preview_wav);
        preview_wav = NULL;
    }
    {
        const char *dir_name = resolve_preview_voice_dir(msgs[msg].filename);
        char *path = mkpathname(bp_xpdir, bp_plugindir, "data", "msgs",
                                dir_name, msgs[msg].filename, NULL);
        preview_wav = wav_load(path, msgs[msg].filename, preview_alc);
        free(path);
        if (preview_wav == NULL)
            return;
    }
    wav_set_gain(preview_wav, (double) (vol * vol));
    (void) wav_play(preview_wav);
}

void
msg_fini(void) {
    msg_preview_fini();
    if (!inited)
        return;
    for (message_t msg = 0; msg < MSG_NUM_MSGS; msg++) {
        if (msgs[msg].wav != NULL) {
            wav_free(msgs[msg].wav);
            msgs[msg].wav = NULL;
        }
    }
    if (alc != NULL) {
        openal_fini(alc);
        alc = NULL;
    }
    inited = B_FALSE;
    caption_issued = B_FALSE;
}

void
msg_play(message_t msg) {
    VERIFY3U(msg, <, MSG_NUM_MSGS);
    ASSERT(inited);
    last_msg = msg;
    message_sequence++;
    caption_started_us = microclock();
    caption_issued = B_TRUE;
    if (dr_geti(&sound_on) == 0)
        return;
    // log convertion, we are controling here audio volume
    wav_set_gain(msgs[msg].wav, (double) (bp_ground_crew_audio_volume * bp_ground_crew_audio_volume));
    wav_play(msgs[msg].wav);
}

void
msg_stop(void) {
    ASSERT(inited);
    wav_stop(msgs[last_msg].wav);
    caption_issued = B_FALSE;
}

double
msg_dur(message_t msg) {
    VERIFY3U(msg, <, MSG_NUM_MSGS);
    ASSERT(inited);
    return (msgs[msg].wav->duration);
}

void
msg_get_caption_state(msg_caption_state_t *state)
{
    uint64_t duration_us;

    if (state == NULL)
        return;
    state->active = B_FALSE;
    state->message = last_msg;
    state->sequence = message_sequence;
    if (!inited || !caption_issued)
        return;

    duration_us = (uint64_t)(msgs[last_msg].wav->duration * 1000000.0);
    if (microclock() - caption_started_us <= duration_us)
        state->active = B_TRUE;
    else
        caption_issued = B_FALSE;
}

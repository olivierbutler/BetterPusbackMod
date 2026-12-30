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
 * Copyright 2023 Saso Kiselkov. All rights reserved.
 */

#ifndef BP_SUPPORT_FS_H
#define BP_SUPPORT_FS_H
#include "base.h"
#ifdef __cplusplus
extern "C" {
#endif
#if IBM
#define opendir bp_support_opendir
#define readdir bp_support_readdir
#define closedir bp_support_closedir
#define win_perror bp_support_win_perror
/* A minimally compatible POSIX-style directory reading implementation */
struct dirent {
	char		d_name[256];
};
typedef struct {
	HANDLE		handle;
	WIN32_FIND_DATAW	find_data;
	bool_t		first;
	struct dirent	de;
} DIR;

API_EXPORT DIR *opendir(const char *path);
API_EXPORT struct dirent *readdir(DIR *dirp);
API_EXPORT void closedir(DIR *dirp);

#define	sleep(x)	SleepEx((x) * 1000, FALSE)
#define	usleep(x)	SleepEx((x) / 1000, FALSE)

struct bp_support_stat {
	uint64_t	st_size;
	time_t		st_atime;
	time_t		st_mtime;
};
API_EXPORT int bp_support_stat(const char *pathname, struct bp_support_stat *buf);
#ifndef __cplusplus
#define stat bp_support_stat
#endif


void win_perror(DWORD err, const char *fmt, ...);
#else
#include <sys/stat.h>
#include <dirent.h>
#include <unistd.h>
#endif
#define fix_pathsep bp_support_fix_pathsep
void fix_pathsep(char *str);
#define mkpathname_v bp_support_mkpathname_v
char * mkpathname_v(const char *comp, va_list ap);
#define mkpathname bp_support_mkpathname
char * mkpathname(const char *comp, ...);
#define file_exists bp_support_file_exists
bool_t file_exists(const char *filename, bool_t *isdir);
#define create_directory bp_support_create_directory
bool_t create_directory(const char *dirname);
#define create_directory_recursive bp_support_create_directory_recursive
bool_t create_directory_recursive(const char *dirname);
#define remove_file bp_support_remove_file
bool_t remove_file(const char *filename, bool_t notfound_ok);
#ifdef __cplusplus
}
#endif
#endif

/* BPB P1-P5 support adaptations by wahltho (2026); see support/README.md. */

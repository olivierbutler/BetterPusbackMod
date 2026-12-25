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

#include <errno.h>
#include "fs.h"
#include "parser.h"
#if IBM
#include <strsafe.h>
#endif
void
fix_pathsep(char *str)
{
	for (int i = 0, n = strlen(str); i < n; i++) {
#if	IBM
		if (str[i] == '/')
			str[i] = '\\';
#else	/* !IBM */
		if (str[i] == '\\')
			str[i] = '/';
#endif	/* !IBM */
	}
	/* Eliminate duplicate '//' and '\\' */
	for (char *elem = str; *elem != '\0';) {
		if (elem[0] == DIRSEP && elem[1] == DIRSEP) {
			/* Move the rest up one, to delete the duplicate */
			memmove(elem, &elem[1], strlen(&elem[1]) + 1);
		} else {
			elem++;
		}
	}
}

char *
mkpathname_v(const char *comp, va_list ap)
{
	size_t n = 0, len = 0;
	char *str;
	va_list ap2;

	ASSERT(ap != NULL);

	va_copy(ap2, ap);
	len = strlen(comp);
	for (const char *c = va_arg(ap2, const char *); c != NULL;
	    c = va_arg(ap2, const char *)) {
		len += 1 + strlen(c);
	}
	va_end(ap2);

	str = safe_malloc(len + 1);
	n += snprintf(str, len + 1, "%s", comp);
	for (const char *c = va_arg(ap, const char *); c != NULL;
	    c = va_arg(ap, const char *)) {
		ASSERT(n < len);
		n += snprintf(&str[n], len - n + 1, "%c%s", DIRSEP, c);
		/* kill a trailing directory separator */
		if (str[n - 1] == DIRSEP) {
			str[n - 1] = 0;
			n--;
		}
	}
	/* eliminate duplicate and flipped path separators */
	fix_pathsep(str);

	return (str);
}

char *
mkpathname(const char *comp, ...)
{
	char *res;
	va_list ap;

	va_start(ap, comp);
	res = mkpathname_v(comp, ap);
	va_end(ap);

	return (res);
}

bool_t
file_exists(const char *filename, bool_t *isdir)
{
#if	IBM
	unsigned len = strlen(filename);
	WCHAR *filenameT = safe_calloc(len + 1, sizeof (*filenameT));
	DWORD attr;

	MultiByteToWideChar(CP_UTF8, 0, filename, -1, filenameT, len + 1);
	attr = GetFileAttributesW(filenameT);
	if (isdir != NULL)
		*isdir = !!(attr & FILE_ATTRIBUTE_DIRECTORY);
	if (attr == INVALID_FILE_ATTRIBUTES) {
		errno = ENOENT;	/* fake an errno value */
		free(filenameT);
		return (B_FALSE);
	}
	free(filenameT);
	return (B_TRUE);
#else	/* !IBM */
	struct stat st;

	if (isdir != NULL)
		*isdir = B_FALSE;
	if (stat(filename, &st) < 0) {
		if (errno != ENOENT)
			logMsg("Error checking if file %s exists: %s",
			    filename, strerror(errno));
		return (B_FALSE);
	}
	if (isdir != NULL)
		*isdir = S_ISDIR(st.st_mode);
	return (B_TRUE);
#endif	/* !IBM */
}

bool_t
create_directory(const char *dirname)
{
	ASSERT(dirname != NULL);
#if	IBM
	DWORD err;
	unsigned len = strlen(dirname);
	WCHAR *dirnameW = safe_calloc(len + 1, sizeof (*dirnameW));

	MultiByteToWideChar(CP_UTF8, 0, dirname, -1, dirnameW, len + 1);
	if (!CreateDirectoryW(dirnameW, NULL) &&
	    (err = GetLastError()) != ERROR_ALREADY_EXISTS) {
		win_perror(err, "Error creating directory %s", dirname);
		free(dirnameW);
		return (B_FALSE);
	}
	free(dirnameW);
#else	/* !IBM */
	if (mkdir(dirname, 0777) != 0 && errno != EEXIST) {
		logMsg("Error creating directory %s: %s", dirname,
		    strerror(errno));
		return (B_FALSE);
	}
#endif	/* !IBM */
	return (B_TRUE);
}

bool_t
create_directory_recursive(const char *dirname)
{
	char *partname = safe_calloc(1, strlen(dirname) + 1);

	for (const char *start = dirname, *end = strchr(&dirname[1], DIRSEP);
	    end != NULL; start = end, end = strchr(&start[1], DIRSEP)) {
		strncat(partname, start, end - start);
		if (!create_directory(partname))
			return (B_FALSE);
	}

	free(partname);

	return (create_directory(dirname));
}

bool_t
remove_file(const char *filename, bool_t notfound_ok)
{
#if	IBM
	unsigned l = strlen(filename) + 1;
	WCHAR *filenameT = safe_calloc(l, sizeof (*filenameT));
	DWORD error;

	MultiByteToWideChar(CP_UTF8, 0, filename, -1, filenameT, l);
	if (!DeleteFileW(filenameT) && ((error = GetLastError()) !=
	    ERROR_FILE_NOT_FOUND || !notfound_ok)) {
		win_perror(error, "Cannot remove file %s", filename);
		free(filenameT);
		return (B_FALSE);
	}
	free(filenameT);
	return (B_TRUE);
#else	/* !IBM */
	if (unlink(filename) < 0 && (errno != ENOENT || !notfound_ok)) {
		logMsg("Cannot remove file %s: %s", filename, strerror(errno));
		return (B_FALSE);
	}
	return (B_TRUE);
#endif	/* !IBM */
}

#if IBM
void
win_perror(DWORD err, const char *fmt, ...)
{
	va_list ap;
	LPSTR win_msg = NULL;
	char *caller_msg;
	int len;

	va_start(ap, fmt);
	len = vsnprintf(NULL, 0, fmt, ap);
	va_end(ap);
	caller_msg = safe_malloc(len + 1);
	va_start(ap, fmt);
	vsnprintf(caller_msg, len + 1, fmt, ap);
	va_end(ap);

	(void) FormatMessageA(FORMAT_MESSAGE_ALLOCATE_BUFFER |
	    FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
	    NULL, err, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
	    (LPSTR)&win_msg, 0, NULL);
	strip_space(win_msg);
	logMsg("%s: %s", caller_msg, win_msg);

	free(caller_msg);
	LocalFree(win_msg);
}

DIR *
opendir(const char *path)
{
	DIR	*dirp = safe_calloc(1, sizeof (*dirp));
	unsigned l = strlen(path) + 3;	/* For '\*' at the end */
	WCHAR	*pathT = safe_calloc(l, sizeof (*pathT));

	MultiByteToWideChar(CP_UTF8, 0, path, -1, pathT, l);
	StringCchCatW(pathT, l, L"\\*");
	dirp->handle = FindFirstFileW(pathT, &dirp->find_data);
	if (dirp->handle == INVALID_HANDLE_VALUE) {
		win_perror(GetLastError(), "Cannot open directory %s", path);
		free(dirp);
		free(pathT);
		return (NULL);
	}
	dirp->first = B_TRUE;
	free(pathT);
	return (dirp);
}

struct dirent *
readdir(DIR *dirp)
{
	/* First call to readdir retrieves what we got from FindFirstFile */
	if (!dirp->first) {
		if (FindNextFileW(dirp->handle, &dirp->find_data) == 0)
			return (NULL);
	} else {
		dirp->first = B_FALSE;
	}
	WideCharToMultiByte(CP_UTF8, 0, dirp->find_data.cFileName, -1,
	    dirp->de.d_name, sizeof (dirp->de.d_name), NULL, NULL);
	return (&dirp->de);
}

void
closedir(DIR *dirp)
{
	FindClose(dirp->handle);
	free(dirp);
}

int
stat(const char *pathname, struct stat *buf)
{
	FILETIME	wtime, atime;
	HANDLE		fh = INVALID_HANDLE_VALUE;
	unsigned	l = strlen(pathname) + 1;
	WCHAR		*pathnameT = safe_calloc(l, sizeof (*pathnameT));
	LARGE_INTEGER	sz;
	ULARGE_INTEGER	ftime;
	bool_t		isdir;

	if (!file_exists(pathname, &isdir)) {
		errno = ENOENT;
		goto errout;
	}
	MultiByteToWideChar(CP_UTF8, 0, pathname, -1, pathnameT, l);
	fh = CreateFileW(pathnameT, (!isdir ? FILE_READ_ATTRIBUTES : 0) |
	    GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
	if (fh == INVALID_HANDLE_VALUE ||
	    !GetFileTime(fh, NULL, &atime, &wtime) ||
	    (!isdir && !GetFileSizeEx(fh, &sz))) {
		win_perror(GetLastError(), "Cannot stat %s", pathname);
		errno = EACCES;
		goto errout;
	}
	if (isdir)
		buf->st_size = 0;
	else
		buf->st_size = sz.QuadPart;

	ftime.LowPart = atime.dwLowDateTime;
	ftime.HighPart = atime.dwHighDateTime;
	buf->st_atime = ftime.QuadPart / 10000000ull - 11644473600ull;

	ftime.LowPart = wtime.dwLowDateTime;
	ftime.HighPart = wtime.dwHighDateTime;
	buf->st_mtime = ftime.QuadPart / 10000000ull - 11644473600ull;

	CloseHandle(fh);
	free(pathnameT);
	return (0);
errout:
	if (fh != INVALID_HANDLE_VALUE) {
		CloseHandle(fh);
	}
	free(pathnameT);
	return (-1);
}

#endif

/* BPB P1-P5 support adaptations by wahltho (2026); see support/README.md. */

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

/* BPB support: X-RAAS types/macros, completed with the pinned BPB reference
 * assertion and allocation contracts (CDDL, Saso Kiselkov).
 */
#ifndef BP_SUPPORT_BASE_H
#define BP_SUPPORT_BASE_H

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>
#if IBM
#include <windows.h>
#endif


#ifdef	__cplusplus
extern "C" {
#endif

typedef unsigned int bool_t;

#ifndef	B_TRUE
#define	B_TRUE	1
#define	B_FALSE	0
#endif

#ifdef	_MSC_VER
#ifndef	restrict
#define	restrict
#endif
#elif	defined(__cplusplus)
#ifndef	restrict
#define	restrict
#endif
#endif

#ifndef	UNUSED
#define	UNUSED(_x)	((void)(_x))
#endif

#ifndef	MIN
#define	MIN(_x, _y)	((_x) < (_y) ? (_x) : (_y))
#endif
#ifndef	MAX
#define	MAX(_x, _y)	((_x) > (_y) ? (_x) : (_y))
#endif

#ifndef	NM2MET
#define	NM2MET(_x)	((_x) * 1852)
#endif
#ifndef	FEET2MET
#define	FEET2MET(_x)	((_x) * 0.3048)
#endif
#ifndef	MET2FEET
#define	MET2FEET(_x)	((_x) * 3.2808398950131)
#endif
#ifndef	POW2
#define	POW2(_x)	((_x) * (_x))
#endif

#if	IBM
#ifndef	DIRSEP
#define	DIRSEP		'\\'
#endif
#ifndef	DIRSEP_S
#define	DIRSEP_S	"\\"
#endif
#else
#ifndef	DIRSEP
#define	DIRSEP		'/'
#endif
#ifndef	DIRSEP_S
#define	DIRSEP_S	"/"
#endif
#endif


#define UNUSED_ATTR __attribute__((unused))
#define WARN_UNUSED_RES_ATTR __attribute__((warn_unused_result))
#define DEPRECATED_ATTR __attribute__((deprecated))
#define PRINTF_ATTR(x) __attribute__((format(printf, x, x + 1)))
#define PRINTF_ATTR2(x,y) __attribute__((format(printf, x, y)))
#define SENTINEL_ATTR __attribute__((sentinel))
#define HOT_ATTR __attribute__((hot))
#define PURE_ATTR __attribute__((pure))
#define COND_LIKELY(x) __builtin_expect(!!(x), 1)
#define COND_UNLIKELY(x) __builtin_expect(!!(x), 0)
#define LACF_UNUSED(x) (void)(x)
#define ARRAY_NUM_ELEM(x) (sizeof (x) / sizeof ((x)[0]))
#define AVG(x,y) (((x) + (y)) / 2.0)
#define API_EXPORT
#define PRINTF_FORMAT(f) f
#define API_EXPORT_DATA extern
#define BSWAP16(x) __builtin_bswap16(x)
#define BSWAP32(x) __builtin_bswap32(x)
#define BSWAP64(x) __builtin_bswap64(x)
#if !IBM && !defined(MAX_PATH)
#define MAX_PATH 512
#endif
#ifdef __cplusplus
#define CTASSERT(x) static_assert((x), #x)
#define REQ_PTR(x) *x
#else
#define CTASSERT(x) _Static_assert((x), #x)
#define REQ_PTR(x) x[static 1]
#endif
#define EARTH_GRAVITY 9.80665
#define MASS2GFORCE(m) ((m) * EARTH_GRAVITY)

typedef void (*logfunc_t)(const char *);
#define log_init bp_support_log_init
#define log_fini bp_support_log_fini
#define log_impl bp_support_log_impl
#define log_impl_v bp_support_log_impl_v
void log_init(logfunc_t func, const char *prefix);
void log_fini(void);
void log_impl(const char *filename, int line, const char *fmt, ...) PRINTF_ATTR(3);
void log_impl_v(const char *filename, int line, const char *fmt, va_list ap);
#define log_basename(f) \
    (__builtin_strrchr(f, '/') ? __builtin_strrchr(f, '/') + 1 : \
    (__builtin_strrchr(f, '\\') ? __builtin_strrchr(f, '\\') + 1 : (f)))
#define logMsg(...) log_impl(log_basename(__FILE__), __LINE__, __VA_ARGS__)

#if	LIN || APL
#define	LACF_CRASH()	abort()
#else	/* !LIN && !APL */
#define	EXCEPTION_ASSERTION_FAILED	0x8000
#define	LACF_CRASH()	\
	do { \
		RaiseException(EXCEPTION_ASSERTION_FAILED, \
		    EXCEPTION_NONCONTINUABLE, 0, NULL); \
		/* Needed to avoid no-return-value warnings */ \
		abort(); \
	} while (0)
#endif	/* !LIN && !APL */

/**
 * ASSERT() and VERIFY() are assertion test macros. If the condition
 * expression provided as the argument to the macro evaluates as non-true,
 * the program prints a debug message specifying exactly where and what
 * condition was violated, a stack backtrace and a dumps core by
 * calling LACF_CRASH() (which calls abort() on macOS/Linux and generates
 * an assertion failure exception on Windows).
 *
 * The difference between ASSERT and VERIFY is that ASSERT compiles to
 * a no-op unless `-DDEBUG` is provided to the compiler. VERIFY always
 * checks its condition and dumps if it is non-true.
 */
#define	VERIFY(x)	VERIFY_MSG(x, "%s", "")

/**
 * Same as the VERIFY() macro, but lets you pass a custom printf-like
 * format string with arguments, to append to the message "assertion
 * <condition> failed:". Use this if you need to provide more context
 * why the assertion check failed.
 *
 * Example usage of VERIFY_MSG():
 *```
 * VERIFY_MSG(is_valid(foo), "foo was set to %d", foo);
 *```
 */
#define	VERIFY_MSG(x, fmt, ...) \
	do { \
		if (COND_UNLIKELY(!(x))) { \
			log_impl(log_basename(__FILE__), __LINE__, \
			    "assertion \"%s\" failed: " fmt, #x, __VA_ARGS__); \
			LACF_CRASH(); \
		} \
	} while (0)

#define	VERIFY3_impl(x, op, y, type, fmt) \
	do { \
		type tmp_x = (type)(x); \
		type tmp_y = (type)(y); \
		if (COND_UNLIKELY(!(tmp_x op tmp_y))) { \
			log_impl(log_basename(__FILE__), __LINE__, \
			    "assertion %s %s %s failed (" fmt " %s " \
			    fmt ")", #x, #op, #y, tmp_x, #op, tmp_y); \
			LACF_CRASH(); \
		} \
	} while (0)
/**
 * Provides a more convenient macro for assertions checks of signed integer
 * comparisons ("3S" = 3 arguments, Signed integer). The first and last
 * argument are expected to be integer values, and the middle a comparison
 * operator, such as `==` or `>`, placed between the two operands. If the
 * comparison fails, this macro prints not only the condition that failed,
 * but also what the numerical values of the first and last argument were,
 * to aid in crash analysis. For example:
 * ```
 * int foo = 100, bar = 50;
 * VERIFY3S(foo, <, bar);
 * ```
 * will print "assertion foo < bar failed (100 < 50)".
 */
#define	VERIFY3S(x, op, y)	VERIFY3_impl(x, op, y, long, "%lu")

/**
 * \def VERIFY3U
 * Same as \ref VERIFY3S, but operates on unsigned integer values
 * ("3U" = 3 arguments, Unsigned integer).
 */
#if	IBM
#define	VERIFY3U(x, op, y)	\
	VERIFY3_impl(x, op, y, unsigned long long, "0x%I64x")
#else	/* !IBM */
#define	VERIFY3U(x, op, y)	\
	VERIFY3_impl(x, op, y, unsigned long long, "0x%llx")
#endif	/* !IBM */

/**
 * Same as \ref VERIFY3S, but operates on floating point and double
 * values ("3F" = 3 arguments, Floating point).
 */
#define	VERIFY3F(x, op, y)	VERIFY3_impl(x, op, y, double, "%f")
/**
 * Same as \ref VERIFY3S, but operates on pointer values
 * ("3P" = 3 arguments, Pointer).
 */
#define	VERIFY3P(x, op, y)	VERIFY3_impl(x, op, y, void *, "%p")
/**
 * Similar to \ref VERIFY3S, but only takes a single integer argument
 * and checks that it is zero.
 */
#define	VERIFY0(x)		VERIFY3S((x), ==, 0)
/**
 * Hard-crash generator. This always crashes if it is reached. Use this
 * to mark invalid branches of conditional/case statements. This will
 * generate a log message that says "Internal error".
 */
#define	VERIFY_FAIL()		\
	do { \
		log_impl(log_basename(__FILE__), __LINE__, "Internal error"); \
		LACF_CRASH(); \
	} while (0)

/**
 * \def ASSERT
 * Same as \ref VERIFY, but only active when compiling with `DEBUG` defined.
 * \def ASSERT3S
 * Same as \ref VERIFY3S, but only active when compiling with `DEBUG` defined.
 * \def ASSERT3U
 * Same as \ref VERIFY3U, but only active when compiling with `DEBUG` defined.
 * \def ASSERT3F
 * Same as \ref VERIFY3F, but only active when compiling with `DEBUG` defined.
 * \def ASSERT3P
 * Same as \ref VERIFY3P, but only active when compiling with `DEBUG` defined.
 * \def ASSERT0
 * Same as \ref VERIFY0, but only active when compiling with `DEBUG` defined.
 * \def ASSERT_MSG
 * Same as \ref VERIFY_MSG, but only active when compiling with `DEBUG` defined.
 */

#ifdef	DEBUG
#define	ASSERT(x)		VERIFY(x)
#define	ASSERT3S(x, op, y)	VERIFY3S(x, op, y)
#define	ASSERT3U(x, op, y)	VERIFY3U(x, op, y)
#define	ASSERT3F(x, op, y)	VERIFY3F(x, op, y)
#define	ASSERT3P(x, op, y)	VERIFY3P(x, op, y)
#define	ASSERT0(x)		VERIFY0(x)
#define	ASSERT_MSG(x, fmt, ...)	VERIFY_MSG(x, fmt, __VA_ARGS__)
#elif	__STDC_VERSION__ >= 202311L
/*
 * Invoking the condition without checking can still end up compiling code.
 * That's less than ideal, as it still ends up having a runtime cost. In
 * C23, we have a native [[maybe_unused]] attribute, as well as our own
 * generic UNUSED_ATTR substitute. You should really just use those to mark
 * anything used by an ASSERT macro only as potentially unused, thus removing
 * any runtime cost of disabled ASSERTs.
 */
#define	ASSERT(x)
#define	ASSERT3S(x, op, y)
#define	ASSERT3U(x, op, y)
#define	ASSERT3F(x, op, y)
#define	ASSERT3P(x, op, y)
#define	ASSERT0(x)
#define	ASSERT_MSG(x, fmt, ...)
#else	/* !(__STDC_VERSION >= 202311L) */
#define	ASSERT(x)		LACF_UNUSED(x)
#define	ASSERT3S(x, op, y)	do { LACF_UNUSED(x); LACF_UNUSED(y); } while (0)
#define	ASSERT3U(x, op, y)	do { LACF_UNUSED(x); LACF_UNUSED(y); } while (0)
#define	ASSERT3F(x, op, y)	do { LACF_UNUSED(x); LACF_UNUSED(y); } while (0)
#define	ASSERT3P(x, op, y)	do { LACF_UNUSED(x); LACF_UNUSED(y); } while (0)
#define	ASSERT0(x)		LACF_UNUSED(x)
#define	ASSERT_MSG(x, fmt, ...)	LACF_UNUSED(x)
#endif	/* !(__STDC_VERSION >= 202311L) */


static inline void *
safe_malloc(size_t size)
{
	void *p = malloc(size);
	if (size > 0) {
		VERIFY_MSG(p != NULL, "Cannot allocate %lu bytes: "
		    "out of memory", (long unsigned)size);
	}
	return (p);
}

/**
 * Same as safe_malloc(), except it calls calloc() on the back-end and
 * behaves exactly the standard calloc() function.
 */
static inline void *
safe_calloc(size_t nmemb, size_t size)
{
	void *p = calloc(nmemb, size);
	if (nmemb > 0 && size > 0) {
		VERIFY_MSG(p != NULL, "Cannot allocate %lu bytes: "
		    "out of memory", (long unsigned)(nmemb * size));
	}
	return (p);
}

/**
 * Same as safe_malloc(), except it calls realloc() on the back-end and
 * behaves exactly the standard realloc() function.
 */
static inline void *
safe_realloc(void *oldptr, size_t size)
{
	void *p = realloc(oldptr, size);
	if (size > 0) {
		VERIFY_MSG(p != NULL, "Cannot allocate %lu bytes: "
		    "out of memory", (long unsigned)size);
	}
	return (p);
}


static inline char *
safe_strdup(const char *str2)
{
	char *str;
	size_t l;
	ASSERT(str2 != NULL);
	l = strlen(str2);
	str = (char *)safe_malloc(l + 1);
	memcpy(str, str2, l);
	str[l] = '\0';
	return (str);
}

/* All support allocations and releases use the plugin CRT. */
#define lacf_malloc malloc
#define lacf_free free

#ifdef __cplusplus
}
#endif
#endif

/* BPB P1-P5 support adaptations by wahltho (2026); see support/README.md. */

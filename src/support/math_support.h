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
 * Portions Copyright 2023 Saso Kiselkov. All rights reserved.
 */

#ifndef BP_SUPPORT_MATH_H
#define BP_SUPPORT_MATH_H
#include "base.h"
#ifdef __cplusplus
extern "C" {
#endif
#define	POW4(x)	((x) * (x) * (x) * (x))
#define	POW3(x)	((x) * (x) * (x))
#define	ABS(x)	((x) > 0 ? (x) : -(x))
#define	DEFN_CLAMP(name, type, assert_chk) \
static inline type \
name(type x, type min_val, type max_val) \
{ \
	if (COND_LIKELY(min_val < max_val)) { \
		if (x < min_val) \
			return (min_val); \
		if (x > max_val) \
			return (max_val); \
	} else { \
		if (x > min_val) \
			return (min_val); \
		if (x < max_val) \
			return (max_val); \
	} \
	return (x); \
}

/**
 * Clamps a number between two double precision floating point numbers.
 * @param x The number to clamp.
 * @param min_val Minimum value. If `x < min_val`, `min_val` is returned.
 * @param min_val Maximum value. If `x > max_val`, `max_val` is returned.
 * @return Input `x` clamped so to fit between `min_val` and `max_val`.
 */
DEFN_CLAMP(clamp, double, ASSERT3F)
/**
 * Same as clamp(), but takes `long int` arguments and returns a `long int`.
 */
DEFN_CLAMP(clampl, long, ASSERT3S)
/**
 * Same as clamp(), but takes `iint` arguments and returns an `int`.
 */
DEFN_CLAMP(clampi, int, ASSERT3S)

#undef	DEFN_CLAMP
static inline double
wavg_impl(double x, double y, double w, const char *file, int line)
{
	LACF_UNUSED(file);
	LACF_UNUSED(line);
	ASSERT_MSG(!isnan(w), "%f is NAN: called from: %s:%d", w, file, line);
	ASSERT_MSG(w >= 0.0, "%f < 0.0: called from: %s:%d", w, file, line);
	ASSERT_MSG(w <= 1.0, "%f > 1.0: called from: %s:%d", w, file, line);
	return (x + (y - x) * w);
}

static inline double
wavg2(double x, double y, double w)
{
	return (x + (y - x) * w);
}

static inline double
iter_fract(double x, double min_val, double max_val, bool_t clamp_output)
{
	ASSERT3F(min_val, !=, max_val);
	x = (x - min_val) / (max_val - min_val);
	if (clamp_output)
		x = clamp(x, 0, 1);
	return (x);
}

#define wavg(x, y, w)	wavg_impl((x), (y), (w), __FILE__, __LINE__)
static inline bool_t
is_valid_hdg(double hdg)
{
	return (!isnan(hdg) && hdg >= 0.0 && hdg <= 360.0);
}

static inline bool_t
is_valid_lat(double lat)
{
	return (!isnan(lat) && fabs(lat) <= 90);
}

static inline bool_t
is_valid_lon(double lon)
{
	return (!isnan(lon) && fabs(lon) <= 180.0);
}

static inline double
normalize_hdg(double hdg)
{
	if (isnan(hdg))
		return (hdg);
	hdg = fmod(hdg, 360);
	/* Flip negative into positive */
	if (hdg < 0.0)
		hdg += 360.0;
	/* Necessary to avoid FP rounding errors */
	if (hdg <= 0.0 || hdg > 360.0) {
		hdg = clamp(hdg, 0, 360);
		/* Avoid negative zero */
		if (hdg == -0.0)
			hdg = 0.0;
	}
	return (hdg);
}

#define rel_hdg_impl bp_support_rel_hdg_impl
#define rel_hdg(hdg1, hdg2) rel_hdg_impl(hdg1, hdg2, __FILE__, __LINE__)
#define quadratic_solve bp_support_quadratic_solve
#define fx_lin bp_support_fx_lin
double rel_hdg_impl(double hdg1, double hdg2, const char *file, int line);
unsigned quadratic_solve(double a, double b, double c, double x[2]);
double fx_lin(double x, double x1, double y1, double x2, double y2);
#ifdef __cplusplus
}
#endif
#endif

/* BPB P1-P5 support adaptations by wahltho (2026); see support/README.md. */

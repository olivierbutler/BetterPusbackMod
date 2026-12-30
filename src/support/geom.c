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
/* Portions Copyright 2023 Saso Kiselkov. All rights reserved. */

#include "geom.h"
#include "math_support.h"

#include <string.h>

#define	ROUND_ERROR	1e-10

const ellip_t wgs84 = {
	.a = 6378137.0,
	.b = 6356752.314245,
	.f = .00335281066474748071,
	.ecc = 0.08181919084296430238,
	.ecc2 = 0.00669437999019741354,
	.r = 6371200.0
};

static void
matrix_mul(const double *x, const double *y, double *z,
    size_t xrows, size_t ycols, size_t sz)
{
	memset(z, 0, sz * ycols * sizeof (double));
	for (size_t row = 0; row < xrows; row++) {
		for (size_t col = 0; col < ycols; col++) {
			for (size_t i = 0; i < sz; i++) {
				z[row * ycols + col] +=
				    x[row * sz + i] * y[i * ycols + col];
			}
		}
	}
}

double
vect3_abs(vect3_t a)
{
	return (sqrt(POW2(a.x) + POW2(a.y) + POW2(a.z)));
}

double
vect2_abs(vect2_t a)
{
	return (sqrt(POW2(a.x) + POW2(a.y)));
}

double
vect3_dist(vect3_t a, vect3_t b)
{
	return (vect3_abs(vect3_sub(a, b)));
}

double
vect2_dist(vect2_t a, vect2_t b)
{
	return (vect2_abs(vect2_sub(a, b)));
}

vect3_t
vect3_add(vect3_t a, vect3_t b)
{
	return (VECT3(a.x + b.x, a.y + b.y, a.z + b.z));
}

vect2_t
vect2_add(vect2_t a, vect2_t b)
{
	return (VECT2(a.x + b.x, a.y + b.y));
}

vect3_t
vect3_sub(vect3_t a, vect3_t b)
{
	return (VECT3(a.x - b.x, a.y - b.y, a.z - b.z));
}

vect2_t
vect2_sub(vect2_t a, vect2_t b)
{
	return (VECT2(a.x - b.x, a.y - b.y));
}

vect3_t
vect3_scmul(vect3_t a, double b)
{
	return (VECT3(a.x * b, a.y * b, a.z * b));
}

vect2_t
vect2_scmul(vect2_t a, double b)
{
	return (VECT2(a.x * b, a.y * b));
}

vect3_t
vect3_set_abs(vect3_t a, double abs)
{
	double oldval = vect3_abs(a);
	if (oldval != 0.0)
		return (vect3_scmul(a, abs / oldval));
	else
		return (ZERO_VECT3);
}

vect2_t
vect2_set_abs(vect2_t a, double abs)
{
	double oldval = vect2_abs(a);
	if (oldval != 0.0)
		return (vect2_scmul(a, abs / oldval));
	else
		return (ZERO_VECT2);
}

vect2_t
vect2_norm(vect2_t v, bool_t right)
{
	if (right)
		return (VECT2(v.y, -v.x));
	else
		return (VECT2(-v.y, v.x));
}

vect3_t
vect3_neg(vect3_t v)
{
	return (VECT3(-v.x, -v.y, -v.z));
}

vect2_t
vect2_neg(vect2_t v)
{
	return (VECT2(-v.x, -v.y));
}

geo_pos3_t
geo2sph(geo_pos3_t pos, const ellip_t *ellip)
{
	double		lat_r = DEG2RAD(pos.lat);
	double		sin_lat = sin(lat_r);
	double		p, z;
	double		Rc;	/* curvature of the prime vertical */
	geo_pos3_t	res;

	Rc = ellip->a / sqrt(1 - ellip->ecc2 * POW2(sin_lat));
	p = (Rc + pos.elev) * cos(lat_r);
	z = ((Rc * (1 - ellip->ecc2)) + pos.elev) * sin_lat;

	res.elev = sqrt(POW2(p) + POW2(z));
	res.lat = RAD2DEG(asin(z / res.elev));
	res.lon = pos.lon;

	return (res);
}

vect3_t
sph2ecef(geo_pos3_t pos)
{
	vect3_t result;
	double lat_rad, lon_rad, R, R0;

	lat_rad = DEG2RAD(pos.lat);
	lon_rad = DEG2RAD(pos.lon);

	/* R is total distance from center at alt_msl */
	R = pos.elev + EARTH_MSL;
	/*
	 * R0 is the radius of a circular cut parallel to the equator at the
	 * given latitude of a sphere with radius R.
	 */
	R0 = R * cos(lat_rad);
	/* Given R and R0, we can transform the geo coords into 3-space: */
	result.x = R0 * cos(lon_rad);
	result.y = R0 * sin(lon_rad);
	result.z = R * sin(lat_rad);

	return (result);
}

vect3_t
geo2ecef_mtr(geo_pos3_t pos, const ellip_t *ellip)
{
	double	lat_r = DEG2RAD(pos.lat);
	double	lon_r = DEG2RAD(pos.lon);
	double	Rc;	/* curvature of the prime vertical */
	vect3_t	res;
	double	sin_lat = sin(lat_r), cos_lat = cos(lat_r);
	double	sin_lon = sin(lon_r), cos_lon = cos(lon_r);

	Rc = ellip->a / sqrt(1 - ellip->ecc2 * POW2(sin_lat));

	res.x = (Rc + pos.elev) * cos_lat * cos_lon;
	res.y = (Rc + pos.elev) * cos_lat * sin_lon;
	res.z = (Rc * (1 - ellip->ecc2) + pos.elev) * sin_lat;

	return (res);
}

vect3_t
geo2ecef_ft(geo_pos3_t pos, const ellip_t *ellip)
{
	return (geo2ecef_mtr(GEO_POS3(pos.lat, pos.lon, FEET2MET(pos.elev)),
	    ellip));
}

sph_xlate_t
sph_xlate_init(geo_pos2_t displac, double rot, bool_t inv)
{
	/*
	 * (ECEF axes:)
	 * lat xlate		y axis	alpha
	 * lon xlate		z axis	bravo
	 * viewport rotation	x axis	theta
	 */
	sph_xlate_t	xlate;
	double		alpha = DEG2RAD(!inv ? displac.lat : -displac.lat);
	double		bravo = DEG2RAD(!inv ? -displac.lon : displac.lon);
	double		theta = DEG2RAD(!inv ? rot : -rot);

#define	M(m, r, c)	((m)[(r) * 3 + (c)])
	double		R_a[3 * 3], R_b[3 * 3];
	double		sin_alpha = sin(alpha), cos_alpha = cos(alpha);
	double		sin_bravo = sin(bravo), cos_bravo = cos(bravo);
	double		sin_theta = sin(theta), cos_theta = cos(theta);

	/*
	 * +-                  -+
	 * | cos(a)   0  sin(a) |
	 * |    0     1     0   |
	 * | -sin(a)  0  cos(a) |
	 * +-                  -+
	 */
	memset(R_a, 0, sizeof (R_a));
	M(R_a, 0, 0) = cos_alpha;
	M(R_a, 0, 2) = sin_alpha;
	M(R_a, 1, 1) = 1;
	M(R_a, 2, 0) = -sin_alpha;
	M(R_a, 2, 2) = cos_alpha;

	/*
	 * +-                  -+
	 * | cos(g)  -sin(g)  0 |
	 * | sin(g)   cos(g)  0 |
	 * |   0        0     1 |
	 * +-                  -+
	 */
	memset(R_b, 0, sizeof (R_b));
	M(R_b, 0, 0) = cos_bravo;
	M(R_b, 0, 1) = -sin_bravo;
	M(R_b, 1, 0) = sin_bravo;
	M(R_b, 1, 1) = cos_bravo;
	M(R_b, 2, 2) = 1;

	if (!inv)
		matrix_mul(R_a, R_b, xlate.sph_matrix, 3, 3, 3);
	else
		matrix_mul(R_b, R_a, xlate.sph_matrix, 3, 3, 3);

	xlate.rot_matrix[0] = cos_theta;
	xlate.rot_matrix[1] = -sin_theta;
	xlate.rot_matrix[2] = sin_theta;
	xlate.rot_matrix[3] = cos_theta;
	xlate.inv = inv;

	return (xlate);
}

vect3_t
sph_xlate_vect(vect3_t p, const sph_xlate_t *xlate)
{
	vect3_t q;
	vect2_t r, s;

	if (xlate->inv) {
		r = VECT2(p.y, p.z);
		matrix_mul(xlate->rot_matrix, (double *)&r, (double *)&s,
		    2, 1, 2);
		p.y = s.x;
		p.z = s.y;
	}

	matrix_mul(xlate->sph_matrix, (double *)&p, (double *)&q, 3, 1, 3);

	if (!xlate->inv) {
		r = VECT2(q.y, q.z);
		matrix_mul(xlate->rot_matrix, (double *)&r, (double *)&s,
		    2, 1, 2);
		q.y = s.x;
		q.z = s.y;
	}

	return (q);
}

fpp_t
fpp_init(geo_pos2_t center, double rot, double dist, const ellip_t *ellip,
    bool_t allow_inv)
{
	fpp_t fpp;

	VERIFY(dist != 0);
	fpp.allow_inv = allow_inv;
	fpp.ellip = ellip;
	if (ellip) {
		geo_pos2_t sph_ctr = GEO3_TO_GEO2(geo2sph(GEO2_TO_GEO3(center,
		    0), ellip));
		fpp.xlate = sph_xlate_init(sph_ctr, rot, B_FALSE);
		if (allow_inv)
			fpp.inv_xlate = sph_xlate_init(sph_ctr, rot, B_TRUE);
	} else {
		fpp.xlate = sph_xlate_init(center, rot, B_FALSE);
		if (allow_inv)
			fpp.inv_xlate = sph_xlate_init(center, rot, B_TRUE);
	}
	fpp.dist = dist;
	fpp.scale = VECT2(1, 1);

	return (fpp);
}

fpp_t
ortho_fpp_init(geo_pos2_t center, double rot, const ellip_t *ellip,
    bool_t allow_inv)
{
	return (fpp_init(center, rot, INFINITY, ellip, allow_inv));
}

vect2_t
geo2fpp(geo_pos2_t pos, const fpp_t *fpp)
{
	vect3_t pos_v;
	vect2_t res_v;

	if (fpp->ellip != NULL)
		pos_v = geo2ecef_mtr(GEO2_TO_GEO3(pos, 0), fpp->ellip);
	else
		pos_v = sph2ecef(GEO2_TO_GEO3(pos, 0));
	pos_v = sph_xlate_vect(pos_v, &fpp->xlate);
	if (isfinite(fpp->dist)) {
		if (fpp->dist < 0.0 && pos_v.x <= fpp->dist + EARTH_MSL)
			return (NULL_VECT2);
		res_v.x = fpp->dist * (pos_v.y /
		    (fpp->dist + EARTH_MSL - pos_v.x));
		res_v.y = fpp->dist * (pos_v.z /
		    (fpp->dist + EARTH_MSL - pos_v.x));
	} else {
		res_v = VECT2(pos_v.y, pos_v.z);
	}

	return (VECT2(res_v.x * fpp->scale.x, res_v.y * fpp->scale.y));
}

vect2_t
vect2vect_isect(vect2_t a, vect2_t oa, vect2_t b, vect2_t ob, bool_t confined)
{
	vect2_t p1, p2, p3, p4, r;
	double ca, cb, det;

	if (VECT2_EQ(oa, ob))
		return (oa);

	p1 = oa;
	p2 = vect2_add(oa, a);
	p3 = ob;
	p4 = vect2_add(ob, b);

	det = (p1.x - p2.x) * (p3.y - p4.y) -
	    (p1.y - p2.y) * (p3.x - p4.x);
	if (det == 0.0)
		return (NULL_VECT2);
	ca = p1.x * p2.y - p1.y * p2.x;
	cb = p3.x * p4.y - p3.y * p4.x;
	r.x = (ca * (p3.x - p4.x) - cb * (p1.x - p2.x)) / det;
	r.y = (ca * (p3.y - p4.y) - cb * (p1.y - p2.y)) / det;

	if (confined) {
		if (r.x < MIN(p1.x, p2.x) - ROUND_ERROR ||
		    r.x > MAX(p1.x, p2.x) + ROUND_ERROR ||
		    r.x < MIN(p3.x, p4.x) - ROUND_ERROR ||
		    r.x > MAX(p3.x, p4.x) + ROUND_ERROR ||
		    r.y < MIN(p1.y, p2.y) - ROUND_ERROR ||
		    r.y > MAX(p1.y, p2.y) + ROUND_ERROR ||
		    r.y < MIN(p3.y, p4.y) - ROUND_ERROR ||
		    r.y > MAX(p3.y, p4.y) + ROUND_ERROR)
			return (NULL_VECT2);
	}

	return (r);
}

vect2_t
hdg2dir(double truehdg)
{
	truehdg = DEG2RAD(truehdg);
	return (VECT2(sin(truehdg), cos(truehdg)));
}

double
dir2hdg(vect2_t dir)
{
	double res;

	if (dir.x >= 0 && dir.y >= 0)
		res = RAD2DEG(asin(dir.x / vect2_abs(dir)));
	else if (dir.x < 0 && dir.y >= 0)
		res = 360 + RAD2DEG(asin(dir.x / vect2_abs(dir)));
	else if (dir.x >= 0 && dir.y < 0)
		res = 180 - RAD2DEG(asin(dir.x / vect2_abs(dir)));
	else
		res = 180 - RAD2DEG(asin(dir.x / vect2_abs(dir)));

	/*
	 * The result might VERY subtly be off by just a fraction from a normal
	 * heading, causing this to crash other assertion-checking functions.
	 */
	return (normalize_hdg(res));
}

bool_t
is_on_arc(double angle_x, double angle1, double angle2, bool_t cw)
{
	if (cw) {
		if (angle1 < angle2)
			return (angle_x >= angle1 && angle_x <= angle2);
		else
			return (angle_x >= angle1 || angle_x <= angle2);
	} else {
		if (angle1 < angle2)
			return (angle_x <= angle1 || angle_x >= angle2);
		else
			return (angle_x <= angle1 && angle_x >= angle2);
	}
}

fpp_t
stereo_fpp_init(geo_pos2_t center, double rot, const ellip_t *ellip,
    bool_t allow_inv)
{
	return (fpp_init(center, rot, -2 * EARTH_MSL, ellip, allow_inv));
}

double
vect2_dotprod(vect2_t a, vect2_t b)
{
	return (a.x * b.x + a.y * b.y);
}

vect2_t
vect2_mean(vect2_t a, vect2_t b)
{
	return (VECT2((a.x + b.x) / 2, (a.y + b.y) / 2));
}

vect2_t
vect2_rot(vect2_t v, double a)
{
	double sin_a = sin(DEG2RAD(-a)), cos_a = cos(DEG2RAD(-a));
	return (VECT2(v.x * cos_a - v.y * sin_a, v.x * sin_a + v.y * cos_a));
}

vect3_t
vect3_rot(vect3_t v, double a, unsigned axis)
{
	ASSERT3U(axis, <=, 2);
	switch (axis) {
	case 0: {
		double sin_a = sin(DEG2RAD(-a)), cos_a = cos(DEG2RAD(-a));
		return (VECT3(v.x, v.y * cos_a - v.z * sin_a,
		    v.y * sin_a + v.z * cos_a));
	}
	case 1: {
		double sin_a = sin(DEG2RAD(a)), cos_a = cos(DEG2RAD(a));
		return (VECT3(v.x * cos_a - v.z * sin_a, v.y,
		    v.x * sin_a + v.z * cos_a));
	}
	case 2: {
		double sin_a = sin(DEG2RAD(-a)), cos_a = cos(DEG2RAD(-a));
		return (VECT3(v.x * cos_a - v.y * sin_a,
		    v.x * sin_a + v.y * cos_a, v.z));
	}
	default:
		VERIFY_MSG(0, "Invalid axis value (%d) passed", axis);
	}
}

/* BPB P1-P5 support adaptations by wahltho (2026); see support/README.md. */

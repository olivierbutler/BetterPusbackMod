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

#ifndef	BP_SUPPORT_GEOM_H
#define	BP_SUPPORT_GEOM_H

#include <math.h>
#include <stddef.h>

#include "base.h"

#ifdef	__cplusplus
extern "C" {
#endif

#ifndef	M_PI
#define	M_PI	3.14159265358979323846
#endif

typedef struct {
	double	lat;
	double	lon;
	double	elev;
} geo_pos3_t;

typedef struct {
	double	lat;
	double	lon;
} geo_pos2_t;

typedef struct {
	double	x;
	double	y;
	double	z;
} vect3_t;

typedef struct vect2_s {
	double	x;
	double	y;
} vect2_t;

typedef struct {
	double	a;
	double	b;
	double	f;
	double	ecc;
	double	ecc2;
	double	r;
} ellip_t;

typedef struct {
	double	sph_matrix[3 * 3];
	double	rot_matrix[2 * 2];
	bool_t	inv;
} sph_xlate_t;

typedef struct {
	const ellip_t	*ellip;
	sph_xlate_t	xlate;
	sph_xlate_t	inv_xlate;
	bool_t		allow_inv;
	double		dist;
	vect2_t		scale;
} fpp_t;

#define	RAD2DEG_RATIO	(M_PI / 180.0)
#define	DEG2RAD_RATIO	(180.0 / M_PI)
#define	DEG2RAD(_d)	((_d) * RAD2DEG_RATIO)
#define	RAD2DEG(_r)	((_r) * DEG2RAD_RATIO)

#define	EARTH_MSL	6371200

#define	GEO_POS2(_lat, _lon) \
	((geo_pos2_t){ (_lat), (_lon) })
#define	GEO_POS3(_lat, _lon, _elev) \
	((geo_pos3_t){ (_lat), (_lon), (_elev) })
#define	GEO2_TO_GEO3(_v, _a) \
	((geo_pos3_t){ (_v).lat, (_v).lon, (_a) })
#define	GEO3_TO_GEO2(_v) \
	((geo_pos2_t){ (_v).lat, (_v).lon })
#define	GEO3_FT2M(_v) \
	GEO_POS3((_v).lat, (_v).lon, FEET2MET((_v).elev))

#define	VECT2(_x, _y)		((vect2_t){ (_x), (_y) })
#define	VECT3(_x, _y, _z)	((vect3_t){ (_x), (_y), (_z) })
#define	VECT2_EQ(_a, _b) \
	((_a).x == (_b).x && (_a).y == (_b).y)

#define	ZERO_VECT2		((vect2_t){ 0.0, 0.0 })
#define	ZERO_VECT3		((vect3_t){ 0.0, 0.0, 0.0 })
#define	NULL_VECT2		((vect2_t){ NAN, NAN })
#define	NULL_VECT3		((vect3_t){ NAN, NAN, NAN })

#define	IS_NULL_VECT(_a)	(isnan((_a).x))
#define	IS_NULL_VECT2(_a)	(isnan((_a).x) || isnan((_a).y))
#define	IS_NULL_VECT3(_a) \
	(isnan((_a).x) || isnan((_a).y) || isnan((_a).z))
#define	IS_ZERO_VECT2(_a)	((_a).x == 0.0 && (_a).y == 0.0)

#define	wgs84			bp_support_wgs84
#define	vect3_abs		bp_support_vect3_abs
#define	vect2_abs		bp_support_vect2_abs
#define	vect3_dist		bp_support_vect3_dist
#define	vect2_dist		bp_support_vect2_dist
#define	vect3_add		bp_support_vect3_add
#define	vect2_add		bp_support_vect2_add
#define	vect3_sub		bp_support_vect3_sub
#define	vect2_sub		bp_support_vect2_sub
#define	vect3_scmul		bp_support_vect3_scmul
#define	vect2_scmul		bp_support_vect2_scmul
#define	vect3_set_abs		bp_support_vect3_set_abs
#define	vect2_set_abs		bp_support_vect2_set_abs
#define	vect2_norm		bp_support_vect2_norm
#define	vect3_neg		bp_support_vect3_neg
#define	vect2_neg		bp_support_vect2_neg
#define	geo2sph			bp_support_geo2sph
#define	sph2ecef		bp_support_sph2ecef
#define	geo2ecef_mtr		bp_support_geo2ecef_mtr
#define	geo2ecef_ft		bp_support_geo2ecef_ft
#define	sph_xlate_init		bp_support_sph_xlate_init
#define	sph_xlate_vect		bp_support_sph_xlate_vect
#define	fpp_init		bp_support_fpp_init
#define	ortho_fpp_init		bp_support_ortho_fpp_init
#define	geo2fpp			bp_support_geo2fpp
#define	vect2vect_isect	bp_support_vect2vect_isect
#define	hdg2dir			bp_support_hdg2dir
#define	dir2hdg			bp_support_dir2hdg

extern const ellip_t wgs84;

double vect3_abs(vect3_t a);
double vect2_abs(vect2_t a);
double vect3_dist(vect3_t a, vect3_t b);
double vect2_dist(vect2_t a, vect2_t b);
vect3_t vect3_add(vect3_t a, vect3_t b);
vect2_t vect2_add(vect2_t a, vect2_t b);
vect3_t vect3_sub(vect3_t a, vect3_t b);
vect2_t vect2_sub(vect2_t a, vect2_t b);
vect3_t vect3_scmul(vect3_t a, double b);
vect2_t vect2_scmul(vect2_t a, double b);
vect3_t vect3_set_abs(vect3_t a, double abs);
vect2_t vect2_set_abs(vect2_t a, double abs);
vect2_t vect2_norm(vect2_t v, bool_t right);
vect3_t vect3_neg(vect3_t v);
vect2_t vect2_neg(vect2_t v);

geo_pos3_t geo2sph(geo_pos3_t pos, const ellip_t *ellip);
vect3_t sph2ecef(geo_pos3_t pos);
vect3_t geo2ecef_mtr(geo_pos3_t pos, const ellip_t *ellip);
vect3_t geo2ecef_ft(geo_pos3_t pos, const ellip_t *ellip);
sph_xlate_t sph_xlate_init(geo_pos2_t displac, double rot, bool_t inv);
vect3_t sph_xlate_vect(vect3_t p, const sph_xlate_t *xlate);
fpp_t fpp_init(geo_pos2_t center, double rot, double dist,
    const ellip_t *ellip, bool_t allow_inv);
fpp_t ortho_fpp_init(geo_pos2_t center, double rot, const ellip_t *ellip,
    bool_t allow_inv);
vect2_t geo2fpp(geo_pos2_t pos, const fpp_t *fpp);

vect2_t vect2vect_isect(vect2_t a, vect2_t oa, vect2_t b, vect2_t ob,
    bool_t confined);
vect2_t hdg2dir(double truehdg);
double dir2hdg(vect2_t dir);

#define is_on_arc bp_support_is_on_arc
#define stereo_fpp_init bp_support_stereo_fpp_init
#define vect2_dotprod bp_support_vect2_dotprod
#define vect2_mean bp_support_vect2_mean
#define vect2_rot bp_support_vect2_rot
#define vect3_rot bp_support_vect3_rot
bool_t is_on_arc(double angle_x, double angle1, double angle2, bool_t cw);
fpp_t stereo_fpp_init(geo_pos2_t center, double rot, const ellip_t *ellip,
    bool_t allow_inv);
double vect2_dotprod(vect2_t a, vect2_t b);
vect2_t vect2_mean(vect2_t a, vect2_t b);
vect2_t vect2_rot(vect2_t v, double a);
vect3_t vect3_rot(vect3_t v, double a, unsigned axis);
#define NULL_GEO_POS2 ((geo_pos2_t){NAN, NAN})
#define IS_NULL_GEO_POS(a) (isnan((a).lat))

#ifdef	__cplusplus
}
#endif

#endif	/* BP_SUPPORT_GEOM_H */

/* BPB P1-P5 support adaptations by wahltho (2026); see support/README.md. */

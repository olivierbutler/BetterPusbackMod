#ifndef BP_TOWBAR_ROUTE_H
#define BP_TOWBAR_ROUTE_H

#include "driving.h"
#include "towbar_kinematics.h"
#include "support/math_support.h"

/* In forward motion lead the aircraft from the tractor, rather than
 * feeding the reactive aircraft steering command into an inverse system.
 * Project a future main-gear pose into the equivalent tractor rear axle. */
static inline double
bp_bar_forward_curvature(const list_t *route, vect2_t main, double hdg,
    double wa, double span, double d, const bp_bar_state_t *bar)
{
    const seg_t *seg = list_head(route);
    if (seg == NULL || seg->backward)
        return 0;
    double ahead = 8, ref_hdg = seg->start_hdg, curvature = 0;
    vect2_t point = seg->start_pos;
    bool current = true;
    for (; seg != NULL && !seg->backward; seg = list_next(route, seg)) {
        double remaining, length, along;
        int side = 1;
        if (seg->type == SEG_TYPE_STRAIGHT) {
            length = seg->len;
            along = current ? bp_bar_clamp(vect2_dotprod(vect2_sub(main,
                seg->start_pos), hdg2dir(seg->start_hdg)), 0, length) : 0;
        } else {
            side = seg->turn.right ? 1 : -1;
            length = BP_BAR_RAD(motion_envelope_sweep(seg->start_hdg,
                seg->end_hdg, side)) * seg->turn.r;
            along = current ? length - motion_envelope_arc_m(seg->start_pos.x,
                seg->start_pos.y, seg->start_hdg, seg->end_hdg,
                seg->turn.r, seg->turn.right, false, true, main.x, main.y) : 0;
        }
        if (!isfinite(along) || !isfinite(length))
            return NAN;
        remaining = length - along;
        if (ahead <= remaining) {
            along += ahead;
            if (seg->type == SEG_TYPE_STRAIGHT) {
                point = vect2_add(seg->start_pos, vect2_scmul(hdg2dir(seg->start_hdg), along));
                ref_hdg = seg->start_hdg;
            } else {
                vect2_t center = vect2_add(seg->start_pos, vect2_scmul(
                    vect2_norm(hdg2dir(seg->start_hdg), seg->turn.right), seg->turn.r));
                ref_hdg = normalize_hdg(seg->start_hdg + side * BP_BAR_DEG(along / seg->turn.r));
                point = vect2_sub(center, vect2_scmul(vect2_norm(hdg2dir(ref_hdg),
                    seg->turn.right), seg->turn.r));
                /* The planned main-gear curve has a sharp curvature step.
                 * Blend the reference articulation over the adjoining arc
                 * so the tractor target stays continuous at the tangent. */
                double blend = bp_bar_clamp(fmin(along, length - along) / 2, 0, 1);
                curvature = side * blend * blend * (3 - 2 * blend) / seg->turn.r;
            }
            ahead = 0;
            break;
        }
        ahead -= remaining;
        point = seg->end_pos;
        ref_hdg = seg->end_hdg;
        current = false;
    }
    point = vect2_add(point, vect2_scmul(hdg2dir(ref_hdg), ahead));
    double a = atan(wa * curvature), f = sin(a) / wa;
    double b = atan(span * f) + asin(d * f / hypot(1, span * f));
    double th = normalize_hdg(hdg + BP_BAR_DEG(bar->a + bar->b));
    vect2_t rear = vect2_add(main, vect2_scmul(hdg2dir(hdg), wa));
    rear = vect2_add(rear, vect2_scmul(hdg2dir(hdg + BP_BAR_DEG(bar->a)), span));
    rear = vect2_add(rear, vect2_scmul(hdg2dir(th), d));
    point = vect2_add(point, vect2_scmul(hdg2dir(ref_hdg), wa));
    point = vect2_add(point, vect2_scmul(hdg2dir(ref_hdg + BP_BAR_DEG(a)), span));
    point = vect2_add(point, vect2_scmul(hdg2dir(ref_hdg + BP_BAR_DEG(a+b)), d));
    vect2_t delta = vect2_sub(point, rear);
    return 2 * vect2_dotprod(delta, vect2_norm(hdg2dir(th), B_TRUE)) /
        fmax(vect2_dotprod(delta, delta), 1);
}

#endif

/* P5 include/diagnostic adaptation by wahltho (2026). */

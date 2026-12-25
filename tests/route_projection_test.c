/* Host-only SDK model + actual production projection and selection owners. */
#include <assert.h>
#include <float.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef strlcpy
#undef strlcpy
#endif
#include "support/base.h"
#include "support/geom.h"
#include "support/math_support.h"
#include <XPLMScenery.h>
#include <XPLMUtilities.h>
#include "driving.h"

#define BP_WARN_LOG ""
int bp_xp_ver = 12450;
void log_impl(const char *file, int line, const char *fmt, ...)
{ (void)file; (void)line; (void)fmt; }
void XPLMDebugString(const char *message) { (void)message; }

static struct {
    double lat, lon, elevation, sx, sz;
    vect3_t origin;
    unsigned creates, destroys, probes, transforms;
    int fail_create, bad_world, bad_local, fail_probe_at, bad_hit_at, oscillate;
} sdk;
static double max_roundtrip;
static unsigned roundtrips, failure_checks, loader_checks;
static unsigned live_copies;

/* WGS84 ENU scene model, not an emulation of X-Plane's exact earth model. */
static geo_pos3_t inverse_ecef(vect3_t p)
{
    const double radial = hypot(p.x, p.y);
    double lat = atan2(p.z, radial * (1-wgs84.ecc2));
    for (unsigned i = 0; i < 15; i++) {
        double n = wgs84.a/sqrt(1-wgs84.ecc2*POW2(sin(lat)));
        lat = atan2(p.z+wgs84.ecc2*n*sin(lat), radial);
    }
    double n = wgs84.a/sqrt(1-wgs84.ecc2*POW2(sin(lat)));
    double h = radial*cos(lat)+p.z*sin(lat)-n*(1-wgs84.ecc2*POW2(sin(lat)));
    return GEO_POS3(RAD2DEG(lat), RAD2DEG(atan2(p.y,p.x)), h);
}

void XPLMWorldToLocal(double lat, double lon, double alt,
    double *x, double *y, double *z)
{
    sdk.transforms++;
    vect3_t p = geo2ecef_mtr(GEO_POS3(lat,lon,alt), &wgs84);
    double dx=p.x-sdk.origin.x, dy=p.y-sdk.origin.y, dz=p.z-sdk.origin.z;
    double a=DEG2RAD(sdk.lat), b=DEG2RAD(sdk.lon);
    *x=-sin(b)*dx+cos(b)*dy;
    *y=cos(a)*cos(b)*dx+cos(a)*sin(b)*dy+sin(a)*dz;
    *z=sin(a)*cos(b)*dx+sin(a)*sin(b)*dy-cos(a)*dz;
    if (sdk.bad_world) *x = NAN;
}

void XPLMLocalToWorld(double x, double y, double z,
    double *lat, double *lon, double *alt)
{
    double a=DEG2RAD(sdk.lat), b=DEG2RAD(sdk.lon);
    vect3_t p=VECT3(sdk.origin.x-sin(b)*x+cos(a)*cos(b)*y+sin(a)*cos(b)*z,
        sdk.origin.y+cos(b)*x+cos(a)*sin(b)*y+sin(a)*sin(b)*z,
        sdk.origin.z+sin(a)*y-cos(a)*z);
    geo_pos3_t g=inverse_ecef(p);
    *lat=g.lat; *lon=g.lon; *alt=g.elev;
    if (sdk.bad_local) *alt=NAN;
}

XPLMProbeRef XPLMCreateProbe(XPLMProbeType type)
{
    assert(type == xplm_ProbeY);
    sdk.creates++;
    return sdk.fail_create ? NULL : &sdk;
}

void XPLMDestroyProbe(XPLMProbeRef p)
{ assert(p == &sdk); sdk.destroys++; }

XPLMProbeResult XPLMProbeTerrainXYZ(XPLMProbeRef p, float x, float y,
    float z, XPLMProbeInfo_t *hit)
{
    assert(p == &sdk && y == 0 && hit->structSize == sizeof(*hit));
    sdk.probes++;
    if ((int)sdk.probes == sdk.fail_probe_at) return xplm_ProbeMissed;
    double target=sdk.elevation+sdk.sx*x+sdk.sz*z;
    if (sdk.oscillate) target += sdk.probes%2 ? 3000 : -3000;
    double lo=-100000, hi=100000;
    /* A vertical ray through a constant-MSL or sloping-MSL surface. */
    for (unsigned i=0; i<55; i++) {
        double lat,lon,alt, mid=(lo+hi)/2;
        XPLMLocalToWorld(x,mid,z,&lat,&lon,&alt);
        if (alt < target) lo=mid; else hi=mid;
    }
    hit->locationX=x; hit->locationY=(lo+hi)/2; hit->locationZ=z;
    if ((int)sdk.probes == sdk.bad_hit_at) hit->locationY=NAN;
    return xplm_ProbeHitTerrain;
}

#include "projection_saver.inc"
static void *tracked_calloc(size_t count, size_t size)
{ void *p=calloc(count,size); assert(p); live_copies++; return p; }
static void tracked_free(void *p)
{ assert(p && live_copies); live_copies--; free(p); }
#define safe_calloc tracked_calloc
#define free tracked_free
#include "projection_conversion.inc"
#undef free
#undef safe_calloc

static list_t cache;
static avl_tree_t *routes_load(void);
static void routes_free(avl_tree_t *);
#include "projection_loaders.inc"

static int fail_table_load;
static avl_tree_t *routes_load(void)
{
    if (fail_table_load) return NULL;
    avl_tree_t *tree=calloc(1,sizeof(*tree));
    route_table_create(tree);
    if (list_head(&cache)) {
        route_t *r=calloc(1,sizeof(*r));
        list_create(&r->segs,sizeof(seg_t),offsetof(seg_t,node));
        for (seg_t *s=list_head(&cache); s; s=list_next(&cache,s)) {
            seg_t *copy=calloc(1,sizeof(*copy)); *copy=*s;
            memset(&copy->node,0,sizeof(copy->node));
            list_insert_tail(&r->segs,copy);
        }
        seg_t *first=list_head(&r->segs);
        r->pos=first->start_pos_geo; r->hdg=first->start_hdg;
        r->pos_ecef=geo2ecef_mtr(GEO_POS3(r->pos.lat,r->pos.lon,0),&wgs84);
        avl_add(tree,r);
    }
    return tree;
}

static void reset_sdk(double lat, double lon, double elevation)
{
    assert(live_copies == 0);
    memset(&sdk,0,sizeof(sdk));
    sdk.lat=lat; sdk.lon=lon; sdk.elevation=elevation;
    sdk.origin=geo2ecef_mtr(GEO_POS3(lat,lon,0),&wgs84);
}

static void list_init(list_t *l)
{ list_create(l,sizeof(seg_t),offsetof(seg_t,node)); }
static void dispose(list_t *l, bool_t tracked)
{
    seg_t *s;
    while ((s=list_remove_head(l)) != NULL) {
        if (tracked) tracked_free(s); else free(s);
    }
    list_destroy(l);
}
static void append(list_t *l, seg_t s)
{
    seg_t *copy=calloc(1,sizeof(*copy)); *copy=s;
    memset(&copy->node,0,sizeof(copy->node)); list_insert_tail(l,copy);
}

static seg_t save_segment(vect2_t start, vect2_t end, bool_t turn)
{
    seg_t s={.type=turn ? SEG_TYPE_TURN : SEG_TYPE_STRAIGHT,
        .start_pos=start,.end_pos=end,.start_hdg=310.9,.end_hdg=280.9,
        .have_local_coords=B_TRUE,.backward=B_TRUE,.user_placed=B_TRUE};
    if (turn) {s.turn.r=6.649; s.turn.right=B_TRUE;}
    else s.len=vect2_dist(start,end);
    seg_local2world(&s);
    assert(s.have_world_coords);
    s.have_local_coords=B_FALSE;
    if (!turn) s.len=vect3_dist(geo2ecef_mtr(GEO_POS3(s.start_pos_geo.lat,
        s.start_pos_geo.lon,0),&wgs84),geo2ecef_mtr(GEO_POS3(s.end_pos_geo.lat,
        s.end_pos_geo.lon,0),&wgs84));
    return s;
}

static void roundtrip_cases(void)
{
    const double origins[][2]={{0,0},{50,-119},{78,15},{-34,151},{0,179.9}};
    const double heights[]={-400,0,430,2000,7000};
    const vect2_t starts[]={{0,0},{-27279,50101},{90000,-80000},
        {150000,-160000},{150000.0078125,-160000.0078125}};
    for (unsigned o=0;o<5;o++) for (unsigned h=0;h<5;h++)
    for (unsigned p=0;p<5;p++) for (unsigned slope=0;slope<2;slope++)
    for (unsigned turn=0;turn<2;turn++) {
        reset_sdk(origins[o][0],origins[o][1],heights[h]);
        sdk.sx=slope*.005; sdk.sz=slope*-.003;
        vect2_t end=vect2_add(starts[p],VECT2(300,127));
        seg_t s=save_segment(starts[p],end,turn), before=s;
        unsigned calls=sdk.probes;
        assert(seg_world2local(&s));
        assert(sdk.probes-calls >= 4 && sdk.probes-calls <= 8 &&
            sdk.creates == sdk.destroys);
        double error=fmax(vect2_dist(s.start_pos,starts[p]),vect2_dist(s.end_pos,end));
        max_roundtrip=fmax(max_roundtrip,error); assert(error < .01);
        assert(memcmp(&s.start_pos_geo,&before.start_pos_geo,sizeof(geo_pos2_t)) == 0);
        assert(memcmp(&s.end_pos_geo,&before.end_pos_geo,sizeof(geo_pos2_t)) == 0);
        assert(s.start_hdg==before.start_hdg && s.end_hdg==before.end_hdg &&
            s.backward==before.backward && s.user_placed==before.user_placed);
        if (turn) assert(memcmp(&s.turn,&before.turn,sizeof(s.turn)) == 0);
        else assert(s.len == vect2_dist(s.start_pos,s.end_pos));
        seg_t local=s; calls=sdk.probes;
        assert(seg_world2local(&s) && sdk.probes==calls &&
            memcmp(&s,&local,sizeof(s))==0);
        roundtrips++;
    }
}

static void failure_cases(void)
{
    for (unsigned mode=0;mode<10;mode++) {
        reset_sdk(50,-119,430);
        seg_t s=save_segment(VECT2(-27000,50000),VECT2(-26700,50100),B_FALSE);
        if (mode==0) sdk.fail_create=1;
        if (mode==1) sdk.bad_world=1;
        if (mode==2) sdk.bad_local=1;
        if (mode==3) sdk.fail_probe_at=sdk.probes+1;
        if (mode==4) sdk.bad_hit_at=sdk.probes+1;
        if (mode==5) sdk.oscillate=1;
        if (mode==6) s.start_pos_geo.lat=NAN;
        if (mode==7) s.end_pos_geo.lon=181;
        if (mode==8) s.have_world_coords=B_FALSE;
        if (mode==9) sdk.fail_probe_at=sdk.probes+3; /* end after converged start */
        seg_t before=s;
        unsigned calls=sdk.probes;
        assert(!seg_world2local(&s));
        if (mode==5) assert(sdk.probes-calls==ROUTE_PROJECTION_MAX_PASSES);
        if (mode==9) assert(sdk.probes-calls==3);
        assert(memcmp(&s,&before,sizeof(s))==0);
        assert(sdk.creates == sdk.destroys+(sdk.fail_create ? 1u:0u));
        failure_checks++;
    }
}

static void loader_cases(void)
{
    for (unsigned legacy=0;legacy<2;legacy++) for (unsigned fail=0;fail<4;fail++) {
        reset_sdk(50,-119,430); list_init(&cache);
        seg_t s=save_segment(VECT2(-27279,50101),VECT2(-27276,50099),B_TRUE);
        append(&cache,s);
        append(&cache,save_segment(s.end_pos,VECT2(-27200,50080),B_FALSE));
        seg_t before=*(seg_t *)list_head(&cache);
        list_t out; list_init(&out);
        if (fail==1) sdk.fail_probe_at=sdk.probes+1;
        if (fail==2) ((seg_t *)list_tail(&cache))->end_pos_geo.lat=NAN;
        fail_table_load=(fail==3);
        if (legacy) route_load_legacy(s.start_pos_geo,s.start_hdg,&out);
        else route_load(s.start_pos_geo,s.start_hdg,&out);
        fail_table_load=0;
        assert(list_count(&out)==(fail ? 0u:2u));
        assert(memcmp(list_head(&cache),&before,sizeof(before))==0);
        if (!fail) {
            seg_t *first=list_head(&out), *last=list_tail(&out);
            assert(vect2_dist(first->start_pos,s.start_pos)<.01);
            assert(last->len==vect2_dist(last->start_pos,last->end_pos));
            dispose(&out,B_TRUE);
        } else list_destroy(&out);
        assert(live_copies==0 && sdk.creates==sdk.destroys);
        dispose(&cache,B_FALSE); loader_checks++;
    }
    /* Geographic match at the correct stand, then local projection diverges. */
    reset_sdk(50,-119,430); list_init(&cache);
    seg_t s=save_segment(VECT2(-27279,50101),VECT2(-27200,50080),B_FALSE);
    append(&cache,s);
    double old_x, old_y, old_z;
    XPLMWorldToLocal(s.start_pos_geo.lat, s.start_pos_geo.lon, 0,
        &old_x, &old_y, &old_z);
    assert(vect2_dist(VECT2(old_x, -old_z), s.start_pos) > 3.7);
    list_t out; list_init(&out);
    route_load_legacy(s.start_pos_geo,s.start_hdg,&out);
    assert(list_count(&out)==1 && vect2_dist(((seg_t *)list_head(&out))->start_pos,s.start_pos)<.01);
    dispose(&out,B_TRUE);
    /* A start outside the existing 30 m tolerance requires no terrain probe. */
    double lat,lon,alt;
    XPLMLocalToWorld(s.start_pos.x+31,430,-s.start_pos.y,&lat,&lon,&alt);
    list_init(&out); unsigned probes=sdk.probes;
    route_load_legacy(GEO_POS2(lat,lon),s.start_hdg,&out);
    assert(list_head(&out)==NULL && sdk.probes==probes);
    list_destroy(&out); dispose(&cache,B_FALSE); loader_checks+=2;
}

int main(void)
{
    roundtrip_cases();
    failure_cases();
    loader_cases();
    printf("Saved-route projection: %u roundtrips, %u conversion failures, "
        "%u loader cases passed (max error %.8g m).\n",
        roundtrips, failure_checks, loader_checks, max_roundtrip);
    return 0;
}

#include <assert.h>
#include <errno.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef bool bool_t;
typedef struct { double lat, lon; } geo_pos2_t;
typedef struct { double x, y, z; } vect3_t;
typedef struct { unsigned count; } list_t;
typedef struct { list_t segs; } route_t;
typedef struct { route_t *routes[8]; unsigned count; } avl_tree_t;
enum { SEG_TYPE_STRAIGHT, SEG_TYPE_TURN };
typedef struct {
    unsigned type, have_world_coords, backward, user_placed;
    geo_pos2_t start_pos_geo, end_pos_geo;
    double start_hdg, end_hdg;
    union { double len; struct { double r; unsigned right; } turn; };
} seg_t;
#define B_TRUE true
#define BP_ERROR_LOG ""
#define BP_WARN_LOG ""
#define ROUTE_TABLE_DIRS ""
#define ROUTE_TABLE_FILENAME ""
#define GEO_POS3(a,b,c) ((vect3_t){a,b,c})
#define logMsg(...) ((void)0)
static const int wgs84 = 0;
static const char *path;
static unsigned allocated;
static void *safe_calloc(size_t count, size_t size) {
    void *p = calloc(count, size); assert(p); return p;
}
static char *mkpathname(const char *a, const char *b, void *end) {
    (void)a; (void)b; (void)end;
    char *result = malloc(strlen(path) + 1); assert(result);
    return strcpy(result, path);
}
static void route_table_create(avl_tree_t *t) { t->count = 0; }
static void route_free(route_t *r) { assert(allocated); allocated--; free(r); }
static void route_table_destroy(avl_tree_t *t) {
    for (unsigned i = 0; i < t->count; i++) route_free(t->routes[i]);
}
static route_t *route_alloc(avl_tree_t *t, const list_t *segs) {
    assert(!t && !segs); allocated++; return safe_calloc(1, sizeof(route_t));
}
static void *list_head(list_t *list) { return list->count ? list : NULL; }
static bool is_valid_hdg(double v) { return isfinite(v) && v >= 0 && v <= 360; }
static vect3_t geo2ecef_mtr(vect3_t pos, const int *datum) { (void)datum; return pos; }
static double vect3_dist(vect3_t a, vect3_t b) { return hypot(a.x-b.x, a.y-b.y); }
static void route_seg_append(avl_tree_t *t, route_t *r, const seg_t *seg) {
    assert(seg->have_world_coords);
    if (!r->segs.count) { assert(t->count < 8); t->routes[t->count++] = r; }
    r->segs.count++;
}

#include "route_cache_parse.inc"

static void check(const char *content, unsigned count, bool valid) {
    FILE *f = fopen(path, "w"); assert(f);
    assert(fputs(content, f) >= 0 && fclose(f) == 0);
    avl_tree_t *t = routes_load();
    assert((t != NULL) == valid);
    if (t) {
        assert(t->count == count);
        route_table_destroy(t); free(t);
    }
    assert(allocated == 0);
    f = fopen(path, "r"); assert(f);
    char buffer[2048]; size_t n = fread(buffer, 1, sizeof(buffer)-1, f);
    buffer[n] = 0; assert(fclose(f) == 0 && strcmp(buffer, content) == 0);
}

int main(int argc, char **argv) {
    assert(argc == 2); path = argv[1];
    avl_tree_t *t = routes_load(); assert(t && !t->count); free(t);
#define STRAIGHT "seg 0 1 1 315.6 2 2 315.6 1 0\n"
#define TURN "seg 1 2 2 315.6 3 3 44.6 1 "
    check("# cache\nroute\n" STRAIGHT TURN "17.219 0 1\nroute\n" STRAIGHT, 2, true);
    check("route\n" STRAIGHT TURN "\nroute\n" STRAIGHT, 0, false);
    check("route\n" STRAIGHT TURN "nan 0 1\n", 0, false);
    check("route\n" STRAIGHT TURN "0 0 1\n", 0, false);
    check("route\n" STRAIGHT TURN "17.219 0\n", 0, false);
    check("route\n" STRAIGHT "route\n", 0, false);
    check("route\nroute\n" STRAIGHT, 0, false);
    check("route\n" STRAIGHT "nonsense\n", 0, false);
    check("# cache only", 0, true);
    puts("Legacy cache: 9 complete/truncated/invalid parse cases plus missing file passed");
}

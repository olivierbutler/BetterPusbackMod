#include <assert.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef int bool_t;
typedef struct { double x, y, z; } vect3_t;
typedef struct { double lat, lon; } geo_pos2_t;
typedef struct { double lat, lon, alt; } geo_pos3_t;
typedef struct seg_s {
    struct seg_s *next;
    struct { void *prev, *next; } node;
    vect3_t start;
    double heading;
    int id, local;
} seg_t;
typedef struct { seg_t *head; } list_t;
typedef struct route_s {
    struct route_s *next;
    vect3_t pos_ecef;
    double hdg;
    list_t segs;
} route_t;
typedef struct { route_t *head; } avl_tree_t;

#define ASSERT(expr) assert(expr)
#define B_FALSE 0
#define B_TRUE 1
#define BP_WARN_LOG ""
#define logMsg(...) ((void)0)
#define ASSERT3P(a, op, b) assert((a) op (b))
#define GEO_POS3(lat_, lon_, alt_) ((geo_pos3_t){ (lat_), (lon_), (alt_) })
#define AVL_NEXT(table, route) ((void)(table), (route)->next)
static avl_tree_t disk_cache;
static const int wgs84 = 0;
static unsigned writes;

static double vect3_dist(vect3_t a, vect3_t b) {
    return sqrt(pow(a.x-b.x, 2) + pow(a.y-b.y, 2) + pow(a.z-b.z, 2));
}
static double rel_hdg(double a, double b) { return remainder(b-a, 360); }
static vect3_t geo2ecef_mtr(geo_pos3_t pos, const int *datum) {
    (void)datum;
    /* Matching tests use metre coordinates; real geodesy is not under test. */
    return (vect3_t){pos.lat, pos.lon, pos.alt};
}
static void *safe_calloc(size_t count, size_t size) {
    void *result = calloc(count, size);
    assert(result != NULL);
    return result;
}
static seg_t *list_head(const list_t *list) { return list->head; }
static seg_t *list_next(const list_t *list, const seg_t *seg) {
    (void)list;
    return seg->next;
}
static void list_insert_tail(list_t *list, seg_t *seg) {
    seg_t **tail = &list->head;
    while (*tail != NULL)
        tail = &(*tail)->next;
    *tail = seg;
    seg->next = NULL;
}
static bool_t seg_world2local(seg_t *seg) { seg->local = 1; return B_TRUE; }
static void list_create(list_t *list, size_t size, size_t offset) {
    (void)size; (void)offset;
    list->head = NULL;
}
static seg_t *list_remove_head(list_t *list) {
    seg_t *head = list->head;
    if (head != NULL) list->head = head->next;
    return head;
}
static void list_destroy(list_t *list) { assert(list->head == NULL); }
static void list_move_tail(list_t *dest, list_t *source) {
    assert(dest->head == NULL);
    dest->head = source->head;
    source->head = NULL;
}
static void list_free(list_t *list) {
    while (list->head != NULL) {
        seg_t *seg = list->head;
        list->head = seg->next;
        free(seg);
    }
}
static route_t *avl_first(avl_tree_t *table) { return table->head; }
static void avl_remove(avl_tree_t *table, route_t *route) {
    route_t **node = &table->head;
    while (*node != route) {
        assert(*node != NULL);
        node = &(*node)->next;
    }
    *node = route->next;
}
static void route_free(route_t *route) {
    list_free(&route->segs);
    free(route);
}
static void table_free(avl_tree_t *table) {
    while (table->head != NULL) {
        route_t *route = table->head;
        avl_remove(table, route);
        route_free(route);
    }
}
static list_t clone_segs(const list_t *source) {
    list_t result = {0};
    for (seg_t *seg = source->head; seg != NULL; seg = seg->next) {
        seg_t *copy = safe_calloc(1, sizeof(*copy));
        *copy = *seg;
        list_insert_tail(&result, copy);
    }
    return result;
}
static route_t *route_alloc(avl_tree_t *table, const list_t *segs) {
    route_t *route = safe_calloc(1, sizeof(*route));
    route->pos_ecef = segs->head->start;
    route->hdg = segs->head->heading;
    route->segs = clone_segs(segs);
    route->next = table->head;
    table->head = route;
    return route;
}
static avl_tree_t *routes_load(void) {
    avl_tree_t *table = safe_calloc(1, sizeof(*table));
    for (route_t *r = disk_cache.head; r != NULL; r = r->next)
        route_alloc(table, &r->segs);
    return table;
}
static int routes_store(avl_tree_t *table) {
    ++writes;
    table_free(&disk_cache);
    for (route_t *r = table->head; r != NULL; r = r->next)
        route_alloc(&disk_cache, &r->segs);
    return 1;
}
static void routes_free(avl_tree_t *table) {
    table_free(table);
    free(table);
}

#include "legacy_route_cache.inc"

static void cache_route_xy(double x, double y, double heading, int id) {
    seg_t seg = {.start = {x, y, 0}, .heading = heading, .id = id};
    list_t list = {.head = &seg};
    route_alloc(&disk_cache, &list);
}

static void cache_route(double x, double heading, int id) {
    cache_route_xy(x, 0, heading, id);
}

static unsigned cache_count(void) {
    unsigned count = 0;
    for (route_t *r = disk_cache.head; r != NULL; r = r->next)
        ++count;
    return count;
}

static void test_boundaries(void) {
    route_t anchor = {.pos_ecef = {0, 0, 0}, .hdg = 0};
    route_t candidate = {.pos_ecef = {1, 0, 0}, .hdg = 359};
    assert(legacy_route_matches(&candidate, &anchor));
    assert(legacy_route_matches(&anchor, &candidate));
    candidate.pos_ecef.x = nextafter(1, INFINITY);
    assert(!legacy_route_matches(&candidate, &anchor));
    candidate.pos_ecef.x = 1;
    candidate.hdg = 358.999;
    assert(!legacy_route_matches(&candidate, &anchor));
    candidate.hdg = 1;
    assert(legacy_route_matches(&candidate, &anchor));
    candidate.hdg = nextafter(1, INFINITY);
    assert(!legacy_route_matches(&candidate, &anchor));
    candidate.hdg = 0;
    candidate.pos_ecef = (vect3_t){0, 0, 1};
    assert(legacy_route_matches(&candidate, &anchor));
    candidate.pos_ecef.z = nextafter(1, INFINITY);
    assert(!legacy_route_matches(&candidate, &anchor));

    const double invalid[] = {NAN, INFINITY, -INFINITY};
    for (unsigned i = 0; i < sizeof(invalid) / sizeof(*invalid); ++i) {
        candidate = anchor;
        candidate.hdg = invalid[i];
        assert(!legacy_route_matches(&candidate, &anchor));
        assert(!legacy_route_matches(&anchor, &candidate));
        for (unsigned axis = 0; axis < 3; ++axis) {
            candidate = anchor;
            if (axis == 0) candidate.pos_ecef.x = invalid[i];
            if (axis == 1) candidate.pos_ecef.y = invalid[i];
            if (axis == 2) candidate.pos_ecef.z = invalid[i];
            assert(!legacy_route_matches(&candidate, &anchor));
            assert(!legacy_route_matches(&anchor, &candidate));
        }
    }
}

static void test_load_save_matrix(void) {
    const struct { double x, y; int matches; } positions[] = {
        {0, 0, 1}, {0.999, 0, 1}, {1, 0, 1}, {-1, 0, 1},
        {0, 1, 1}, {1.000001, 0, 0}, {0, -1.000001, 0},
        {0.8, 0.8, 0}, {28.252, 0, 0}, {NAN, 0, 0}, {INFINITY, 0, 0}
    };
    const struct { double value; int matches; } headings[] = {
        {0, 1}, {0.999, 1}, {1, 1}, {359, 1},
        {1.000001, 0}, {358.999, 0}, {180, 0}, {NAN, 0}, {INFINITY, 0}
    };
    for (unsigned p = 0; p < sizeof(positions) / sizeof(*positions); ++p) {
        for (unsigned h = 0; h < sizeof(headings) / sizeof(*headings); ++h) {
            int matches = positions[p].matches && headings[h].matches;
            list_t loaded = {0};
            writes = 0;
            cache_route_xy(positions[p].x, positions[p].y, headings[h].value, 1);
            route_load_legacy((geo_pos2_t){0, 0}, 0, &loaded);
            assert((loaded.head != NULL) == matches && writes == 0);
            if (matches) {
                assert(loaded.head->id == 1 && loaded.head->local);
                /* Recall copies the route; it must not shift its anchor. */
                assert(loaded.head->start.x == positions[p].x);
                assert(loaded.head->start.y == positions[p].y);
                assert(loaded.head->heading == headings[h].value);
            }
            list_free(&loaded);

            seg_t seg = {.start = {0, 0, 0}, .heading = 0, .id = 2};
            list_t saved = {.head = &seg};
            route_save_legacy(&saved);
            assert(writes == 1 && cache_count() == (matches ? 1u : 2u));
            route_load_legacy((geo_pos2_t){0, 0}, 0, &loaded);
            assert(loaded.head != NULL && loaded.head->id == 2);
            list_free(&loaded);
            table_free(&disk_cache);
        }
    }
}

static void test_nearest_and_replacement(void) {
    list_t loaded = {0};
    writes = 0;
    route_load_legacy((geo_pos2_t){0, 0}, 90.04, &loaded);
    assert(loaded.head == NULL && writes == 0);
    cache_route(3, 90.0, 2);
    cache_route(0.8, 90.0, 6);
    cache_route(0.4, 90.0, 1);
    cache_route(0.1, 110, 3);
    route_load_legacy((geo_pos2_t){0, 0}, 90.04, &loaded);
    assert(loaded.head != NULL && loaded.head->id == 1 && loaded.head->local);
    assert(loaded.head->next == NULL && writes == 0);
    list_free(&loaded);
    route_load_legacy((geo_pos2_t){100, 0}, 90.04, &loaded);
    assert(loaded.head == NULL);

    cache_route(100, 90, 4);
    seg_t saved_seg = {.start = {0, 0, 0}, .heading = 90.04, .id = 5};
    list_t saved = {.head = &saved_seg};
    route_save_legacy(&saved);
    assert(writes == 1);
    for (route_t *r = disk_cache.head; r != NULL; r = r->next) {
        assert(r->segs.head->id == 2 || r->segs.head->id == 3 ||
            r->segs.head->id == 4 || r->segs.head->id == 5);
    }
    assert(cache_count() == 4);
    route_load_legacy((geo_pos2_t){1, 0}, 90, &loaded);
    assert(loaded.head != NULL && loaded.head->id == 5);
    list_free(&loaded);
    table_free(&disk_cache);

    /* Exercise multiple segment cloning and order, not just the anchor. */
    seg_t tail = {.start = {50, 0, 0}, .heading = 90, .id = 7};
    saved_seg.next = &tail;
    route_save_legacy(&saved);
    route_load_legacy((geo_pos2_t){1, 0}, 90, &loaded);
    assert(loaded.head->id == 5 && loaded.head->local);
    assert(loaded.head->start.x == 0 && loaded.head->heading == 90.04);
    assert(loaded.head->next->id == 7 && loaded.head->next->local);
    assert(loaded.head->next->start.x == 50 && loaded.head->next->heading == 90);
    assert(loaded.head->next->next == NULL);
    list_free(&loaded);
    table_free(&disk_cache);
}

static void test_neighboring_stands(void) {
    /* BGGH 4A-cache / 4B-aircraft displacement in a local metre frame.
     * This harness does not test geodesy or disk serialization. */
    const geo_pos2_t stand_b = {16.357, 23.036};
    assert(fabs(hypot(stand_b.lat, stand_b.lon) - 28.252) < 0.001);
    cache_route(0, 110.8, 1);
    list_t loaded = {0};
    route_load_legacy(stand_b, 110.796066, &loaded);
    assert(loaded.head == NULL);

    seg_t seg = {.start = {stand_b.lat, stand_b.lon, 0},
        .heading = 110.796066, .id = 2};
    list_t saved = {.head = &seg};
    route_save_legacy(&saved);
    assert(cache_count() == 2);
    route_load_legacy(stand_b, 110.796066, &loaded);
    assert(loaded.head != NULL && loaded.head->id == 2);
    list_free(&loaded);
    route_load_legacy((geo_pos2_t){0, 0}, 110.8, &loaded);
    assert(loaded.head != NULL && loaded.head->id == 1);
    list_free(&loaded);

    /* Updating 4A must retain the saved 4B route, too. */
    seg.start = (vect3_t){0, 0, 0};
    seg.heading = 110.8;
    seg.id = 3;
    route_save_legacy(&saved);
    assert(cache_count() == 2);
    route_load_legacy((geo_pos2_t){0, 0}, 110.8, &loaded);
    assert(loaded.head != NULL && loaded.head->id == 3);
    list_free(&loaded);
    route_load_legacy(stand_b, 110.796066, &loaded);
    assert(loaded.head != NULL && loaded.head->id == 2);
    list_free(&loaded);
    table_free(&disk_cache);
}

int main(void) {
    test_boundaries();
    test_load_save_matrix();
    test_nearest_and_replacement();
    test_neighboring_stands();
    puts("Legacy route 1m/1deg boundaries, 99 load/save cases and neighboring stands passed.");
    return 0;
}

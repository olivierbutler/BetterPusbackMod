/* CDDL-1.0; pinned libacfutils differential oracle, no XPLM. */
#include <acfutils/airportdb.h>
#include <acfutils/crc64.h>
#include <acfutils/log.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void logger(const char *msg) { fputs(msg, stderr); }
uint32_t b1_gate_hash(const char *, const char *, double, double, double);

static void dump(airport_t *a)
{
    printf("A\t%s\t%s\t%a\t%a\t%a\n", a->ident, a->icao,
        a->refpt.lat, a->refpt.lon, a->refpt.elev);
    for (const ramp_start_t *r = avl_first(&a->ramp_starts); r;
        r = AVL_NEXT(&a->ramp_starts, r)) {
        printf("R\t%s\t%a\t%a\t%a\t%08x\n", r->name, r->pos.lat, r->pos.lon, r->hdgt,
            (unsigned)b1_gate_hash(a->icao[0] ? a->icao : a->ident, r->name,
                r->pos.lat, r->pos.lon, r->hdgt));
    }
}

int main(int argc, char **argv)
{
    if (argc < 3) return 2;
    airportdb_t db = {0};
    log_init(logger, "B1 oracle");
    crc64_init();
    airportdb_create(&db, argv[1], argv[2]);
    if (!adb_recreate_cache(&db, 0)) return 1;
    // Inventory: load one raw tile from disk after unloading everything.
    // Query: load the actual 3x3 neighbourhood instead, preserving order.
    char mode;
    double lat, lon;
    while (scanf(" %c %lf %lf", &mode, &lat, &lon) == 3) {
        adb_unload_distant_airport_tiles(&db, NULL_GEO_POS2);
        if (mode == 'T') {
            (void)adb_airport_lookup(&db, "", GEO_POS2(lat, lon));
            for (airport_t *a = avl_first(&db.apt_dat); a; a = AVL_NEXT(&db.apt_dat, a)) {
                printf("T\t%d\t%d\n", (int)lat, (int)lon);
                dump(a);
            }
        } else if (mode == 'Q') {
            printf("Q\t%a\t%a\n", lat, lon);
            adb_load_nearest_airport_tiles(&db, GEO_POS2(lat, lon));
            list_t *list = adb_find_nearest_airports(&db, GEO_POS2(lat, lon));
            for (airport_t *a = list_head(list); a; a = list_next(list, a)) dump(a);
            adb_free_nearest_airport_list(list);
        } else return 2;
    }
    airportdb_destroy(&db);
    log_fini();
    return 0;
}

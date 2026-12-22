/* CDDL-1.0; see the project's LICENSE. */
#ifndef BP_AIRPORT_CATALOG_H
#define BP_AIRPORT_CATALOG_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct bp_airport_catalog bp_airport_catalog_t;

typedef struct {
    char ident[8], icao[8];
    double lat, lon, elev_ft;
    uint32_t first_ramp, ramp_count;
    int16_t source_tile_lat, source_tile_lon;
} bp_airport_view_t;

typedef struct {
    char name[32];
    double lat, lon, heading;
} bp_ramp_view_t;

typedef void (*bp_airport_visitor_t)(const bp_airport_view_t *, void *);

int bp_airport_catalog_visit_near(const bp_airport_catalog_t *catalog,
    double lat, double lon, bp_airport_visitor_t visitor, void *user);
int bp_airport_catalog_get_ramp(const bp_airport_catalog_t *catalog,
    uint32_t index, bp_ramp_view_t *out);
void bp_airport_catalog_destroy(bp_airport_catalog_t *catalog);

#ifdef __cplusplus
}
#endif

#endif

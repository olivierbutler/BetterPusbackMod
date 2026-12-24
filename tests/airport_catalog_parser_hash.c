/* CDDL-1.0; wrapper around the unmodified production gate hash, extracted
 * into a temporary include by the standalone differential runner. */
#include "gate_route_cache.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "airport_catalog_parser_hash.inc"

uint32_t b1_gate_hash(const char *airport, const char *name,
    double lat, double lon, double heading)
{
    gate_route_context_t ctx = {0};
    snprintf(ctx.airport, sizeof(ctx.airport), "%s", airport);
    snprintf(ctx.ramp, sizeof(ctx.ramp), "%s", name);
    ctx.anchor_geo = GEO_POS2(lat, lon);
    ctx.anchor_hdg = heading;
    return gate_identity_hash(&ctx);
}

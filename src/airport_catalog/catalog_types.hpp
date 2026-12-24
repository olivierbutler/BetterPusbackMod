/* CDDL-1.0; see the project's COPYING. */
#ifndef BP_AIRPORT_CATALOG_TYPES_HPP
#define BP_AIRPORT_CATALOG_TYPES_HPP

#include "../airport_catalog.h"
#include <cstdio>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace bpapt {

struct End {
    std::string id;
    double lat = 0, lon = 0, elev_ft = 0, displ = 0, blast = 0;
    double gpa = 0, tch = 50;
};

struct Runway {
    End ends[2];
    double width = 0;
    int surface = 0;
};

struct Ramp {
    std::string name;
    double lat = 0, lon = 0, heading = 0;
};

struct Airport {
    std::string ident, icao;
    double lat = 0, lon = 0, elev_ft = 0;
    std::vector<Runway> runways;
    std::vector<Ramp> ramps;
};

typedef std::map<std::string, Airport> Airports;

struct Override {
    bool has_gpa = false, has_tch = false, has_elev = false;
    double gpa = 0, tch = 0, elev_ft = 0;
};

struct CifpFacts {
    bool has_approach = false;
    std::map<std::string, Override> overrides;
};

typedef std::map<std::string, CifpFacts> Facts;

struct QueryImage {
    std::vector<bp_airport_view_t> airports;
    std::vector<bp_ramp_view_t> ramps;
};

// Each parser reads the supplied file completely; caller owns the handle
// and verifies source identity/metadata before and after the read.
bool parse_apt(FILE *file, Airports &airports, std::string &error);
bool parse_cifp(FILE *file, CifpFacts &facts, std::string &error);
bool project_catalog(const Airports &airports, const Facts &facts,
    QueryImage &image, std::string &error);

} // namespace bpapt
#endif

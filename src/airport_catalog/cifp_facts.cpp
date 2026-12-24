/*
 * This file and its contents are supplied under the Common Development
 * and Distribution License (CDDL), version 1.0. Use only in accordance
 * with that license; the complete license accompanies this source in COPYING.
 * Portions derived from libacfutils, Copyright 2023 Saso Kiselkov.
 */
#include "parser_private.hpp"
#include <tuple>

namespace bpapt {
using namespace parser;

bool parse_cifp(FILE *file, CifpFacts &facts, std::string &error) {
    error.clear();
    Numeric num;
    if (!file || !num.valid()) { error = "CIFP parser initialization failed"; return false; }
    Reader reader(file);
    CifpFacts pending;
    std::string line;
    int result;
    while ((result = reader.next(line, error)) > 0) {
        if (prefix(line, "APPCH:")) {
            pending.has_approach = true;
            const auto f = split(line.substr(6), ',', false);
            if (f.size() < 29) {
                warning(error, reader.number, "short APPCH record");
                continue;
            }
            if (!prefix(f[4], "RW")) continue;
            float gpa;
            if (!num.floating(f[28], gpa) || gpa >= 0 || gpa < -1000) continue;
            if (!std::isfinite(gpa)) {
                warning(error, reader.number, "nonfinite APPCH GPA");
                continue;
            }
            const std::string id = runway_id(f[4].substr(2));
            if (!valid_runway_id(id)) continue;
            gpa /= -100.0;
            Override &o = pending.overrides[id];
            o.has_gpa = true;
            o.gpa = gpa;
        } else if (prefix(line, "RWY:")) {
            auto f = split(line.substr(4), ',', false);
            if (f.size() != 8) {
                if (f.size() < 8) warning(error, reader.number, "short RWY record");
                continue;
            }
            for (auto &s : f) trim(s);
            if (!prefix(f[0], "RW")) continue;
            const std::string id = runway_id(f[0].substr(2));
            if (!valid_runway_id(id)) continue;
            int elev, tch;
            if (num.integer(f[3], elev) && valid_elev(elev)) {
                Override &o = pending.overrides[id];
                o.has_elev = true;
                o.elev_ft = elev;
            }
            if (num.integer(f[7], tch) && tch > 0 && tch < 200) {
                Override &o = pending.overrides[id];
                o.has_tch = true;
                o.tch = tch;
            }
        }
    }
    if (result < 0) return false;
    facts = std::move(pending);
    return true;
}

namespace {
// Facts for distinct runway IDs commute: the legacy lookup always picks
// the same first matching end, and the three override fields are independent.
bool eligible(const Airport &a, const CifpFacts &facts, Numeric &num, bool &invalid) {
    if (!facts.has_approach) return false;
    std::vector<Runway> rwys = a.runways;
    std::sort(rwys.begin(), rwys.end(), [](const Runway &x, const Runway &y) {
        return pair_id(x) < pair_id(y);
    });
    for (const auto &entry : facts.overrides) {
        bool found = false;
        for (auto &r : rwys) {
            for (End &e : r.ends) {
                if (e.id != entry.first) continue;
                const Override &o = entry.second;
                if (o.has_gpa) e.gpa = o.gpa;
                if (o.has_tch) e.tch = o.tch;
                if (o.has_elev) e.elev_ft = o.elev_ft;
                found = true;
                break;
            }
            if (found) break;
        }
    }
    bool survives = false;
    for (auto &r : rwys) {
        r.width = num.quantize(r.width, 2);
        for (auto &e : r.ends) {
            // Legacy writer asserts non-NaN elevation, GPA and TCH.
            if (!std::isfinite(e.elev_ft) || !std::isfinite(e.gpa) || !std::isfinite(e.tch)) {
                invalid = true;
                return false;
            }
            e.id = runway_id(e.id);
            e.lat = num.quantize(e.lat, 6);
            e.lon = num.quantize(e.lon, 6);
            e.displ = num.quantize(e.displ, 1);
            e.blast = num.quantize(e.blast, 1);
            e.gpa = num.quantize(e.gpa, 2);
            e.tch = num.quantize(e.tch, 0);
            e.elev_ft = num.quantize(e.elev_ft, 0);
        }
        if (valid_pair(r)) survives = true;
    }
    return survives;
}

std::string reload_name(std::string name) {
    // Whitespace at the end of the entire serialized row is stripped, then
    // only literal spaces are token delimiters. Leading tabs inside a name
    // are not stripped by the legacy row reader.
    while (!name.empty() && space(name.back())) name.pop_back();
    std::string result;
    for (const auto &s : split(name, ' ', true)) {
        if (!result.empty()) result += ' ';
        result += s;
    }
    return result.substr(0, 31);
}

template<size_t N> void copy(char (&dest)[N], const std::string &s) {
    std::memcpy(dest, s.data(), std::min(N - 1, s.size()));
}

struct TileAirport {
    const Airport *airport;
    int lat, lon;
};
} // namespace

bool project_catalog(const Airports &airports, const Facts &facts,
    QueryImage &image, std::string &error) {
    error.clear();
    Numeric num;
    if (!num.valid()) { error = "catalog projection initialization failed"; return false; }
    if (airports.size() > max_airports) { error = "airport budget exceeded"; return false; }
    std::vector<TileAirport> order;
    QueryImage pending;
    for (const auto &entry : airports) {
        const Airport &a = entry.second;
        const auto f = facts.find(entry.first);
        if (f == facts.end() || !f->second.has_approach) continue;
        if (!valid_lat(a.lat) || !valid_lon(a.lon) || !valid_elev(a.elev_ft) ||
            a.ident.empty() || a.ident.size() > 7 || a.icao.size() > 7 || a.ident != entry.first) {
            error = "invalid pre-CIFP airport: " + entry.first;
            return false;
        }
        bool invalid = false;
        if (eligible(a, f->second, num, invalid))
            order.push_back({&a, int(std::floor(a.lat)), int(std::floor(a.lon))});
        if (invalid) { error = "nonfinite runway cache field: " + a.ident; return false; }
    }
    std::sort(order.begin(), order.end(), [](const TileAirport &a, const TileAirport &b) {
        return std::tie(a.lat, a.lon, a.airport->ident) < std::tie(b.lat, b.lon, b.airport->ident);
    });
    pending.airports.reserve(order.size());
    for (const auto &item : order) {
        const Airport &a = *item.airport;
        bp_airport_view_t view = {};
        copy(view.ident, a.ident);
        copy(view.icao, a.icao);
        view.lat = num.quantize(a.lat, 6);
        view.lon = num.quantize(a.lon, 6);
        view.elev_ft = num.quantize(a.elev_ft, 0);
        view.source_tile_lat = static_cast<int16_t>(item.lat);
        view.source_tile_lon = static_cast<int16_t>(item.lon);
        view.first_ramp = static_cast<uint32_t>(pending.ramps.size());
        std::vector<const Ramp *> sorted;
        if (a.ramps.size() > max_ramps - pending.ramps.size()) {
            error = "query ramp budget exceeded"; return false;
        }
        sorted.reserve(a.ramps.size());
        for (const auto &r : a.ramps) sorted.push_back(&r);
        std::sort(sorted.begin(), sorted.end(), [](const Ramp *x, const Ramp *y) { return x->name < y->name; });
        std::map<std::string, bp_ramp_view_t> reread;
        for (const Ramp *r : sorted) {
            std::string name = reload_name(r->name);
            if (name.empty() || reread.count(name)) continue;
            bp_ramp_view_t ramp = {};
            copy(ramp.name, name);
            ramp.lat = num.quantize(r->lat, 6);
            ramp.lon = num.quantize(r->lon, 6);
            ramp.heading = static_cast<float>(heading(num.quantize(r->heading, 2)));
            if (!valid_lat(ramp.lat) || !valid_lon(ramp.lon) || !valid_heading(ramp.heading)) continue;
            reread.emplace(std::move(name), ramp);
        }
        view.ramp_count = static_cast<uint32_t>(reread.size());
        for (const auto &r : reread) pending.ramps.push_back(r.second);
        pending.airports.push_back(view);
    }
    image = std::move(pending);
    return true;
}

} // namespace bpapt

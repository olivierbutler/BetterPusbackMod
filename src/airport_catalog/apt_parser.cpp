/*
 * This file and its contents are supplied under the Common Development
 * and Distribution License (CDDL), version 1.0. Use only in accordance
 * with that license; the complete license accompanies this source in COPYING.
 * Portions derived from libacfutils, Copyright 2023 Saso Kiselkov.
 */
#include "parser_private.hpp"

namespace bpapt {
namespace {
using namespace parser;

struct Block {
    Airport airport;
    std::map<std::string, Ramp> ramps;
    bool active = false, loaded = false;
    Fpp fpp;

    void start(const std::vector<std::string> &fields, Numeric &num,
        const Airports &prior, const Airports &pending) {
        *this = Block();
        if (fields.size() < 5 || fields[0] != "1") return;
        airport.elev_ft = num.real(fields[1]);
        if (!valid_elev(airport.elev_ft)) return;
        airport.ident = fields[4].substr(0, 7);
        for (char &c : airport.ident) if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
        if (prior.count(airport.ident) || pending.count(airport.ident)) return;
        airport.icao = airport.ident;
        airport.lat = airport.lon = std::numeric_limits<double>::quiet_NaN();
        active = true;
    }

    bool finish(Airports &pending, size_t &ramp_count, size_t &runway_count,
        std::string &error) {
        if (active && !airport.runways.empty()) {
            if (!valid_lat(airport.lat) || !valid_lon(airport.lon)) {
                error = "unresolved airport reference point: " + airport.ident;
                return false;
            }
            if (ramps.size() > max_ramps - ramp_count) {
                error = "APT ramp budget exceeded";
                return false;
            }
            ramp_count += ramps.size();
            if (airport.runways.size() > max_runways - runway_count) {
                error = "APT runway budget exceeded";
                return false;
            }
            runway_count += airport.runways.size();
            airport.ramps.reserve(ramps.size());
            for (auto &r : ramps) airport.ramps.push_back(std::move(r.second));
            const std::string ident = airport.ident;
            pending.emplace(ident, std::move(airport));
        }
        *this = Block();
        return true;
    }
};

void metadata(Block &b, const std::vector<std::string> &f, Numeric &num) {
    if (f.size() < 3) return;
    if (f[1] == "icao_code" && valid_icao(f[2])) b.airport.icao = f[2];
    else if (f[1] == "datum_lat") {
        double x = num.real(f[2]);
        if (valid_lat(x)) b.airport.lat = x;
        else b.active = false; // Legacy discards the entire current airport.
    } else if (f[1] == "datum_lon") {
        double x = num.real(f[2]);
        if (valid_lon(x)) b.airport.lon = x;
    }
}

bool runway(Block &b, const std::vector<std::string> &f, Numeric &num,
    size_t runway_count, std::string &error) {
    if (f.size() < 22) return true;
    Runway r;
    r.width = num.real(f[1]);
    r.surface = num.integer(f[2]);
    if (!hard_surface(r.surface)) return true;
    for (int i = 0; i < 2; ++i) {
        const size_t k = 8 + 9 * i;
        End &e = r.ends[i];
        e.id = runway_id(f[k]);
        e.lat = num.real(f[k + 1]);
        e.lon = num.real(f[k + 2]);
        e.elev_ft = b.airport.elev_ft;
        e.displ = num.real(f[k + 3]);
        e.blast = num.real(f[k + 4]);
    }
    if (f.size() >= 28 && prefix(f[22], "GPA1:") && prefix(f[23], "GPA2:") &&
        prefix(f[24], "TCH1:") && prefix(f[25], "TCH2:") &&
        prefix(f[26], "TELEV1:") && prefix(f[27], "TELEV2:")) {
        for (int i = 0; i < 2; ++i) {
            r.ends[i].gpa = num.real(f[22 + i].substr(5));
            r.ends[i].tch = num.real(f[24 + i].substr(5));
            r.ends[i].elev_ft = num.real(f[26 + i].substr(7));
        }
    }
    if (!valid_pair(r)) return true;
    auto &rwys = b.airport.runways;
    const std::string key = pair_id(r), reverse = r.ends[1].id + r.ends[0].id;
    for (const Runway &old : rwys) {
        if (pair_id(old) == key || pair_id(old) == reverse) return true;
    }
    if (rwys.size() >= max_runways - runway_count) {
        error = "APT runway budget exceeded";
        return false;
    }
    if (!std::isfinite(r.width) || !std::isfinite(r.ends[0].displ) ||
        !std::isfinite(r.ends[1].displ) || !std::isfinite(r.ends[0].blast) ||
        !std::isfinite(r.ends[1].blast)) {
        error = "nonfinite runway geometry: " + b.airport.ident;
        return false;
    }
    auto where = std::lower_bound(rwys.begin(), rwys.end(), key,
        [](const Runway &a, const std::string &id) { return pair_id(a) < id; });
    rwys.insert(where, std::move(r));
    if (!b.loaded && (std::isnan(b.airport.lat) || std::isnan(b.airport.lon))) {
        const Runway &first = rwys.front();
        if (std::fabs(first.ends[0].lon - first.ends[1].lon) >= 90) {
            error = "unsupported auto-reference across longitude discontinuity: " + b.airport.ident;
            return false;
        }
        b.airport.lat = (first.ends[0].lat + first.ends[1].lat) / 2;
        b.airport.lon = (first.ends[0].lon + first.ends[1].lon) / 2;
    }
    return true;
}

bool ramp(Block &b, const std::vector<std::string> &f, Numeric &num,
    size_t ramp_count, std::string &error) {
    if (f.size() < 7) return true;
    Ramp r;
    for (size_t i = 6; i < f.size() && r.name.size() < 31; ++i) {
        if (i != 6) r.name += ' ';
        r.name.append(f[i], 0, 31 - r.name.size());
    }
    if (b.ramps.count(r.name)) return true;
    r.lat = num.real(f[1]);
    r.lon = num.real(f[2]);
    // ramp_start_t::hdgt is float in the oracle, including before writing.
    r.heading = static_cast<float>(heading(num.real(f[3])));
    if (!valid_lat(r.lat) || !valid_lon(r.lon) || !valid_heading(r.heading)) return true;
    if (b.ramps.size() >= max_ramps - ramp_count) {
        error = "APT ramp budget exceeded";
        return false;
    }
    const std::string key = r.name;
    b.ramps.emplace(key, std::move(r));
    return true;
}

struct RwyGeometry {
    Vec2 threshold[2];
    double heading[2], length;
    explicit RwyGeometry(const Runway &r, const Fpp &fpp) {
        Vec2 p = fpp.project(r.ends[0].lat, r.ends[0].lon);
        Vec2 q = fpp.project(r.ends[1].lat, r.ends[1].lon);
        Vec2 dir = sub(q, p);
        heading[0] = dir_heading(dir);
        heading[1] = dir_heading(neg(dir));
        threshold[0] = add(p, set_abs(dir, r.ends[0].displ));
        threshold[1] = add(q, set_abs(neg(dir), r.ends[1].displ));
        length = norm(sub(threshold[1], threshold[0]));
    }
    double along(int end, Vec2 p) const {
        return dot(sub(p, threshold[end]), unit(sub(threshold[!end], threshold[end])));
    }
    double fuzzy(int end, Vec2 p, double hdg, int type, double width) const {
        Vec2 d = sub(p, threshold[end]);
        Vec2 u = unit(sub(threshold[!end], threshold[end]));
        double lateral = dot(d, {u.y, -u.x}), longitudinal = dot(d, u);
        if (std::fabs(lateral) > 2 * width || longitudinal < 0 || longitudinal > length ||
            std::fabs(relative_heading(heading[end], hdg)) > 5 ||
            (lateral > 0 && type == 2) || (lateral < 0 && type == 3)) return 1e10;
        return lateral;
    }
};

void vgsi(Block &b, const std::vector<std::string> &f, Numeric &num) {
    // Even an unusable lighting row freezes the projection when a refpt exists.
    if (!b.loaded) {
        if (std::isnan(b.airport.lat) || std::isnan(b.airport.lon)) return;
        b.loaded = true;
        b.fpp.init(b.airport.lat, b.airport.lon);
    }
    if (f.size() < 7) return;
    int type = num.integer(f[3]);
    double hdg = num.real(f[4]), gpa = num.real(f[5]);
    if (type < 1 || type > 5 || type == 4 || !valid_heading(hdg) || !(gpa > 0 && gpa <= 10)) return;
    Vec2 p = b.fpp.project(num.real(f[1]), num.real(f[2]));
    auto &rwys = b.airport.runways;
    std::vector<RwyGeometry> geom;
    geom.reserve(rwys.size());
    for (const auto &r : rwys) geom.emplace_back(r, b.fpp);
    size_t index = rwys.size();
    int end = 0;
    for (size_t i = 0; i < rwys.size(); ++i) {
        if (rwys[i].ends[0].id == f[6]) { index = i; end = 0; break; }
        if (rwys[i].ends[1].id == f[6]) { index = i; end = 1; break; }
    }
    if (index != rwys.size()) {
        double d = geom[index].along(end, p);
        if (d < 0 || d > geom[index].length ||
            std::fabs(relative_heading(hdg, geom[index].heading[end])) > 5) index = rwys.size();
    }
    if (index == rwys.size()) {
        double best = 100000;
        for (size_t i = 0; i < rwys.size(); ++i) {
            double d = geom[i].fuzzy(0, p, hdg, type, rwys[i].width);
            if (d < best) { best = d; index = i; end = 0; }
            else if ((d = geom[i].fuzzy(1, p, hdg, type, rwys[i].width)) < best) {
                best = d; index = i; end = 1;
            }
        }
    }
    if (index == rwys.size()) return;
    double tch = 3.2808398950131 * (std::sin(rad(gpa)) * geom[index].along(end, p));
    if (tch > 0 && tch < 200) {
        rwys[index].ends[end].gpa = gpa;
        rwys[index].ends[end].tch = tch;
    }
}
} // namespace

bool parse_apt(FILE *file, Airports &airports, std::string &error) {
    error.clear();
    Numeric num;
    if (!file || !num.valid()) { error = "APT parser initialization failed"; return false; }
    if (airports.size() > max_airports) { error = "APT airport budget exceeded"; return false; }
    Reader reader(file);
    Airports pending;
    Block block;
    size_t ramp_count = 0, runway_count = 0;
    for (const auto &a : airports) {
        if (a.second.ramps.size() > max_ramps - ramp_count) {
            error = "APT ramp budget exceeded"; return false;
        }
        ramp_count += a.second.ramps.size();
        if (a.second.runways.size() > max_runways - runway_count) {
            error = "APT runway budget exceeded"; return false;
        }
        runway_count += a.second.runways.size();
    }
    std::string line;
    int result;
    while ((result = reader.next(line, error)) > 0) {
        trim(line);
        int code;
        if (reader.number == 2 || !num.integer(line, code)) continue;
        if (code == 1 || code == 16 || code == 17) {
            if (!block.finish(pending, ramp_count, runway_count, error)) return false;
            if (airports.size() + pending.size() > max_airports) {
                error = "APT airport budget exceeded"; return false;
            }
            if (code == 1) block.start(split(line, ' ', true), num, airports, pending);
            continue;
        }
        if (!block.active) continue;
        if (code != 100 && code != 1300 && code != 1302 && code != 21) continue;
        const auto f = split(line, ' ', true);
        if ((code == 100 || code == 21) && f[0] != std::to_string(code)) {
            warning(error, reader.number, "malformed APT row code");
            continue;
        }
        if (code == 100) { if (!runway(block, f, num, runway_count, error)) return false; }
        else if (code == 1300) {
            if (!ramp(block, f, num, ramp_count, error)) return false;
        } else if (code == 1302) metadata(block, f, num);
        else vgsi(block, f, num);
    }
    if (result < 0 || !block.finish(pending, ramp_count, runway_count, error)) return false;
    if (airports.size() + pending.size() > max_airports) { error = "APT airport budget exceeded"; return false; }
    airports.insert(std::make_move_iterator(pending.begin()), std::make_move_iterator(pending.end()));
    return true;
}

} // namespace bpapt

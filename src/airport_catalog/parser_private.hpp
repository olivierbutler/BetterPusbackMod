/*
 * This file and its contents are supplied under the Common Development
 * and Distribution License (CDDL), version 1.0. Use only in accordance
 * with that license; the complete license accompanies this source in COPYING.
 * Portions derived from libacfutils, Copyright 2023 Saso Kiselkov.
 * Provenance: see the per-function table in the parser test notes.
 */
#ifndef BP_AIRPORT_CATALOG_PARSER_PRIVATE_HPP
#define BP_AIRPORT_CATALOG_PARSER_PRIVATE_HPP

#include "catalog_types.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <iterator>
#include <limits>
#include <locale>
#include <locale.h>
#include <sstream>
#include <utility>

namespace bpapt { namespace parser {

constexpr size_t max_line = 1024 * 1024;
constexpr size_t max_airports = 100000;
constexpr size_t max_ramps = 2000000;
constexpr size_t max_runways = 1000000;

// Buffered FILE reader, independently adapted from the DATGEN reader pattern.
// No getline allocation before enforcing the record limit. Caller owns FILE.
class Reader {
    FILE *file;
    char bytes[16384];
    size_t pos = 0, end = 0;
public:
    size_t number = 0;
    explicit Reader(FILE *f) : file(f) {}
    // 1 = row, 0 = EOF, -1 = error. Keep newline for CIFP CSV semantics.
    int next(std::string &line, std::string &error) {
        line.clear();
        for (;;) {
            if (pos == end) {
                end = std::fread(bytes, 1, sizeof(bytes), file);
                pos = 0;
                if (std::ferror(file)) {
                    error = "source read failed at line " + std::to_string(number + 1);
                    return -1;
                }
                if (!end) {
                    if (line.empty()) return 0;
                    ++number;
                    return 1;
                }
            }
            const char *start = bytes + pos;
            const char *newline = static_cast<const char *>(
                std::memchr(start, '\n', end - pos));
            const size_t count = newline ? size_t(newline - start) + 1 : end - pos;
            if (count > max_line - line.size() || std::memchr(start, 0, count)) {
                error = "overlong or NUL-containing source line " + std::to_string(number + 1);
                return -1;
            }
            line.append(start, count);
            pos += count;
            if (newline) { ++number; return 1; }
        }
    }
};

inline bool space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f';
}
inline bool digit(char c) { return c >= '0' && c <= '9'; }
inline void trim(std::string &s) {
    size_t a = 0, b = s.size();
    while (a < b && space(s[a])) ++a;
    while (b > a && space(s[b - 1])) --b;
    s = s.substr(a, b - a);
}
inline bool prefix(const std::string &s, const char *p) {
    return s.compare(0, std::strlen(p), p) == 0;
}
inline std::vector<std::string> split(const std::string &s, char delim, bool skip_empty) {
    std::vector<std::string> result;
    size_t a = 0;
    for (;;) {
        size_t b = s.find(delim, a);
        if (b == std::string::npos) b = s.size();
        if (!skip_empty || b != a) result.emplace_back(s, a, b - a);
        if (b == s.size()) break;
        a = b + 1;
    }
    return result;
}

// Match atof/sscanf numeric-prefix semantics, without changing process or
// thread locale. Decimal serialization uses the classic stream locale.
class Numeric {
#ifdef _WIN32
    _locale_t loc = _create_locale(LC_ALL, "C");
#else
    locale_t loc = newlocale(LC_ALL_MASK, "C", nullptr);
#endif
    std::ostringstream stream;
public:
    Numeric() {
        stream.exceptions(std::ios::failbit | std::ios::badbit);
        stream.imbue(std::locale::classic());
        stream << std::fixed;
    }
    Numeric(const Numeric &) = delete;
    Numeric &operator=(const Numeric &) = delete;
    ~Numeric() {
        if (loc) {
#ifdef _WIN32
            _free_locale(loc);
#else
            freelocale(loc);
#endif
        }
    }
    bool valid() const { return loc != nullptr; }
    double real(const std::string &s) const {
#ifdef _WIN32
        return _strtod_l(s.c_str(), nullptr, loc);
#else
        return strtod_l(s.c_str(), nullptr, loc);
#endif
    }
    bool floating(const std::string &s, float &out) const {
#ifdef _WIN32
        // The MSVCRT toolchain has _sscanf_l but not _strtof_l.
        return _sscanf_l(s.c_str(), "%f", loc, &out) == 1;
#else
        char *end;
        out = strtof_l(s.c_str(), &end, loc);
        return end != s.c_str();
#endif
    }
    bool integer(const std::string &s, int &out) const {
        size_t i = 0;
        while (i < s.size() && space(s[i])) ++i;
        const bool negative = i < s.size() && s[i] == '-';
        if (i < s.size() && (s[i] == '+' || s[i] == '-')) ++i;
        if (i == s.size() || !digit(s[i])) return false;
        int64_t value = 0;
        while (i < s.size() && digit(s[i])) {
            value = value * 10 + (s[i++] - '0');
            if (value > int64_t(std::numeric_limits<int>::max()) + negative) return false;
        }
        out = static_cast<int>(negative ? -value : value);
        return true;
    }
    int integer(const std::string &s) const { int value = 0; integer(s, value); return value; }
    double quantize(double x, int decimals) {
        stream.str("");
        stream.clear();
        stream << std::setprecision(decimals) << x;
        return real(stream.str());
    }
};

inline bool valid_lat(double x) { return std::fabs(x) <= 90; }
inline bool valid_lon(double x) { return std::fabs(x) <= 180; }
inline bool valid_elev(double x) { return x >= -2000 && x <= 30000; }
inline bool valid_heading(double x) { return x >= 0 && x <= 360; }
inline double heading(double x) {
    x = std::fmod(x, 360);
    if (x < 0) x += 360;
    return x == 0 ? 0.0 : x;
}
inline double relative_heading(double a, double b) {
    if (a > b) return a > b + 180 ? 360 - a + b : -(a - b);
    return b > a + 180 ? -(360 - b + a) : b - a;
}
inline std::string runway_id(const std::string &s) {
    std::string id = s.substr(0, 3);
    if (!id.empty() && id.back() == 'T') id.pop_back();
    if (!id.empty() && id[0] >= '1' && id[0] <= '9' &&
        (id.size() == 1 || (id.size() == 2 && !digit(id[1])))) id.insert(0, "0");
    return id;
}
inline bool valid_runway_id(const std::string &id) {
    if (id.size() < 2 || id.size() > 3 || !digit(id[0]) || !digit(id[1])) return false;
    int n = (id[0] - '0') * 10 + id[1] - '0';
    return n >= 1 && n <= 36 && (id.size() == 2 ||
        id[2] == 'R' || id[2] == 'L' || id[2] == 'C' || id[2] == 'T');
}
inline bool valid_icao(const std::string &s) {
    if (s.size() != 4 || std::strchr("IJQX", s[0])) return false;
    for (char c : s) if (!(c >= 'A' && c <= 'Z') && !digit(c)) return false;
    return true;
}
inline bool hard_surface(int n) { return n != 3 && n != 4 && n != 5 && n != 12 && n != 13 && n != 14; }
inline std::string pair_id(const Runway &r) { return r.ends[0].id + r.ends[1].id; }
inline bool valid_end(const End &e) {
    return valid_runway_id(e.id) && valid_lat(e.lat) && valid_lon(e.lon) &&
        (std::isnan(e.elev_ft) || valid_elev(e.elev_ft)) && e.displ >= 0 && e.blast >= 0 &&
        e.gpa >= 0 && e.gpa < 10 && e.tch >= 0 && e.tch < 200;
}

// Pinned libacfutils WGS84 and orthographic FPP, with original arithmetic
// ordering (not haversine, local tangent approximation or hypot).
constexpr double pi = 3.14159265358979323846264338327950288;
constexpr double ecc2 = 0.00669437999019741354;
inline double rad(double d) { return d * (pi / 180.0); }
inline double deg(double r) { return r * (180.0 / pi); }
inline double sq(double x) { return x * x; }
struct Vec3 { double x, y, z; };
struct Vec2 { double x, y; };
inline Vec3 ecef(double lat, double lon, double elev_m) {
    double a = rad(lat), b = rad(lon), s = std::sin(a), c = std::cos(a);
    double rc = 6378137.0 / std::sqrt(1 - ecc2 * sq(s));
    return {(rc + elev_m) * c * std::cos(b), (rc + elev_m) * c * std::sin(b),
        (rc * (1 - ecc2) + elev_m) * s};
}
inline bool valid_pair(const Runway &r) {
    if (!hard_surface(r.surface) || !valid_end(r.ends[0]) || !valid_end(r.ends[1])) return false;
    const End &a = r.ends[0], &b = r.ends[1];
    Vec3 p = ecef(a.lat, a.lon, a.elev_ft * 0.3048), q = ecef(b.lat, b.lon, b.elev_ft * 0.3048);
    return !(std::sqrt(sq(p.x - q.x) + sq(p.y - q.y) + sq(p.z - q.z)) < 10);
}
inline Vec2 sub(Vec2 a, Vec2 b) { return {a.x - b.x, a.y - b.y}; }
inline Vec2 add(Vec2 a, Vec2 b) { return {a.x + b.x, a.y + b.y}; }
inline Vec2 neg(Vec2 a) { return {-a.x, -a.y}; }
inline double norm(Vec2 a) { return std::sqrt(sq(a.x) + sq(a.y)); }
inline Vec2 unit(Vec2 a) { double n = norm(a); return {a.x / n, a.y / n}; }
inline Vec2 set_abs(Vec2 a, double n) {
    double old = norm(a);
    if (old == 0) return {0, 0};
    double scale = n / old;
    return {a.x * scale, a.y * scale};
}
inline double dot(Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; }
inline double dir_heading(Vec2 a) {
    double angle = deg(std::asin(a.x / norm(a)));
    return heading(a.y < 0 ? 180 - angle : a.x < 0 ? 360 + angle : angle);
}

struct Fpp {
    double matrix[3][3] = {};
    void init(double lat, double lon) {
        double a = rad(lat), s = std::sin(a);
        double rc = 6378137.0 / std::sqrt(1 - ecc2 * sq(s));
        double p = (rc + 0.0) * std::cos(a), z = (rc * (1 - ecc2) + 0.0) * s;
        double alpha = rad(deg(std::asin(z / std::sqrt(sq(p) + sq(z)))));
        double bravo = rad(-lon);
        double sa = std::sin(alpha), ca = std::cos(alpha);
        double sb = std::sin(bravo), cb = std::cos(bravo);
        const double ra[3][3] = {{ca, 0, sa}, {0, 1, 0}, {-sa, 0, ca}};
        const double rb[3][3] = {{cb, -sb, 0}, {sb, cb, 0}, {0, 0, 1}};
        for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j)
            for (int k = 0; k < 3; ++k) matrix[i][j] += ra[i][k] * rb[k][j];
    }
    Vec2 project(double lat, double lon) const {
        Vec3 v = ecef(lat, lon, 0);
        const double p[3] = {v.x, v.y, v.z};
        double q[3] = {};
        for (int i = 0; i < 3; ++i) for (int k = 0; k < 3; ++k) q[i] += matrix[i][k] * p[k];
        return {q[1] + 0.0 * q[2], 0.0 * q[1] + q[2]};
    }
};

// Success may carry a bounded warning (e.g. short APPCH still sets IFR).
inline void warning(std::string &error, size_t line, const char *reason) {
    if (error.empty()) error = "line " + std::to_string(line) + ": " + reason;
}

} } // namespace bpapt::parser
#endif

/* CDDL-1.0; see the project's COPYING.
 * Independent BPB disk format with framing and metadata validation.
 */
#ifndef BP_APT_CACHE_CODEC_HPP
#define BP_APT_CACHE_CODEC_HPP

#include "cache_files.hpp"
#include "input_plan.hpp"
#include "parser_private.hpp"
#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>
#include <tuple>

namespace bpapt {
namespace cache_detail {

constexpr uint32_t schema_version = 1, parser_policy = 1;
constexpr uint32_t protocol_version = 1;
// Reserved canonical IEEE-754 binary64 token for a pre-CIFP unset threshold
// elevation. No other floating field admits NaN and no infinity is allowed.
constexpr uint64_t unset_threshold_elevation = 0x7ff8000000000000ULL;

struct InvalidCache : std::runtime_error {
    explicit InvalidCache(const char *s) : std::runtime_error(s) {}
};

inline void require(bool condition, const char *why)
{
    if (!condition) throw InvalidCache(why);
}

inline uint64_t digest(const char *domain, const uint8_t *p, size_t n)
{
    uint64_t h = 14695981039346656037ULL;
    do { h ^= static_cast<uint8_t>(*domain); h *= 1099511628211ULL; } while (*domain++);
    for (size_t i = 0; i < n; ++i) { h ^= p[i]; h *= 1099511628211ULL; }
    return h;
}

class Writer {
public:
    Bytes bytes;
    void raw(const void *p, size_t n) {
        require(n <= cache_limit - bytes.size(), "cache byte budget exceeded");
        const uint8_t *b = static_cast<const uint8_t *>(p);
        if (n) bytes.insert(bytes.end(), b, b + n);
    }
    void integer(uint64_t v, unsigned n) {
        uint8_t b[8];
        for (unsigned i = 0; i < n; ++i) b[i] = static_cast<uint8_t>(v >> (8 * i));
        raw(b, n);
    }
    void u8(uint8_t v) { integer(v, 1); }
    void u32(uint32_t v) { integer(v, 4); }
    void u64(uint64_t v) { integer(v, 8); }
    void real(double v) {
        static_assert(sizeof(double) == 8 && std::numeric_limits<double>::is_iec559,
            "binary64 required");
        require(std::isfinite(v), "nonfinite cache value");
        uint64_t bits;
        std::memcpy(&bits, &v, 8); u64(bits);
    }
    void threshold_elevation(double v) {
        if (std::isnan(v)) u64(unset_threshold_elevation);
        else real(v);
    }
    void str(const std::string &v, size_t max, bool empty = false) {
        require(v.size() <= max && (empty || !v.empty()) &&
            v.find('\0') == std::string::npos, "invalid cache string");
        u32(static_cast<uint32_t>(v.size())); raw(v.data(), v.size());
    }
    void count(size_t n, size_t max) {
        require(n <= max, "cache record budget exceeded"); u32(static_cast<uint32_t>(n));
    }
    void patch(size_t at, uint64_t v, unsigned n) {
        for (unsigned i = 0; i < n; ++i) bytes[at + i] = static_cast<uint8_t>(v >> (8 * i));
    }
    template<class F> void record(F f) {
        size_t start = bytes.size(); u32(0); f();
        patch(start, bytes.size() - start - 4, 4);
    }
};

class Reader {
    const uint8_t *p_;
    size_t left_;
public:
    Reader(const uint8_t *p, size_t n) : p_(p), left_(n) {}
    size_t left() const { return left_; }
    const uint8_t *take(size_t n) {
        require(n <= left_, "truncated cache record");
        const uint8_t *p = p_; p_ += n; left_ -= n; return p;
    }
    uint64_t integer(unsigned n) {
        const uint8_t *p = take(n);
        uint64_t v = 0;
        for (unsigned i = 0; i < n; ++i) v |= uint64_t(p[i]) << (8 * i);
        return v;
    }
    uint8_t u8() { return static_cast<uint8_t>(integer(1)); }
    uint32_t u32() { return static_cast<uint32_t>(integer(4)); }
    uint64_t u64() { return integer(8); }
    int32_t i32() {
        uint32_t v = u32();
        return v <= INT32_MAX ? static_cast<int32_t>(v) :
            static_cast<int32_t>(int64_t(v) - 4294967296LL);
    }
    double real() {
        uint64_t bits = u64();
        double d; std::memcpy(&d, &bits, 8);
        require(std::isfinite(d), "nonfinite cache value"); return d;
    }
    double threshold_elevation() {
        uint64_t bits = u64();
        if (bits == unset_threshold_elevation)
            return std::numeric_limits<double>::quiet_NaN();
        double d; std::memcpy(&d, &bits, 8);
        require(std::isfinite(d), "invalid threshold elevation token"); return d;
    }
    std::string str(size_t max, bool empty = false) {
        size_t n = u32();
        require(n <= max && (empty || n), "invalid cache string length");
        auto p = take(n);
        require(!std::memchr(p, 0, n), "embedded NUL in cache string");
        return std::string(reinterpret_cast<const char *>(p), n);
    }
    uint32_t count(size_t max, size_t min_bytes) {
        uint32_t n = u32();
        require(n <= max && n <= left_ / min_bytes, "invalid cache record count"); return n;
    }
    Reader section(uint64_t n) {
        require(n <= left_, "invalid cache section length");
        return Reader(take(static_cast<size_t>(n)), static_cast<size_t>(n));
    }
    Reader record() { auto n = u32(); return section(n); }
    void end() { require(!left_, "trailing cache record bytes"); }
};

inline bool location(double lat, double lon) { return std::abs(lat) <= 90 && std::abs(lon) <= 180; }
inline bool elevation(double x) { return x >= -2000 && x <= 30000; }
inline bool heading_value(double x) { return x >= 0 && x <= 360; }
inline bool uppercase_ident(const std::string &s) {
    for (char c : s) if (c >= 'a' && c <= 'z') return false;
    return !s.empty() && s.size() <= 7;
}
inline bool runway_ident(const std::string &s) {
    if (s.size() < 2 || s.size() > 3 || s[0] < '0' || s[0] > '9' ||
        s[1] < '0' || s[1] > '9') return false;
    int n = (s[0] - '0') * 10 + (s[1] - '0');
    return n >= 1 && n <= 36 && (s.size() == 2 || std::strchr("RLCT", s[2]));
}

inline void write_source(Writer &w, const Source &s)
{
    w.record([&] {
        w.u8(s.role); w.str(s.meta.id, 1024); w.u64(s.meta.size);
        w.u64(s.meta.mtime); w.u64(s.meta.mtime_sub);
        w.u64(s.meta.ctime); w.u64(s.meta.ctime_sub);
    });
}

inline Source read_source(Reader &r)
{
    Reader rec = r.record();
    Source s; s.role = static_cast<Role>(rec.u8()); s.meta.id = rec.str(1024);
    s.meta.size = rec.u64(); s.meta.mtime = rec.u64(); s.meta.mtime_sub = rec.u64();
    s.meta.ctime = rec.u64(); s.meta.ctime_sub = rec.u64(); rec.end();
    require(s.meta.mtime_sub < 1000000000 && s.meta.ctime_sub < 1000000000,
        "invalid source timestamp");
    return s;
}

inline void write_apt(Writer &w, const InputPlan &p)
{
    w.str(p.root.identity, path_limit);
    w.count(p.apt.size(), source_limit);
    for (const Source &s : p.apt) write_source(w, s);
}

inline void read_apt(Reader &r, InputPlan &p)
{
    p.root.identity = r.str(path_limit);
    auto n = r.count(source_limit, 49);
    require(n > 0, "missing global APT source");
    std::set<std::string> seen;
    for (uint32_t i = 0; i < n; ++i) {
        Source s = read_source(r);
        require(i + 1 == n ? (s.role == xp11_apt || s.role == xp12_apt) :
            s.role == custom_apt, "invalid APT source role");
        require(seen.insert(s.meta.id).second, "duplicate APT identity");
        p.apt.push_back(std::move(s));
    }
    r.end();
}

inline void write_guard(Writer &w, const Guard &g) {
    w.u32(g.cycle); w.count(g.files.size(), 3);
    for (const auto &s : g.files) write_source(w, s);
}
inline void read_guard(Reader &r, Guard &g) {
    g.cycle = r.u32(); require(g.cycle <= 9999, "invalid AIRAC cycle");
    auto n = r.count(3, 49);
    Role previous = default_cifp;
    for (uint32_t i = 0; i < n; ++i) {
        Source s = read_source(r);
        require(s.role > previous && s.role <= default_revision &&
            !(previous == custom_nav && s.role == default_nav), "invalid AIRAC guard role");
        previous = s.role;
        g.files.push_back(std::move(s));
    }
    require(!g.cycle || (!g.files.empty() && g.files.front().role <= default_nav),
        "AIRAC cycle without source");
}

inline void write_facts(Writer &w, const CifpFacts &f)
{
    w.u8(f.has_approach ? 1 : 0); w.count(f.overrides.size(), source_limit);
    for (const auto &e : f.overrides) {
        const Override &o = e.second;
        w.str(e.first, 3);
        w.u8((o.has_gpa ? 1 : 0) | (o.has_tch ? 2 : 0) | (o.has_elev ? 4 : 0));
        if (o.has_gpa) w.real(o.gpa);
        if (o.has_tch) w.real(o.tch);
        if (o.has_elev) w.real(o.elev_ft);
    }
}
inline CifpFacts read_facts(Reader &r)
{
    CifpFacts f;
    uint8_t yes = r.u8(); require(yes <= 1, "invalid CIFP Boolean");
    f.has_approach = yes != 0;
    auto n = r.count(source_limit, 14);
    std::string last;
    for (uint32_t i = 0; i < n; ++i) {
        std::string id = r.str(3);
        require(runway_ident(id) && id > last, "invalid or repeated override key");
        last = id;
        uint8_t flags = r.u8(); require(flags && flags <= 7, "invalid CIFP override flags");
        Override o;
        if ((o.has_gpa = (flags & 1) != 0)) {
            // A negative subnormal input can divide to positive float zero.
            o.gpa = r.real();
            require(o.gpa >= 0 && !std::signbit(o.gpa) && o.gpa <= 10 &&
                double(static_cast<float>(o.gpa)) == o.gpa && f.has_approach,
                "invalid GPA fact");
        }
        if ((o.has_tch = (flags & 2) != 0)) {
            o.tch = r.real(); require(o.tch > 0 && o.tch < 200 &&
                std::trunc(o.tch) == o.tch, "invalid TCH fact");
        }
        if ((o.has_elev = (flags & 4) != 0)) {
            o.elev_ft = r.real(); require(elevation(o.elev_ft) &&
                std::trunc(o.elev_ft) == o.elev_ft &&
                (o.elev_ft != 0 || !std::signbit(o.elev_ft)), "invalid elevation fact");
        }
        f.overrides.emplace(std::move(id), o);
    }
    return f;
}

inline void write_cifp(Writer &w, const InputPlan &p, const Facts *facts)
{
    write_guard(w, p.guard);
    w.count(p.cifp.size(), airport_limit);
    for (const auto &e : p.cifp) {
        w.record([&] {
            w.str(e.first, 7); w.count(e.second.size(), source_limit);
            for (const auto &s : e.second) write_source(w, s);
            if (facts) write_facts(w, facts->at(e.first));
        });
    }
}

inline void read_cifp(Reader &r, InputPlan &p, Facts &facts)
{
    read_guard(r, p.guard);
    auto n = r.count(airport_limit, 16);
    size_t total = p.apt.size() + p.guard.files.size();
    std::string last;
    for (uint32_t i = 0; i < n; ++i) {
        Reader rec = r.record();
        std::string ident = rec.str(7);
        require(uppercase_ident(ident) && ident > last, "invalid or repeated CIFP key");
        last = ident;
        require(total <= source_limit, "source budget exceeded");
        auto count = rec.count(source_limit - total, 49);
        require(count > 0, "empty CIFP candidate list");
        total += count;
        auto &v = p.cifp[ident];
        Role prior = custom_cifp;
        for (uint32_t j = 0; j < count; ++j) {
            Source s = read_source(rec);
            require(s.role >= prior && s.role <= default_cifp, "invalid CIFP candidate order");
            prior = s.role; v.push_back(std::move(s));
        }
        facts.emplace(std::move(ident), read_facts(rec)); rec.end();
    }
    r.end();
}

inline uint64_t plan_key(const InputPlan &p)
{
    Writer w;
    w.u32(schema_version); w.u32(parser_policy);
    write_apt(w, p); write_cifp(w, p, nullptr);
    return digest("BPBAPT01 key", w.bytes.data(), w.bytes.size());
}

inline void write_end(Writer &w, const End &e) {
    w.str(e.id, 3); w.real(e.lat); w.real(e.lon); w.threshold_elevation(e.elev_ft);
    w.real(e.displ); w.real(e.blast); w.real(e.gpa); w.real(e.tch);
}
inline End read_end(Reader &r) {
    End e;
    e.id = r.str(3); e.lat = r.real(); e.lon = r.real(); e.elev_ft = r.threshold_elevation();
    e.displ = r.real(); e.blast = r.real(); e.gpa = r.real(); e.tch = r.real();
    // GPA=10 is a valid pre-CIFP VGSI result, not valid final eligibility.
    require(runway_ident(e.id) && location(e.lat, e.lon) &&
        (std::isnan(e.elev_ft) || elevation(e.elev_ft)) &&
        e.displ >= 0 && e.blast >= 0 && e.gpa >= 0 && e.gpa <= 10 &&
        e.tch >= 0 && e.tch < 200, "invalid pre-CIFP runway end");
    return e;
}
inline void write_ramp(Writer &w, const Ramp &r) {
    w.str(r.name, 31); w.real(r.lat); w.real(r.lon); w.real(r.heading);
}
inline Ramp read_ramp(Reader &r) {
    Ramp a; a.name = r.str(31); a.lat = r.real(); a.lon = r.real(); a.heading = r.real();
    require(location(a.lat, a.lon) && heading_value(a.heading), "invalid ramp");
    return a;
}

inline void write_airports(Writer &w, const Airports &airports)
{
    size_t ramps = 0, rwys = 0;
    for (const auto &e : airports) {
        const Airport &a = e.second;
        require(a.ident == e.first, "airport map key mismatch");
        w.record([&] {
            w.str(a.ident, 7); w.str(a.icao, 7, true); w.real(a.lat); w.real(a.lon); w.real(a.elev_ft);
            w.count(a.runways.size(), source_limit - rwys); rwys += a.runways.size();
            for (const auto &r : a.runways) {
                w.real(r.width); w.u32(static_cast<uint32_t>(r.surface));
                write_end(w, r.ends[0]); write_end(w, r.ends[1]);
            }
            w.count(a.ramps.size(), ramp_limit - ramps); ramps += a.ramps.size();
            for (const auto &r : a.ramps) write_ramp(w, r);
        });
    }
}

inline void read_airports(Reader &r, Airports &airports, uint32_t n)
{
    require(n && n <= airport_limit && n <= r.left() / 40, "invalid pre-IFR airport count");
    size_t ramps = 0, rwys = 0;
    std::string last;
    for (uint32_t i = 0; i < n; ++i) {
        Reader rec = r.record();
        Airport a;
        a.ident = rec.str(7); a.icao = rec.str(7, true);
        a.lat = rec.real(); a.lon = rec.real(); a.elev_ft = rec.real();
        require(uppercase_ident(a.ident) && a.ident > last &&
            (a.icao.empty() || uppercase_ident(a.icao)) &&
            location(a.lat, a.lon) && elevation(a.elev_ft), "invalid pre-CIFP airport");
        last = a.ident;
        auto nr = rec.count(source_limit - rwys, 136);
        require(nr > 0, "airport without accepted runway"); rwys += nr;
        std::set<std::string> pairs;
        std::string previous_pair;
        a.runways.reserve(nr);
        for (uint32_t j = 0; j < nr; ++j) {
            Runway runway;
            runway.width = rec.real(); runway.surface = rec.i32();
            require(runway.surface != 3 && runway.surface != 4 && runway.surface != 5 &&
                runway.surface != 12 && runway.surface != 13 && runway.surface != 14,
                "invalid hard surface");
            runway.ends[0] = read_end(rec); runway.ends[1] = read_end(rec);
            const End &left = runway.ends[0], &right = runway.ends[1];
            // Same WGS84 operations and comparison as the B1 APT parser.
            // An unset TELEV may be repaired by CIFP; legacy's NaN distance
            // comparison is false, so it remains a pre-CIFP candidate.
            auto p = parser::ecef(left.lat, left.lon, left.elev_ft * 0.3048);
            auto q = parser::ecef(right.lat, right.lon, right.elev_ft * 0.3048);
            require(!(std::sqrt(parser::sq(p.x - q.x) + parser::sq(p.y - q.y) +
                parser::sq(p.z - q.z)) < 10), "invalid pre-CIFP runway endpoint distance");
            std::string key = runway.ends[0].id + runway.ends[1].id;
            std::string reverse = runway.ends[1].id + runway.ends[0].id;
            require(key > previous_pair && !pairs.count(reverse) && pairs.insert(key).second,
                "duplicate or unordered runway pair");
            previous_pair = key;
            a.runways.push_back(std::move(runway));
        }
        auto count = rec.count(ramp_limit - ramps, 29); ramps += count;
        a.ramps.reserve(count);
        std::string last_ramp;
        for (uint32_t j = 0; j < count; ++j) {
            Ramp ramp = read_ramp(rec);
            require(ramp.name > last_ramp, "duplicate or unordered raw ramp");
            last_ramp = ramp.name; a.ramps.push_back(std::move(ramp));
        }
        rec.end(); std::string ident = a.ident;
        airports.emplace(std::move(ident), std::move(a));
    }
    r.end();
}

template<size_t N> inline std::string view_string(const char (&s)[N]) {
    const char *end = static_cast<const char *>(std::memchr(s, 0, N));
    require(end != nullptr, "unterminated query view name");
    return std::string(s, end);
}
template<size_t N> inline void copy_view(char (&dest)[N], const std::string &s) {
    require(s.size() < N, "invalid query name length");
    std::memcpy(dest, s.data(), s.size());
}

inline void write_query(Writer &w, const QueryImage &image, const Airports &airports)
{
    size_t start = w.bytes.size();
    std::map<std::string, uint32_t> indices;
    for (const auto &e : airports) indices.emplace(e.first, static_cast<uint32_t>(indices.size()));
    w.count(image.ramps.size(), ramp_limit);
    for (const auto &a : image.airports) {
        w.record([&] {
            std::string id = view_string(a.ident);
            auto it = indices.find(id);
            require(it != indices.end() && airports.at(id).icao == view_string(a.icao),
                "query references unknown airport");
            w.u32(it->second);
            w.real(a.lat); w.real(a.lon); w.real(a.elev_ft);
            w.u32(a.first_ramp); w.u32(a.ramp_count);
            w.u32(static_cast<uint32_t>(a.source_tile_lat));
            w.u32(static_cast<uint32_t>(a.source_tile_lon));
        });
    }
    for (const auto &r : image.ramps) {
        w.record([&] {
            w.str(view_string(r.name), 31); w.real(r.lat); w.real(r.lon); w.real(r.heading);
        });
    }
    require(w.bytes.size() - start <= query_limit, "query byte budget exceeded");
}

inline void read_query(Reader &r, QueryImage &image, const Airports &airports,
    const Facts &facts, uint32_t n)
{
    require(r.left() <= query_limit && n <= airports.size() &&
        n <= r.left() / 48, "invalid query airport budget");
    auto ramps = r.count(ramp_limit, 33);
    require(uint64_t(n) * 52 + uint64_t(ramps) * 56 <= query_limit,
        "query payload budget exceeded");
    std::vector<const Airport *> refs;
    for (const auto &e : airports) refs.push_back(&e.second);
    std::set<uint32_t> seen;
    std::tuple<int, int, std::string> previous(-91, -181, "");
    size_t next = 0;
    image.airports.reserve(n);
    for (uint32_t i = 0; i < n; ++i) {
        Reader rec = r.record();
        bp_airport_view_t a = {};
        auto idx = rec.u32();
        require(idx < refs.size() && seen.insert(idx).second, "invalid query airport reference");
        const Airport &raw = *refs[idx];
        auto f = facts.find(raw.ident);
        require(f != facts.end() && f->second.has_approach, "query airport without IFR fact");
        copy_view(a.ident, raw.ident); copy_view(a.icao, raw.icao);
        a.lat = rec.real(); a.lon = rec.real(); a.elev_ft = rec.real();
        a.first_ramp = rec.u32(); a.ramp_count = rec.u32();
        int32_t lat = rec.i32(), lon = rec.i32(); rec.end();
        require(location(a.lat, a.lon) && elevation(a.elev_ft) &&
            lat == std::floor(raw.lat) && lon == std::floor(raw.lon) &&
            a.first_ramp == next && a.ramp_count <= ramps - next &&
            a.ramp_count <= raw.ramps.size(), "invalid query airport fields or ramp range");
        auto order = std::make_tuple(lat, lon, raw.ident);
        require(order > previous, "noncanonical query order"); previous = order;
        a.source_tile_lat = static_cast<int16_t>(lat); a.source_tile_lon = static_cast<int16_t>(lon);
        next += a.ramp_count;
        image.airports.push_back(a);
    }
    require(next == ramps && ramps <= r.left() / 33, "incomplete query ramp ranges");
    image.ramps.reserve(ramps);
    for (const auto &a : image.airports) {
        std::string last;
        for (uint32_t j = 0; j < a.ramp_count; ++j) {
            Reader rec = r.record(); Ramp raw = read_ramp(rec); rec.end();
            require(raw.name > last && raw.heading < 360, "invalid query ramp order or heading");
            last = raw.name;
            bp_ramp_view_t view = {};
            copy_view(view.name, raw.name); view.lat = raw.lat; view.lon = raw.lon; view.heading = raw.heading;
            image.ramps.push_back(view);
        }
    }
    r.end();
}

struct Stored {
    InputPlan plan;
    Airports airports;
    Facts facts;
    QueryImage image;
    uint64_t key = 0, checksum = 0;
};

inline Bytes encode(const Stored &s)
{
    Writer w;
    w.raw("BPBAPT01", 8); w.u32(protocol_version); w.u32(parser_policy);
    w.u64(digest("BPBAPT01 root", reinterpret_cast<const uint8_t *>(s.plan.root.identity.data()),
        s.plan.root.identity.size()));
    w.u64(plan_key(s.plan));
    const size_t table = w.bytes.size();
    for (unsigned i = 0; i < 4; ++i) { w.u64(0); w.u32(0); }
    auto section = [&](unsigned i, size_t n, size_t max, const std::function<void()> &write) {
        require(n <= max, "cache section count exceeded");
        size_t start = w.bytes.size(); write();
        w.patch(table + i * 12, w.bytes.size() - start, 8);
        w.patch(table + i * 12 + 8, n, 4);
    };
    section(0, s.plan.apt.size(), source_limit, [&] { write_apt(w, s.plan); });
    section(1, s.plan.cifp.size(), airport_limit, [&] { write_cifp(w, s.plan, &s.facts); });
    section(2, s.airports.size(), airport_limit, [&] { write_airports(w, s.airports); });
    section(3, s.image.airports.size(), airport_limit, [&] { write_query(w, s.image, s.airports); });
    w.u64(digest("BPBAPT01 envelope", w.bytes.data(), w.bytes.size()));
    return std::move(w.bytes);
}

inline bool same_query(const QueryImage &a, const QueryImage &b)
{
    if (a.airports.size() != b.airports.size() || a.ramps.size() != b.ramps.size())
        return false;
    auto real = [](double x, double y) { return !std::memcmp(&x, &y, sizeof(x)); };
    for (size_t i = 0; i < a.airports.size(); ++i) {
        const auto &x = a.airports[i], &y = b.airports[i];
        if (view_string(x.ident) != view_string(y.ident) ||
            view_string(x.icao) != view_string(y.icao) ||
            !real(x.lat, y.lat) || !real(x.lon, y.lon) || !real(x.elev_ft, y.elev_ft) ||
            x.first_ramp != y.first_ramp || x.ramp_count != y.ramp_count ||
            x.source_tile_lat != y.source_tile_lat || x.source_tile_lon != y.source_tile_lon)
            return false;
    }
    for (size_t i = 0; i < a.ramps.size(); ++i) {
        const auto &x = a.ramps[i], &y = b.ramps[i];
        if (view_string(x.name) != view_string(y.name) || !real(x.lat, y.lat) ||
            !real(x.lon, y.lon) || !real(x.heading, y.heading)) return false;
    }
    return true;
}

inline Stored decode(const Bytes &bytes, bool verify_projection = true)
{
    require(bytes.size() >= 88 && bytes.size() <= cache_limit, "invalid cache envelope size");
    Reader r(bytes.data(), bytes.size() - 8);
    Reader trailer(bytes.data() + bytes.size() - 8, 8);
    Stored s;
    s.checksum = trailer.u64();
    require(s.checksum == digest("BPBAPT01 envelope", bytes.data(), bytes.size() - 8),
        "cache checksum mismatch");
    require(!std::memcmp(r.take(8), "BPBAPT01", 8) &&
        r.u32() == protocol_version && r.u32() == parser_policy, "cache format/policy mismatch");
    auto root = r.u64(); s.key = r.u64();
    uint64_t lengths[4]; uint32_t counts[4];
    for (unsigned i = 0; i < 4; ++i) { lengths[i] = r.u64(); counts[i] = r.u32(); }
    Reader apt = r.section(lengths[0]); read_apt(apt, s.plan);
    require(counts[0] == s.plan.apt.size(), "APT header count mismatch");
    require(root == digest("BPBAPT01 root",
        reinterpret_cast<const uint8_t *>(s.plan.root.identity.data()), s.plan.root.identity.size()),
        "root checksum mismatch");
    Reader cifp = r.section(lengths[1]); read_cifp(cifp, s.plan, s.facts);
    require(counts[1] == s.plan.cifp.size() && s.key == plan_key(s.plan), "input key mismatch");
    Reader airports = r.section(lengths[2]); read_airports(airports, s.airports, counts[2]);
    for (const auto &e : s.plan.cifp)
        require(s.airports.count(e.first) == 1, "CIFP references unknown airport");
    Reader query = r.section(lengths[3]); read_query(query, s.image, s.airports, s.facts, counts[3]);
    r.end();
    if (verify_projection) {
        // Check completeness as well as range validity: an otherwise
        // well-formed index must not omit an eligible airport or its ramps.
        // This touches only persisted tuples, never original APT/CIFP bytes.
        QueryImage projected;
        std::string error;
        require(project_catalog(s.airports, s.facts, projected, error) &&
            same_query(s.image, projected), "query projection mismatch");
    }
    return s;
}

} // namespace cache_detail
} // namespace bpapt
#endif

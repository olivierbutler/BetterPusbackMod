/* CDDL-1.0; see the project's LICENSE. */
#include "airport_catalog/catalog_owner.hpp"

#include "support/geom.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>

namespace {
using Tile = std::pair<int, int>;
using Groups = std::array<std::vector<uint32_t>, 9>;

Tile tile(double lat, double lon)
{
    return Tile(static_cast<int>(std::floor(lat)),
        static_cast<int>(std::floor(lon)));
}

bool valid_position(double lat, double lon)
{
    return std::isfinite(lat) && std::isfinite(lon) &&
        lat >= -90 && lat <= 90 && lon >= -180 && lon <= 180;
}

Tile source_tile(const bp_airport_view_t &a)
{
    return Tile(a.source_tile_lat, a.source_tile_lon);
}

int bit(const std::array<Tile, 9> &tiles, Tile other)
{
    for (size_t i = 0; i < tiles.size(); ++i)
        if (tiles[i] == other)
            return static_cast<int>(i);
    return -1;
}

int neighbor_bit(Tile origin, Tile other)
{
    const int row = other.first - origin.first + 1;
    const int col = other.second - origin.second + 1;
    return row >= 0 && row < 3 && col >= 0 && col < 3 ?
        row * 3 + col : -1;
}

Tile neighbor(Tile origin, int index)
{
    return Tile(origin.first + index / 3 - 1,
        origin.second + index % 3 - 1);
}

template<size_t N> bool terminated(const char (&value)[N])
{
    const auto *end = static_cast<const char *>(std::memchr(value, 0, N));
    return end != nullptr &&
        std::all_of(end, value + N, [](char c) { return c == 0; });
}
}

struct bp_airport_catalog {
    bpapt::QueryImage image;
    std::map<Tile, unsigned> raw_destinations;
    std::map<Tile, Groups> rounded;
};

namespace bpapt {
struct CatalogAdopter::State {
    std::unique_ptr<bp_airport_catalog_t> db;
    using IdPage = std::array<uint64_t, 512>;
    std::array<std::unique_ptr<IdPage>, 512> identities;
    size_t airport = 0, ramp = 0;
    bool indexed = false, done = false;
    explicit State(QueryImage &&image) : db(new bp_airport_catalog_t) {
        db->image = std::move(image);
    }
    bool unique(const char (&id)[8]) {
        uint64_t key;
        std::memcpy(&key, id, sizeof(key));
        uint64_t hash = key;
        hash ^= hash >> 30; hash *= UINT64_C(0xbf58476d1ce4e5b9);
        hash ^= hash >> 27; hash *= UINT64_C(0x94d049bb133111eb);
        hash ^= hash >> 31;
        for (size_t i = 0; i < 1024; ++i) {
            size_t index = size_t(hash + i) & (512 * 512 - 1);
            auto &page = identities[index / 512];
            if (!page)
                page.reset(new IdPage{});
            uint64_t &slot = (*page)[index % 512];
            if (slot == key)
                return false;
            if (!slot) {
                slot = key;
                return true;
            }
        }
        return false;
    }
};

CatalogAdopter::CatalogAdopter(QueryImage &&image) :
    state_(new State(std::move(image))) {}

CatalogAdopter::~CatalogAdopter() = default;

AdoptResult CatalogAdopter::step(size_t budget, std::string &error)
{
    try {
        State &s = *state_;
        auto &db = *s.db;
        const QueryImage &image = db.image;
        if (image.airports.size() > 100000 || image.ramps.size() > 2000000) {
            error = "Airport image exceeds record limits";
            return AdoptResult::Failed;
        }
        while (budget && s.airport < image.airports.size()) {
            const auto &a = image.airports[s.airport];
            if (!s.indexed) {
                if (!terminated(a.ident) || !a.ident[0] || !terminated(a.icao) ||
                    std::any_of(a.ident, a.ident + sizeof(a.ident),
                        [](char c) { return c >= 'a' && c <= 'z'; }) ||
                    !valid_position(a.lat, a.lon) ||
                    !(a.elev_ft >= -2000 && a.elev_ft <= 30000) ||
                    a.source_tile_lat < -90 || a.source_tile_lat > 90 ||
                    a.source_tile_lon < -180 || a.source_tile_lon > 180 ||
                    a.first_ramp != s.ramp ||
                    a.ramp_count > image.ramps.size() - s.ramp ||
                    !s.unique(a.ident)) {
                    error = "Invalid airport image record";
                    return AdoptResult::Failed;
                }
                const auto raw = source_tile(a);
                const auto rounded = tile(a.lat, a.lon);
                const int destination = neighbor_bit(raw, rounded);
                const int group = neighbor_bit(rounded, raw);
                if (destination < 0 || group < 0 ||
                    (s.airport && (source_tile(image.airports[s.airport - 1]) > raw ||
                        (source_tile(image.airports[s.airport - 1]) == raw &&
                        std::strcmp(image.airports[s.airport - 1].ident, a.ident) >= 0)))) {
                    error = "Invalid airport source tile";
                    return AdoptResult::Failed;
                }
                db.raw_destinations[raw] |= 1u << destination;
                db.rounded[rounded][group].push_back(static_cast<uint32_t>(s.airport));
                s.indexed = true;
                --budget;
            } else if (s.ramp < size_t(a.first_ramp) + a.ramp_count) {
                const auto &r = image.ramps[s.ramp];
                if (!terminated(r.name) || !valid_position(r.lat, r.lon) ||
                    !std::isfinite(r.heading) || r.heading < 0 ||
                    r.heading >= 360 || (s.ramp > a.first_ramp &&
                    std::strcmp(image.ramps[s.ramp - 1].name, r.name) >= 0)) {
                    error = "Invalid ramp image record";
                    return AdoptResult::Failed;
                }
                ++s.ramp;
                --budget;
            } else {
                ++s.airport;
                s.indexed = false;
            }
        }
        if (s.airport != image.airports.size())
            return AdoptResult::More;
        if (s.ramp != image.ramps.size()) {
            error = "Unowned ramp records";
            return AdoptResult::Failed;
        }
        s.done = true;
        return AdoptResult::Ready;
    } catch (const std::exception &e) {
        error = e.what();
    } catch (...) {
        error = "Unable to allocate airport image";
    }
    return AdoptResult::Failed;
}

bp_airport_catalog_t *CatalogAdopter::release()
{
    return state_->done ? state_->db.release() : nullptr;
}

bp_airport_catalog_t *adopt_image(QueryImage &&image, std::string &error)
{
    try {
        CatalogAdopter adopter(std::move(image));
        AdoptResult result;
        do {
            result = adopter.step(1024, error);
        } while (result == AdoptResult::More);
        return result == AdoptResult::Ready ? adopter.release() : nullptr;
    } catch (const std::exception &e) {
        error = e.what();
        return nullptr;
    } catch (...) {
        error = "Unable to allocate airport image";
        return nullptr;
    }
}
}

int bp_airport_catalog_visit_near(const bp_airport_catalog_t *db,
    double lat, double lon, bp_airport_visitor_t visitor, void *user)
{
    if (!db || !visitor || !valid_position(lat, lon))
        return 0;
    std::array<Tile, 9> tiles;
    for (int i = 0; i < 9; ++i)
        tiles[i] = tile(lat + (i / 3 - 1), lon + (i % 3 - 1));
    unsigned created = 0, opened = 0;
    // Reproduce the legacy disk tile load order, including a rounded
    // reference point creating a later tile before that file is opened.
    for (int i = 0; i < 9; ++i) {
        const unsigned mask = 1u << bit(tiles, tiles[i]);
        if (created & mask)
            continue;
        created |= mask;
        opened |= mask;
        const Tile raw = tiles[i];
        auto it = db->raw_destinations.find(raw);
        if (it == db->raw_destinations.end())
            continue;
        for (int d = 0; d < 9; ++d) {
            if (!(it->second & (1u << d)))
                continue;
            int j = bit(tiles, neighbor(raw, d));
            if (j >= 0)
                created |= 1u << j;
        }
    }
    const vect3_t ecef = geo2ecef_ft(GEO_POS3(lat, lon, 0), &wgs84);
    for (int i = 0; i < 9; ++i) {
        const Tile rounded = tiles[i];
        if (bit(tiles, rounded) != i)
            continue;
        auto it = db->rounded.find(rounded);
        if (it == db->rounded.end())
            continue;
        const Groups &groups = it->second;
        size_t cursor[9] = {};
        for (int g = 0; g < 9; ++g) {
            const int j = bit(tiles, neighbor(rounded, g));
            if (j < 0 || !(opened & (1u << j)))
                cursor[g] = groups[g].size();
        }
        // Raw groups are individually ident-sorted during validation.
        // Merge at most nine groups to preserve the legacy AVL order.
        for (;;) {
            int next = -1;
            for (int g = 0; g < 9; ++g) {
                if (cursor[g] == groups[g].size())
                    continue;
                if (next < 0 || std::strcmp(
                    db->image.airports[groups[g][cursor[g]]].ident,
                    db->image.airports[groups[next][cursor[next]]].ident) < 0)
                    next = g;
            }
            if (next < 0)
                break;
            const auto &a = db->image.airports[groups[next][cursor[next]++]];
            vect3_t pos = geo2ecef_ft(GEO_POS3(a.lat, a.lon, a.elev_ft),
                &wgs84);
            if (vect3_abs(vect3_sub(ecef, pos)) < 14816.0) {
                const bp_airport_view_t view = a;
                visitor(&view, user);
            }
        }
    }
    return 1;
}

int bp_airport_catalog_get_ramp(const bp_airport_catalog_t *db,
    uint32_t index, bp_ramp_view_t *out)
{
    if (!out)
        return 0;
    *out = bp_ramp_view_t{};
    if (!db || index >= db->image.ramps.size())
        return 0;
    *out = db->image.ramps[index];
    return 1;
}

void bp_airport_catalog_destroy(bp_airport_catalog_t *db)
{
    delete db;
}

/* P5 include/diagnostic adaptation by wahltho (2026). */

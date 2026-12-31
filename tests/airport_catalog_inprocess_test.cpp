#include "airport_cache_service.h"
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstring>

namespace {
struct Result {
    bp_airport_catalog_t *catalog;
    unsigned airports, ramps;
    bool sample;
};
void visitor(const bp_airport_view_t *a, void *user)
{
    auto &r = *static_cast<Result *>(user);
    if (!r.sample)
        assert(!std::strcmp(a->ident, "KAAA"));
    ++r.airports;
    for (uint32_t i = 0; i < a->ramp_count; ++i) {
        bp_ramp_view_t ramp{};
        assert(bp_airport_catalog_get_ramp(r.catalog, a->first_ramp + i, &ramp));
        ++r.ramps;
        if (!r.sample)
            std::puts(ramp.name);
    }
}
}

int main(int argc, char **argv)
{
    assert(argc == 4 || argc == 5);
    const bool sample = argc == 5;
    using Clock = std::chrono::steady_clock;
    const auto start = Clock::now();
    auto *service = bp_airport_cache_start(argv[1], argv[2], !std::strcmp(argv[3], "force"));
    assert(service);
    const char *prepared = bp_airport_cache_prepared_message(service);
    if (prepared)
        assert(std::strstr(prepared, "Airport cache HIT:") ||
            std::strstr(prepared, "Airport cache built:"));
    bp_airport_catalog_t *catalog = nullptr;
    auto state = bp_airport_cache_poll(service, &catalog);
    assert((prepared != nullptr) == (state == BP_CACHE_READY));
    assert(!bp_airport_cache_prepared_message(service));
    assert(state != BP_CACHE_PENDING && bp_airport_cache_retired(service));
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        Clock::now() - start).count();
    std::printf("state %d: %s; initialization %lld ms\n", state,
        bp_airport_cache_message(service), static_cast<long long>(ms));
    if (state == BP_CACHE_READY) {
        bp_airport_catalog_t *duplicate = catalog;
        assert(bp_airport_cache_poll(service, &duplicate) == BP_CACHE_STOPPED);
        assert(!duplicate);
        bp_airport_cache_cancel(service);
    }
    bp_airport_cache_destroy(service);
    if (state != BP_CACHE_READY || !catalog)
        return 1;
    Result result{catalog, 0, 0, sample};
    assert(bp_airport_catalog_visit_near(catalog, sample ? 47.449 : 40,
        sample ? -122.309 : -100, visitor, &result));
    if (sample) {
        std::printf("KSEA neighbourhood: %u airports, %u ramps\n",
            result.airports, result.ramps);
        assert(result.airports && result.ramps);
    } else {
        assert(result.airports == 1 && result.ramps == 1);
    }
    bp_airport_catalog_destroy(catalog);
}

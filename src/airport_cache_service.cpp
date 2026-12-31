/* CDDL-1.0; see the project's LICENSE. */
#include "airport_cache_service.h"
#include "airport_catalog/cache_store.hpp"
#include "airport_catalog/catalog_owner.hpp"
#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <exception>
#include <string>

// The cache is prepared synchronously during plugin enable, as in Zibo's
// static-data startup. The existing shell retains ownership of activation.
struct bp_airport_cache_service {
    bp_airport_cache_state_t state = BP_CACHE_FAILED;
    char message[512] = "Airport cache unavailable";
    bool absolute_warning = false;
    bp_airport_catalog_t *catalog = nullptr;
    ~bp_airport_cache_service() { bp_airport_catalog_destroy(catalog); }
    void report(const char *text) noexcept {
        std::snprintf(message, sizeof(message), "%s", text);
    }
    void error(const char *text) noexcept {
        state = std::strncmp(text, "RETRY: ", 7) == 0 ||
            std::strncmp(text, "BUSY: ", 6) == 0 ? BP_CACHE_BUSY : BP_CACHE_FAILED;
        report(text);
    }
};

namespace {
void progress(const char *message, void *user) {
    auto *s = static_cast<bp_airport_cache_service *>(user);
    if (!std::strcmp(message, "absolute-airport-source-unsupported"))
        s->absolute_warning = true;
    s->report(message);
}
bool authorize(void *) { return true; } // Same-thread publication, no IPC.
}

extern "C" bp_airport_cache_service_t *bp_airport_cache_start(const char *root,
    const char *, int force) {
    std::unique_ptr<bp_airport_cache_service> s;
    try {
        s.reset(new bp_airport_cache_service);
        if (!root || !*root) return s.release();
        auto start = std::chrono::steady_clock::now();
        std::string error;
        auto tx = bpapt::prepare_cache(root, force != 0, progress, s.get(), error);
        if (!tx) { s->error(error.c_str()); return s.release(); }
        const auto airports = tx->image().airports.size(), ramps = tx->image().ramps.size();
        const bool hit = tx->hit();
        s->catalog = bpapt::adopt_image(tx->take_image(), error);
        if (!s->catalog || !tx->publish(authorize, nullptr, error)) {
            bp_airport_catalog_destroy(s->catalog);
            s->catalog = nullptr;
            s->error(error.c_str());
            return s.release();
        }
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count();
        std::snprintf(s->message, sizeof(s->message),
            "Airport cache %s: %" PRIu32 " airports, %" PRIu32
            " ramps; total %" PRIu64 " ms%s",
            hit ? "HIT" : "built", static_cast<uint32_t>(airports),
            static_cast<uint32_t>(ramps), static_cast<uint64_t>(elapsed),
            s->absolute_warning ? "; absolute-airport-source-unsupported" : "");
        s->state = BP_CACHE_READY;
    } catch (const std::exception &e) { if (s) s->error(e.what()); }
    catch (...) { if (s) s->report("Airport cache initialization failed"); }
    return s.release();
}

extern "C" const char *bp_airport_cache_prepared_message(const bp_airport_cache_service_t *s) {
    return s && s->state == BP_CACHE_READY ? s->message : nullptr;
}

extern "C" bp_airport_cache_state_t bp_airport_cache_poll(bp_airport_cache_service_t *s,
    bp_airport_catalog_t **result) {
    if (!result) return BP_CACHE_FAILED;
    *result = nullptr;
    if (!s) return BP_CACHE_FAILED;
    if (s->state != BP_CACHE_READY) return s->state;
    *result = s->catalog;
    s->catalog = nullptr;
    s->state = BP_CACHE_STOPPED;
    return BP_CACHE_READY;
}

extern "C" const char *bp_airport_cache_message(const bp_airport_cache_service_t *s) {
    return s ? s->message : "Airport cache allocation failed";
}

extern "C" void bp_airport_cache_cancel(bp_airport_cache_service_t *s) {
    if (!s) return;
    bp_airport_catalog_destroy(s->catalog);
    s->catalog = nullptr;
    s->state = BP_CACHE_STOPPED;
}

extern "C" int bp_airport_cache_retired(bp_airport_cache_service_t *) { return 1; }
extern "C" void bp_airport_cache_destroy(bp_airport_cache_service_t *s) { delete s; }

/* CDDL-1.0; see the project's COPYING.
 * Independent BPB source selection based on the legacy airport database.
 */
#ifndef BP_APT_INPUT_PLAN_HPP
#define BP_APT_INPUT_PLAN_HPP

#include "cache_store.hpp"
#include "source_io.hpp"

namespace bpapt {
namespace cache_detail {

enum Role : uint8_t {
    custom_apt = 1, xp11_apt, xp12_apt, custom_cifp, default_cifp,
    custom_nav, default_nav, custom_revision, default_revision
};

struct Source {
    Role role = custom_apt;
    Metadata meta;
    // Runtime path only. Physical identity and metadata, not path spelling,
    // determine equality. Never use a path read from the cache to open input.
    std::string path;
    bool operator==(const Source &o) const;
    // Reuse only; operator== seals metadata during a live transaction.
    bool matches_cache(const Source &o) const;
};

struct Guard {
    uint32_t cycle = 0; // zero = unknown; never permits reuse of CIFP facts
    std::vector<Source> files;
    bool operator==(const Guard &o) const;
    bool matches_cache(const Guard &o) const;
};

typedef std::map<std::string, std::vector<Source>> Candidates;
struct InputPlan {
    Root root;
    std::vector<Source> apt;
    Guard guard;
    // Missing map entry = no relevant candidate in either directory.
    // First candidate is selected; order within each directory is native.
    Candidates cifp;
    bool operator==(const InputPlan &o) const;
    bool matches_cached_apt(const InputPlan &o) const;
    bool matches_cache(const InputPlan &o) const;
};

std::vector<Source> discover_apt(const Root &root, Progress progress, void *user);
void discover_cifp(InputPlan &plan, const Airports &airports,
    Progress progress, void *user, bool publishing = false);
void check_apt_plan(const std::string &requested_root, const InputPlan &expected,
    Progress progress, void *user);
void revalidate(const std::string &requested_root, const InputPlan &expected,
    const Airports &airports, Progress progress, void *user);

} // namespace cache_detail
} // namespace bpapt
#endif

/* CDDL-1.0; see the project's COPYING.
 * Independent implementation of the in-plugin cache transaction.
 */
#include "cache_codec.hpp"
#include <chrono>
#include <exception>
#include <utility>

namespace bpapt {
namespace {
using namespace cache_detail;
using Clock = std::chrono::steady_clock;

void report(Progress callback, void *user, const std::string &message)
{
    if (callback) callback(message.c_str(), user);
}

std::string elapsed(Clock::time_point start)
{
    return std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(
        Clock::now() - start).count()) + " ms";
}

std::unique_ptr<SourceFile> open_sealed(const Source &s)
{
    try {
        std::unique_ptr<SourceFile> file(new SourceFile(s.path));
        const auto &actual = file->metadata();
        const bool matches = s.meta.id.compare(0, 5, "cifp:") == 0 ?
            (s.meta.size == actual.size && s.meta.mtime == actual.mtime &&
                s.meta.mtime_sub == actual.mtime_sub) : s.meta == actual;
        if (!matches) fail("metadata differs from sealed plan");
        return file;
    } catch (const std::runtime_error &e) {
        fail(std::string("RETRY: source changed or became unavailable before parsing: ") + e.what());
    }
}

void parse_apt_plan(const InputPlan &plan, Airports &airports, Progress progress, void *user)
{
    for (const Source &s : plan.apt) {
        auto file = open_sealed(s);
        std::string error;
        bool parsed = parse_apt(file->get(), airports, error);
        file->finish(parsed);
        if (!parsed) fail("APT parse failed: " + error);
        if (!error.empty()) report(progress, user, "APT parser reported a malformed row");
    }
    if (airports.empty()) fail("no pre-IFR airports in effective APT plan");
}

void parse_cifp_plan(Stored &current, const Stored *old, Progress progress, void *user)
{
    size_t read = 0, reused = 0;
    // Sharing a physical file across identifiers is rare but safe: these
    // facts depend only on the source's bytes, not on the airport/runway set.
    std::multimap<std::string, const std::pair<const std::string, std::vector<Source>> *> prior;
    if (old && current.plan.guard.cycle && old->plan.guard.matches_cache(current.plan.guard)) {
        for (const auto &e : old->plan.cifp)
            prior.emplace(e.second.front().meta.id, &e);
    }
    for (const auto &e : current.plan.cifp) {
        const Source &selected = e.second.front();
        bool found = false;
        auto range = prior.equal_range(selected.meta.id);
        for (auto it = range.first; it != range.second; ++it) {
            const auto &entry = *it->second;
            if (entry.second.front().matches_cache(selected)) {
                current.facts.emplace(e.first, old->facts.at(entry.first));
                found = true; ++reused; break;
            }
        }
        if (found) continue;
        auto file = open_sealed(selected);
        CifpFacts facts;
        std::string error;
        bool parsed = parse_cifp(file->get(), facts, error);
        file->finish(parsed);
        if (!parsed) fail("CIFP parse failed: " + error);
        if (!error.empty()) report(progress, user, "CIFP parser reported a malformed row");
        current.facts.emplace(e.first, std::move(facts));
        ++read;
    }
    report(progress, user, "CIFP content reads=" + std::to_string(read) +
        " reused=" + std::to_string(reused));
}

class Transaction final : public CacheTransaction {
    std::string root_;
    Progress progress_;
    void *user_;
    std::unique_ptr<CacheFiles> files_;
    Stored data_;
    bool hit_;
    bool attempted_ = false;
public:
    Transaction(std::string root, Progress progress, void *user,
        std::unique_ptr<CacheFiles> files, Stored data, bool hit)
        : root_(std::move(root)), progress_(progress), user_(user),
          files_(std::move(files)), data_(std::move(data)), hit_(hit) {}
    const QueryImage &image() const override { return data_.image; }
    QueryImage take_image() override { return std::move(data_.image); }
    uint64_t key() const override { return data_.key; }
    uint64_t persistent_digest() const override { return data_.checksum; }
    const std::string &identity() const override { return data_.plan.root.identity; }
    bool hit() const override { return hit_; }
    bool publish(Authorize authorize, void *user, std::string &error) override {
        error.clear();
        if (attempted_) { error = "cache transaction already finalized"; return false; }
        attempted_ = true;
        try {
            if (!authorize) fail("missing publication authorization callback");
            if (!hit_) {
                report(progress_, user_, "P2: revalidate source plan");
                revalidate(root_, data_.plan, data_.airports, progress_, user_);
            }
            files_->publish(hit_, [&] { return authorize(user); });
            // Hold the writer lock until the in-process transaction retires.
            return true;
        } catch (const std::exception &e) {
            error = e.what();
        } catch (...) {
            error = "unknown cache publication failure";
        }
        files_.reset();
        return false;
    }
};
} // namespace

std::unique_ptr<CacheTransaction> prepare_cache(const std::string &root,
    bool force, Progress progress, void *user, std::string &error)
{
    error.clear();
    try {
        Stored current;
        auto start = Clock::now();
        current.plan.root = resolve_root(root);
        std::unique_ptr<CacheFiles> files(new CacheFiles(current.plan.root));
        report(progress, user, "P0: discover effective APT sources");
        current.plan.apt = discover_apt(current.plan.root, progress, user);
        Stored old;
        bool usable = false;
        {
            Bytes previous = files->load();
            if (!force && !previous.empty()) {
                try {
                    old = decode(previous);
                    usable = old.plan.root.identity == current.plan.root.identity;
                } catch (const InvalidCache &e) {
                    report(progress, user, std::string("Cache rejected: ") + e.what());
                }
            }
        }
        bool apt_hit = usable && old.plan.matches_cached_apt(current.plan);
        if (apt_hit) current.airports = std::move(old.airports);
        else parse_apt_plan(current.plan, current.airports, progress, user);
        report(progress, user, "APT sources=" + std::to_string(current.plan.apt.size()) +
            " content reads=" + std::to_string(apt_hit ? 0 : current.plan.apt.size()) +
            " pre-IFR airports=" + std::to_string(current.airports.size()) +
            " elapsed=" + elapsed(start));
        discover_cifp(current.plan, current.airports, progress, user);
        bool hit = apt_hit && current.plan.guard.cycle && old.plan.matches_cache(current.plan);
        if (hit) {
            current.image = std::move(old.image);
            current.facts = std::move(old.facts);
            current.key = old.key;
            current.checksum = old.checksum;
            report(progress, user, "HIT: CIFP content reads=0");
        } else {
            if (!current.plan.guard.cycle)
                report(progress, user, "AIRAC guard unknown: conservative CIFP MISS");
            parse_cifp_plan(current, usable ? &old : nullptr, progress, user);
            // Release old decoded facts and image before encoding the replacement.
            old = Stored();
            std::string projection_error;
            if (!project_catalog(current.airports, current.facts, current.image, projection_error))
                fail("catalog projection failed: " + projection_error);
            auto encode_start = Clock::now();
            {
                Bytes encoded = encode(current);
                Bytes actual = files->stage(encoded);
                if (encoded != actual) fail("cache candidate reread differs from written bytes");
                Bytes().swap(encoded);
                // Validate the actual disk image, including all references and
                // bounds. Use that verified image (not the in-memory proposal).
                current.airports.clear();
                current.facts.clear();
                current.image = QueryImage();
                Stored verified = decode(actual, false);
                if (!(verified.plan == current.plan))
                    fail("cache candidate source plan mismatch");
                current.key = verified.key;
                current.checksum = verified.checksum;
                current.image = std::move(verified.image);
                current.airports = std::move(verified.airports);
                report(progress, user, "MISS candidate verified: " +
                    std::to_string(actual.size()) + " bytes, " + elapsed(encode_start));
            }
        }
        report(progress, user, "PREPARED: airports=" +
            std::to_string(current.image.airports.size()) + " ramps=" +
            std::to_string(current.image.ramps.size()) + " elapsed=" + elapsed(start));
        return std::unique_ptr<CacheTransaction>(new Transaction(root, progress, user,
            std::move(files), std::move(current), hit));
    } catch (const std::exception &e) {
        error = e.what();
    } catch (...) {
        error = "unknown cache preparation failure";
    }
    return nullptr;
}

} // namespace bpapt

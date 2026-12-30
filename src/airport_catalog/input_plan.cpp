/* CDDL-1.0; see the project's COPYING.
 * Independent implementation; no private Zibo source transplanted.
 */
#include "input_plan.hpp"
#include <algorithm>
#include <set>
#include <stdexcept>

namespace bpapt {
namespace cache_detail {

bool Source::operator==(const Source &o) const
{
    return role == o.role && meta == o.meta;
}

bool Source::matches_cache(const Source &o) const
{
    // Like Zibo's source cache, use the write timestamp and size for
    // reuse. Windows can update ChangeTime after a read-only SMB access.
    // Keep the physical/logical identity and the selected provider.
    return role == o.role && meta.id == o.meta.id && meta.size == o.meta.size &&
        meta.mtime == o.meta.mtime && meta.mtime_sub == o.meta.mtime_sub;
}

static bool cached_sources_match(const std::vector<Source> &a,
    const std::vector<Source> &b)
{
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(),
        [](const Source &x, const Source &y) { return x.matches_cache(y); });
}

bool Guard::operator==(const Guard &o) const
{
    return cycle == o.cycle && files == o.files;
}

bool Guard::matches_cache(const Guard &o) const
{
    return cycle == o.cycle && cached_sources_match(files, o.files);
}

bool InputPlan::operator==(const InputPlan &o) const
{
    return root.identity == o.root.identity && apt == o.apt &&
        guard == o.guard && cifp == o.cifp;
}

bool InputPlan::matches_cached_apt(const InputPlan &o) const
{
    return root.identity == o.root.identity && cached_sources_match(apt, o.apt);
}

bool InputPlan::matches_cache(const InputPlan &o) const
{
    if (!matches_cached_apt(o) || !guard.matches_cache(o.guard) ||
        cifp.size() != o.cifp.size())
        return false;
    auto other = o.cifp.begin();
    for (const auto &entry : cifp) {
        if (entry.first != other->first ||
            !cached_sources_match(entry.second, other->second))
            return false;
        ++other;
    }
    return true;
}

static bool source(const std::string &p, Role role, Source &out)
{
    out = Source();
    out.path = p;
    out.role = role;
    return probe_file(p, out.meta);
}

static void check_legacy_settings(const Root &root)
{
    // Read-only compatibility check; the old cache is never created,
    // migrated, repaired, invalidated, or used as a source of airport facts.
    std::string p = join(root.path,
        "Output/caches/BetterPushbackAirports.cache/settings.conf");
    Metadata meta;
    if (!probe_file(p, meta)) return;
    SourceFile file(p);
    if (!(file.metadata() == meta)) fail("RETRY: legacy settings changed");
    int first = fgetc(file.get()), second = fgetc(file.get());
    if (first == 0x1f && second == 0x8b)
        fail("compressed legacy airport cache settings unsupported");
    if (ferror(file.get()) || fseek(file.get(), 0, SEEK_SET))
        fail("legacy settings read failed");
    std::string line;
    while (read_line(file.get(), line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#' || line.compare(0, 2, "--") == 0) continue;
        size_t eq = line.find('=');
        size_t binary = line.find('`');
        std::string name = trim(line.substr(0, std::min(eq, binary)));
        for (char &c : name) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        if (name == "ifr_only" || name == "normalize_gate_names") {
            if (binary != std::string::npos) fail("binary legacy airport cache settings unsupported");
            std::string value = eq == std::string::npos ? "" : trim(line.substr(eq + 1));
            bool yes = value == "true" || value == "1" || value == "yes";
            bool no = value == "false" || value == "0" || value == "no";
            if ((name == "ifr_only" && !yes) ||
                (name == "normalize_gate_names" && !no))
                fail("nonstandard legacy airport cache settings unsupported");
        } else if (!name.empty() && name.back() == '%') {
            name = trim(name.substr(0, name.size() - 1));
            if (name == "ifr_only" || name == "normalize_gate_names")
                fail("encoded legacy airport cache settings unsupported");
        }
    }
    file.finish(true);
}

std::vector<Source> discover_apt(const Root &root, Progress progress, void *user)
{
    check_legacy_settings(root);
    const std::string suffix = "Earth nav data/apt.dat";
    Source global;
    if (!source(join(root.path, "Resources/default scenery/default apt dat/" + suffix),
            xp11_apt, global) &&
        !source(join(root.path, "Global Scenery/Global Airports/" + suffix),
            xp12_apt, global))
        fail("required global apt.dat missing");

    std::vector<Source> result;
    std::set<std::string> seen;
    bool explicit_global = false;
    size_t path_bytes = 0;
    std::string ini = join(root.path, "Custom Scenery/scenery_packs.ini");
    Metadata m;
    if (probe_file(ini, m)) {
        SourceFile file(ini);
        if (!(file.metadata() == m)) fail("RETRY: scenery INI changed before reading");
        std::string line;
        while (read_line(file.get(), line)) {
            line = trim(line);
            if (line.compare(0, 13, "SCENERY_PACK ") != 0) continue;
            std::string pack = trim(line.substr(13));
            if (pack == "*GLOBAL_AIRPORTS*") continue;
            if (pack.empty()) continue;
            pack = scenery_path(pack);
            bool absolute = absolute_path(pack);
#ifdef _WIN32
            WinPathKind kind = windows_path_kind(pack);
            if (kind == WinPathKind::drive_relative)
                fail("drive-relative scenery pathname unsupported");
            if (kind == WinPathKind::unsupported_namespace)
                fail("unsupported scenery pathname namespace");
#endif
            Source s;
            s.role = custom_apt;
            bool present = false;
            if (absolute) {
                Metadata diagnostic;
                bool corrected = probe_package_apt(pack, diagnostic,
                    "RETRY: absolute scenery pack unavailable");
                // Embedded drive colons and extended namespace prefixes
                // cannot denote a legacy root-prefixed Windows file.
#ifdef _WIN32
                if (windows_legacy_prefix_possible(kind))
#endif
                {
                    s.path = join(join(root.path, pack), suffix);
                    present = probe_legacy_apt(root.path, pack, s.meta);
                }
                if (!present && corrected && progress)
                    progress("absolute-airport-source-unsupported", user);
            } else {
                std::string operative = join(root.path, pack);
                s.path = join(operative, suffix);
                present = probe_package_apt(operative, s.meta,
                    "RETRY: enabled scenery pack unavailable");
            }
            if (!present) continue;
            if (s.meta.id == global.meta.id) {
                explicit_global = true;
                continue;
            }
            if (seen.insert(s.meta.id).second) {
                // If the explicit global source preceded distinct real APT
                // input, moving it to the end may change legacy precedence.
                if (explicit_global)
                    fail("explicit global airport source at custom priority unsupported");
                path_bytes += s.path.size();
                if (result.size() >= source_limit - 1 || path_bytes > cache_limit)
                    fail("APT source plan exceeds limit");
                result.push_back(std::move(s));
            }
        }
        file.finish(true);
    }
    result.push_back(std::move(global));
    return result;
}

static uint32_t cycle_from_header(FILE *file)
{
    std::string line;
    for (unsigned i = 0; i < 21 && read_line(file, line); ++i) {
        if (line.compare(0, 5, "1100 ") && line.compare(0, 5, "1150 ") &&
            line.compare(0, 5, "1200 ")) continue;
        size_t at = line.find(" data cycle ");
        if (at == std::string::npos) continue;
        std::string number = trim(line.substr(at + 12));
        uint32_t cycle = 0;
        size_t j = 0;
        while (j < number.size() && number[j] >= '0' && number[j] <= '9') {
            cycle = cycle * 10 + number[j++] - '0';
            if (cycle > 9999) return 0;
        }
        if (j && cycle > 0) return cycle;
    }
    return 0;
}

static Guard discover_guard(const Root &root)
{
    Guard guard;
    std::string custom = join(root.path, "Custom Data");
    std::string defaults = join(root.path, "Resources/default data");
    Source nav;
    if (source(join(custom, "earth_nav.dat"), custom_nav, nav) ||
        source(join(defaults, "earth_nav.dat"), default_nav, nav)) {
        SourceFile file(nav.path);
        if (!(file.metadata() == nav.meta)) fail("RETRY: AIRAC guard changed");
        guard.cycle = cycle_from_header(file.get());
        file.finish(false);
        guard.files.push_back(std::move(nav));
    }
    // Optional revision metadata, independent of the parsed AIRAC header.
    Source revision;
    if (source(join(custom, "cycle_info.txt"), custom_revision, revision))
        guard.files.push_back(std::move(revision));
    if (source(join(defaults, "cycle_info.txt"), default_revision, revision))
        guard.files.push_back(std::move(revision));
    return guard;
}

static std::string cifp_ident(const std::string &name)
{
    if (name.size() < 5 || name.compare(name.size() - 4, 4, ".dat"))
        return "";
    // Defined legacy filename truncation; the legacy unchecked terminator
    // write for longer stems is not reproduced.
    std::string id = name.substr(0, std::min<size_t>(7, name.size() - 4));
    for (char &c : id)
        if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
    return id;
}

void discover_cifp(InputPlan &plan, const Airports &airports,
    Progress progress, void *user, bool publishing)
{
    struct Directory {
        Role role;
        std::string path;
        Metadata metadata;
        bool present;
    };
    Directory dirs[] = {
        {custom_cifp, join(plan.root.path, "Custom Data/CIFP"), {}, false},
        {default_cifp, join(plan.root.path, "Resources/default data/CIFP"), {}, false}
    };
    // Both directories (including confirmed absence) must describe the
    // same discovery interval, not two independent point-in-time scans.
    for (auto &dir : dirs)
        dir.present = probe_directory(dir.path, dir.metadata);
    if (!dirs[1].present) fail("required default CIFP directory missing");
    plan.guard = discover_guard(plan.root);
    plan.cifp.clear();
    size_t count = plan.apt.size() + plan.guard.files.size(), path_bytes = 0;
    for (const auto &s : plan.apt) path_bytes += s.path.size();
    for (const auto &s : plan.guard.files) path_bytes += s.path.size();
    if (count > source_limit || path_bytes > cache_limit) fail("source plan exceeds limit");
    for (const auto &dir : dirs) {
        if (!dir.present) continue;
        bool first = true;
        enumerate(dir.path, [&](const std::string &filename) {
            std::string ident = cifp_ident(filename);
            if (ident.empty() || !airports.count(ident) || plan.cifp.count(ident)) return;
            Source s;
            s.path = join(dir.path, filename);
            s.role = dir.role;
            if (!probe_cifp_file(s.path, s.meta))
                fail("RETRY: CIFP candidate disappeared during discovery");
            path_bytes += s.path.size();
            if (++count > source_limit || path_bytes > cache_limit)
                fail("CIFP source plan exceeds limit");
            plan.cifp[ident].push_back(std::move(s));
            if (first && progress) {
                first = false;
                progress(dir.role == custom_cifp ? "CIFP: inspecting custom candidates" :
                    "CIFP: inspecting default candidates", user);
            }
        });
    }
    // A warm start uses one selected-source metadata pass. Bracket the
    // inventory against provider additions/removals and recheck all selected
    // inputs only when publishing a newly generated snapshot.
    try {
        if (publishing) {
            for (const auto &entry : plan.cifp) {
                const auto &selected = entry.second.front();
                Metadata current;
                if (!probe_cifp_file(selected.path, current) || !(current == selected.meta))
                    fail("RETRY: CIFP candidate changed during combined enumeration");
            }
        }
        for (const auto &dir : dirs) {
            Metadata current;
            bool present = probe_directory(dir.path, current);
            if (present != dir.present || (present && !(current == dir.metadata)))
                fail("RETRY: CIFP directory changed during combined enumeration");
        }
    } catch (const std::runtime_error &e) {
        std::string why = e.what();
        if (why.compare(0, 7, "RETRY: ") == 0) throw;
        fail("RETRY: CIFP/AIRAC changed or unavailable during combined enumeration: " + why);
    }
}

static void check_apt(const std::string &requested_root, const InputPlan &expected,
    InputPlan &actual, Progress progress, void *user)
{
    try {
        actual.root = resolve_root(requested_root);
        if (actual.root.identity != expected.root.identity)
            fail("RETRY: simulator root identity changed during transaction");
        actual.apt = discover_apt(actual.root, progress, user);
    } catch (const std::runtime_error &e) {
        std::string why = e.what();
        if (why.compare(0, 7, "RETRY: ") == 0) throw;
        fail("RETRY: APT source revalidation failed: " + why);
    }
    if (actual.root.identity != expected.root.identity || actual.apt != expected.apt)
        fail("RETRY: APT source plan changed during transaction");
}

void check_apt_plan(const std::string &requested_root, const InputPlan &expected,
    Progress progress, void *user)
{
    InputPlan check;
    check_apt(requested_root, expected, check, progress, user);
}

void revalidate(const std::string &requested_root, const InputPlan &expected,
    const Airports &airports, Progress progress, void *user)
{
    InputPlan actual;
    check_apt(requested_root, expected, actual, progress, user);
    if (progress) progress("APT plan validated; discover relevant CIFP sources", user);
    try {
        discover_cifp(actual, airports, progress, user, true);
    } catch (const std::runtime_error &e) {
        std::string why = e.what();
        if (why.compare(0, 7, "RETRY: ") == 0) throw;
        fail("RETRY: CIFP source revalidation failed: " + why);
    }
    // Keep the small APT/guard boundary checks around the longer CIFP scan.
    // This is on the publication path only.
    check_apt_plan(requested_root, expected, progress, user);
    if (!(discover_guard(actual.root) == expected.guard) || !(actual == expected))
        fail("RETRY: CIFP/AIRAC source plan changed during transaction");
}

} // namespace cache_detail
} // namespace bpapt

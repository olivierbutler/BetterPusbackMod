/* CDDL-1.0; standalone cache transaction driver (no SDK or transport). */
#include "../src/airport_catalog/cache_store.hpp"
#include "../src/airport_catalog/input_plan.hpp"
#include "../src/airport_catalog/source_io.hpp"
#include "../src/airport_catalog/cache_files.hpp"
#include <cassert>
#include <iostream>
#include <stdexcept>

namespace bpapt {
bool test_real_parse_apt(FILE *, Airports &, std::string &);
bool test_real_parse_cifp(FILE *, CifpFacts &, std::string &);
}

namespace {
std::string mode;
unsigned apt_reads = 0, cifp_reads = 0;
bool in_p2 = false;
void pause(const char *point)
{
    std::cout << "PAUSED " << point << std::endl;
    std::string command;
    if (!std::getline(std::cin, command) || command != "continue")
        throw std::runtime_error("test cancelled");
}
void progress(const char *message, void *)
{
    std::string s(message);
    std::cout << "PROGRESS " << s << std::endl;
    if (s == "P2: revalidate source plan") {
        in_p2 = true;
        if (mode == "p2") pause("P2");
    }
    if (s == "APT plan validated; discover relevant CIFP sources" &&
        mode == "mid-p2" && in_p2)
        pause("MID-P2");
    if (in_p2 && mode == "p2-custom-enum" && s == "CIFP: inspecting custom candidates")
        pause("CUSTOM-CIFP");
    if (in_p2 && mode == "p2-default-enum" && s == "CIFP: inspecting default candidates")
        pause("DEFAULT-CIFP");
}
bool authorize(void *)
{
    if (mode != "before-commit") return mode != "deny-auth";
    std::cout << "PAUSED COMMIT" << std::endl;
    std::string command;
    return std::getline(std::cin, command) && command == "continue";
}
void path_tests()
{
    using namespace bpapt::cache_detail;
    assert(scenery_path("D:/") == "D:/");
    assert(scenery_path("D:\\") == "D:/");
    assert(scenery_path("D:////") == "D:/");
    assert(scenery_path("//?/D:/") == "//?/D:/");
    assert(scenery_path("\\\\?\\D:\\") == "//?/D:/");
    assert(scenery_path("//?/D:/Scenery///") == "//?/D:/Scenery");
    assert(join("D:/", "Earth nav data/apt.dat") == "D:/Earth nav data/apt.dat");
    assert(join("//?/D:/", "Earth nav data/apt.dat") == "//?/D:/Earth nav data/apt.dat");
    assert(windows_path_kind("D:/") == WinPathKind::drive_absolute);
    assert(windows_path_kind("D:") == WinPathKind::drive_relative);
    assert(windows_path_kind("D:Scenery") == WinPathKind::drive_relative);
    assert(windows_path_kind("//?/D:/Scenery") == WinPathKind::extended_drive);
    assert(windows_path_kind("//?/D:") == WinPathKind::unsupported_namespace);
    assert(windows_path_kind("//?/unc/server/share") == WinPathKind::extended_unc);
    assert(windows_path_kind("//server/share") == WinPathKind::unc);
    assert(!windows_legacy_prefix_possible(windows_path_kind("D:/")));
    assert(!windows_legacy_prefix_possible(windows_path_kind("//?/D:/Scenery")));
    assert(!windows_legacy_prefix_possible(windows_path_kind("//?/UNC/server/share")));
    assert(windows_legacy_prefix_possible(windows_path_kind("//server/share")));
    assert(windows_legacy_prefix_possible(windows_path_kind("/Scenery")));
#ifdef _WIN32
    assert(wide_path("D:/") == L"\\\\?\\D:\\");
    assert(wide_path("//?/D:/Scenery") == L"\\\\?\\D:\\Scenery");
    assert(wide_path("//?/unc/server/share/Scenery") ==
        L"\\\\?\\UNC\\server\\share\\Scenery");
#endif
    std::cout << "Windows scenery path classification passed" << std::endl;
}

void content_identity_tests()
{
    using namespace bpapt::cache_detail;
    Source apt, nav, cifp;
    apt.role = custom_apt;
    apt.meta.id = "win:apt";
    apt.meta.size = 1024;
    apt.meta.mtime = 123456;
    apt.meta.ctime = 234567;
    nav = apt; nav.role = custom_nav; nav.meta.id = "win:nav";
    cifp = apt; cifp.role = custom_cifp; cifp.meta.id = "cifp:KAAA.dat";
    InputPlan saved;
    saved.root.identity = "win:root";
    saved.apt.push_back(apt);
    saved.guard.cycle = 2612;
    saved.guard.files.push_back(nav);
    saved.cifp["KAAA"].push_back(cifp);

    auto current = saved;
    ++current.apt.front().meta.ctime;
    ++current.guard.files.front().meta.ctime;
    ++current.cifp.at("KAAA").front().meta.ctime;
    assert(!(current == saved));
    assert(current.matches_cached_apt(saved));
    assert(current.matches_cache(saved));
    assert(current.guard.matches_cache(saved.guard));
    auto changed = current;
    ++changed.apt.front().meta.mtime;
    assert(!changed.matches_cached_apt(saved));
    changed = current;
    ++changed.guard.files.front().meta.size;
    assert(!changed.matches_cache(saved));
    changed = current;
    changed.guard.cycle++;
    assert(!changed.matches_cache(saved));
    changed = current;
    changed.cifp.at("KAAA").front().role = default_cifp;
    assert(!changed.matches_cache(saved));
    changed = current;
    changed.cifp.at("KAAA").front().meta.id = "cifp:Kaaa.dat";
    assert(!changed.matches_cache(saved));
    changed = current;
    changed.apt.front().meta.id = "win:replacement";
    assert(!changed.matches_cached_apt(saved));
    changed = current;
    changed.root.identity = "win:other-root";
    assert(!changed.matches_cache(saved));
    std::cout << "Cache reuse vs sealed metadata identity passed" << std::endl;
}

#ifdef _WIN32
int cache_files_test(const std::string &operation, const std::string &target)
{
    using namespace bpapt::cache_detail;
    std::string path;
    if (!std::getline(std::cin, path)) return 99;
    Root root = resolve_root(path);
    const Bytes sample = {1, 2, 3};
    const bool stale = operation == "stale-root";
    if (stale) root.identity += "-stale";
    std::string expected;
    if (operation == "reparse") {
        expected = "unsafe cache object (type, hardlink or reparse point): " + join(root.path, target);
    } else if (!target.empty()) {
        const std::string object = join(root.path, target);
        // Isolate READ_CONTROL from ordinary directory listing or file reads.
        // FILE_READ_DATA and FILE_LIST_DIRECTORY share the same access bit.
        const DWORD data = FILE_READ_DATA | FILE_READ_ATTRIBUTES;
        const std::wstring native = wide_path(object);
        const auto open = [&](DWORD access) {
            return CreateFileW(native.c_str(), access,
                FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        };
        CacheHandle ordinary(open(data));
        if (!ordinary.valid()) return 4;
        ordinary.finish();
        const HANDLE handle = open(READ_CONTROL);
        const DWORD code = GetLastError();
        CacheHandle denied(handle);
        if (denied.valid() || code != ERROR_ACCESS_DENIED) return 5;
        expected = ": " + object + " (Windows error 5)";
    }
    try {
        CacheFiles files(root);
        const Bytes loaded = files.load();
        if (operation == "seed") {
            if (!loaded.empty() || files.stage(sample) != sample) return 3;
            files.publish(false, [] { return true; });
            return 0;
        }
        if (operation == "reload") return loaded == sample ? 0 : 3;
    } catch (const std::runtime_error &e) {
        const std::string error = e.what();
        std::cout << "ERROR " << error << std::endl;
        if (stale) return error == "cache root changed before lock: " + root.path ? 0 : 6;
        if (operation == "reparse") return error == expected ? 0 : 6;
        if (operation != "reject" || expected.empty()) return 6;
        return error.size() > expected.size() &&
            error.compare(error.size() - expected.size(), expected.size(), expected) == 0
            ? 0 : 6;
    }
    return 7;
}
#endif
}

namespace bpapt {
bool parse_apt(FILE *file, Airports &a, std::string &error)
{
    ++apt_reads;
    bool ok = test_real_parse_apt(file, a, error);
    if (mode == "p0" && apt_reads == 1) pause("P0");
    return ok;
}
bool parse_cifp(FILE *file, CifpFacts &f, std::string &error)
{
    ++cifp_reads;
    return test_real_parse_cifp(file, f, error);
}
}

int main(int argc, char **argv)
{
    if (argc == 2 && std::string(argv[1]) == "path-tests") {
        path_tests();
        content_identity_tests();
#ifndef _WIN32
        using namespace bpapt::cache_detail;
        struct stat foreign = {};
        foreign.st_uid = geteuid() == 0 ? 1 : 0;
        foreign.st_mode = S_IFDIR | 0755;
        check_stat(foreign, CacheObject::shared_directory, "Output");
        const auto reject = [&](CacheObject role) {
            try {
                check_stat(foreign, role, "private");
            } catch (const std::runtime_error &e) {
                return std::string(e.what()) == "cache owner is not current user: private";
            }
            return false;
        };
        if (!reject(CacheObject::private_directory)) return 6;
        foreign.st_mode = S_IFREG | 0600;
        foreign.st_nlink = 1;
        if (!reject(CacheObject::file)) return 6;
        std::cout << "POSIX shared and private ownership policy passed" << std::endl;
#endif
        return 0;
    }
    if (argc == 2 && std::string(argv[1]) == "change-token") {
        using namespace bpapt::cache_detail;
        std::string path;
        assert(std::getline(std::cin, path));
        Metadata probed;
        assert(probe_file(path, probed));
        std::cout << probed.ctime << ' ' << probed.ctime_sub << std::endl;
        return 0;
    }
#if defined(_WIN32)
    if (argc == 4 && std::string(argv[1]) == "cache-files")
        return cache_files_test(argv[2], argv[3]);
    if (argc == 2 && std::string(argv[1]) == "owner-errors") {
        using namespace bpapt::cache_detail;
        const auto expect = [](DWORD result, bool has_owner, const char *message) {
            try {
                check_owner_result("test-path", result, has_owner, false);
            } catch (const std::runtime_error &e) {
                return std::string(e.what()) == message;
            }
            return false;
        };
        check_owner_result("test-path", ERROR_SUCCESS, true, true);
        if (!expect(ERROR_ACCESS_DENIED, false, "read cache owner: test-path (Windows error 5)") ||
            !expect(ERROR_SUCCESS, false, "missing cache owner SID: test-path") ||
            !expect(ERROR_SUCCESS, true, "cache owner is not current user: test-path")) return 6;
        return 0;
    }
    if (argc == 2 && (std::string(argv[1]) == "metadata-probe" ||
        std::string(argv[1]) == "metadata-probe-denied")) {
        using namespace bpapt::cache_detail;
        std::string path;
        assert(std::getline(std::cin, path));
        try {
            Metadata fast, probed;
            if (std::string(argv[1]) == "metadata-probe-denied") {
                SourceFile denied(path);
                return 4;
            }
            if (!probe_cifp_file(path, fast) || !probe_file(path, probed)) return 3;
            bool logical = fast.id.compare(0, 5, "cifp:") == 0;
            if (logical)
                assert(fast.size == probed.size && fast.mtime == probed.mtime);
            else
                assert(fast == probed);
            SourceFile opened(path);
            assert(probed == opened.metadata());
            opened.finish(false);
            std::cout << (logical ? "METADATA" : "HANDLE_FALLBACK") << std::endl;
            return 0;
        } catch (const std::runtime_error &e) {
            std::cout << "ERROR " << e.what() << std::endl;
            return 2;
        }
    }
#endif
    if (argc != 3) return 99;
    mode = argv[1];
    std::string root, error;
    if (!std::getline(std::cin, root)) return 99;
    auto tx = bpapt::prepare_cache(root, std::string(argv[2]) == "force",
        progress, nullptr, error);
    if (!tx) {
        std::cout << "ERROR " << error << std::endl;
        return 2;
    }
    std::cout << (tx->hit() ? "HIT " : "MISS ") << tx->key() << " "
        << tx->persistent_digest() << " " << apt_reads << " " << cifp_reads << " "
        << tx->image().airports.size() << " " << tx->image().ramps.size() << std::endl;
    for (const auto &a : tx->image().airports) {
        std::cout << "AIRPORT " << a.ident << ":";
        for (uint32_t i = 0; i < a.ramp_count; ++i)
            std::cout << tx->image().ramps[a.first_ramp + i].name << ";";
        std::cout << std::endl;
    }
    if (mode == "cancel") return 0;
    if (mode == "grant") {
        std::cout << "PAUSED GRANT" << std::endl;
        std::string command;
        if (!std::getline(std::cin, command) || command != "continue") return 0;
    }
    if (!tx->publish(mode == "no-auth" ? nullptr : authorize, nullptr, error)) {
        std::cout << "ERROR " << error << std::endl;
        return 3;
    }
    std::cout << "PUBLISHED" << std::endl;
    if (mode == "done") pause("DONE");
    return 0;
}

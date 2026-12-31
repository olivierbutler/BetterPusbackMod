/* CDDL-1.0; see the project's COPYING.
 * Independent implementation of checked source I/O and metadata probing.
 */
#ifndef BP_APT_SOURCE_IO_HPP
#define BP_APT_SOURCE_IO_HPP

#include <cstdio>
#include <cstdint>
#include <functional>
#include <string>

namespace bpapt {
namespace cache_detail {

constexpr size_t cache_limit = 256u * 1024 * 1024;
constexpr size_t query_limit = 128u * 1024 * 1024;
constexpr size_t airport_limit = 100000;
constexpr size_t ramp_limit = 2000000;
constexpr size_t source_limit = 1000000;
constexpr size_t path_limit = 65536;
constexpr size_t line_limit = 1024 * 1024;

struct Metadata {
    std::string id;
    uint64_t size = 0, mtime = 0, mtime_sub = 0, ctime = 0, ctime_sub = 0;
    bool operator==(const Metadata &o) const;
};

struct Root {
    std::string path, identity;
};

// Paths are native bytes on POSIX and strict UTF-8 at the Windows boundary.
std::string join(const std::string &base, const std::string &part);
std::string scenery_path(std::string path);
bool absolute_path(const std::string &path);
// Pure lexical classification of slash-normalized Windows scenery paths,
// also available to host-independent tests.
enum class WinPathKind {
    relative, rooted, unc, drive_absolute, drive_relative,
    extended_drive, extended_unc, unsupported_namespace
};
WinPathKind windows_path_kind(const std::string &path);
bool windows_legacy_prefix_possible(WinPathKind kind);
Root resolve_root(const std::string &path);
bool directory_exists(const std::string &path);
bool probe_directory(const std::string &path, Metadata &out);
bool probe_file(const std::string &path, Metadata &out);
// An active package must be reachable. Only its APT child may be absent.
bool probe_package_apt(const std::string &pack, Metadata &out, const char *unavailable);
bool probe_legacy_apt(const std::string &root, const std::string &pack, Metadata &out);
bool probe_cifp_file(const std::string &path, Metadata &out);
void enumerate(const std::string &path,
    const std::function<void(const std::string &)> &visit);

class SourceFile {
public:
    explicit SourceFile(const std::string &path);
    ~SourceFile();
    SourceFile(const SourceFile &) = delete;
    SourceFile &operator=(const SourceFile &) = delete;
    FILE *get() const { return file_; }
    const Metadata &metadata() const { return meta_; }
    void finish(bool require_eof);
private:
    std::string path_;
    Metadata meta_;
    FILE *file_ = nullptr;
};

// Bounded reads for INI and guard files; APT/CIFP parser owns its line limit.
bool read_line(FILE *file, std::string &line);
std::string trim(const std::string &s);
[[noreturn]] void fail(const std::string &message);

#ifdef _WIN32
std::wstring wide_path(const std::string &path);
std::string utf8(const std::wstring &s);
#endif

} // namespace cache_detail
} // namespace bpapt
#endif

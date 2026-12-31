/* CDDL-1.0; see the project's COPYING.
 * Independent BPB implementation; see source_io.hpp for provenance.
 */
#include "source_io.hpp"
#include <cerrno>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>
#ifdef _WIN32
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0602
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winioctl.h>
#include <fcntl.h>
#include <io.h>
#else
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cstdlib>
#if defined(__linux__)
#include <limits.h>
#endif
#endif

namespace bpapt {
namespace cache_detail {

void fail(const std::string &message) { throw std::runtime_error(message); }

bool Metadata::operator==(const Metadata &o) const
{
    return id == o.id && size == o.size && mtime == o.mtime &&
        mtime_sub == o.mtime_sub && ctime == o.ctime && ctime_sub == o.ctime_sub;
}

static void check_path(const std::string &p)
{
    if (p.empty() || p.size() > path_limit || p.find('\0') != std::string::npos)
        fail("invalid source path");
}

std::string join(const std::string &base, const std::string &part)
{
    std::string p = base + (base.back() == '/' ? "" : "/") + part;
    check_path(p);
    return p;
}

static bool drive_at(const std::string &p, size_t i)
{
    return p.size() >= i + 2 && p[i + 1] == ':' &&
        ((p[i] >= 'A' && p[i] <= 'Z') || (p[i] >= 'a' && p[i] <= 'z'));
}

WinPathKind windows_path_kind(const std::string &p)
{
    if (p.compare(0, 4, "//?/") == 0) {
        if (drive_at(p, 4) && p.size() >= 7 && p[6] == '/')
            return WinPathKind::extended_drive;
        if (p.size() >= 8 && (p[4] == 'U' || p[4] == 'u') &&
            (p[5] == 'N' || p[5] == 'n') && (p[6] == 'C' || p[6] == 'c') &&
            p[7] == '/') return WinPathKind::extended_unc;
        return WinPathKind::unsupported_namespace;
    }
    if (p.compare(0, 4, "//./") == 0) return WinPathKind::unsupported_namespace;
    if (drive_at(p, 0))
        return p.size() >= 3 && p[2] == '/' ?
            WinPathKind::drive_absolute : WinPathKind::drive_relative;
    if (p.compare(0, 2, "//") == 0) return WinPathKind::unc;
    if (!p.empty() && p[0] == '/') return WinPathKind::rooted;
    return WinPathKind::relative;
}

bool windows_legacy_prefix_possible(WinPathKind kind)
{
    return kind == WinPathKind::relative || kind == WinPathKind::rooted ||
        kind == WinPathKind::unc;
}

std::string scenery_path(std::string p)
{
    for (char &c : p)
        if (c == '\\') c = '/';
    WinPathKind kind = windows_path_kind(p);
    size_t min_size = kind == WinPathKind::extended_drive ? 7 :
        kind == WinPathKind::drive_absolute ? 3 : 1;
    while (p.size() > min_size && p.back() == '/') p.pop_back();
    check_path(p);
    return p;
}

bool absolute_path(const std::string &p)
{
    return !p.empty() && (p[0] == '/' ||
        (p.size() > 1 && p[1] == ':'));
}

static std::string parent(const std::string &p)
{
#ifdef _WIN32
    const std::string normalized = scenery_path(p);
    WinPathKind kind = windows_path_kind(normalized);
    if ((kind == WinPathKind::drive_absolute && normalized.size() == 3) ||
        (kind == WinPathKind::extended_drive && normalized.size() == 7))
        return normalized;
    if (kind == WinPathKind::unc || kind == WinPathKind::extended_unc) {
        size_t server_end = normalized.find('/', kind == WinPathKind::unc ? 2 : 8);
        if (server_end == std::string::npos ||
            normalized.find('/', server_end + 1) == std::string::npos)
            return normalized;
    }
    size_t i = normalized.find_last_of('/');
    if (i == std::string::npos) return ".";
    if (i == 0) return "/";
    std::string result = normalized.substr(0, i);
    if (result.back() == ':') result += '/';
    return result;
#else
    size_t i = p.find_last_of('/');
    if (i == std::string::npos) return ".";
    if (i == 0) return "/";
    return p.substr(0, i);
#endif
}

static std::string hex_id(uint64_t a, uint64_t b)
{
    static const char digits[] = "0123456789abcdef";
    std::string result;
    for (uint64_t v : {a, b})
        for (int i = 60; i >= 0; i -= 4)
            result += digits[(v >> i) & 15];
    return result;
}

#ifdef _WIN32
static void win_error(const char *operation, DWORD code = GetLastError())
{
    fail(std::string(operation) + " (Windows error " + std::to_string(code) + ")");
}

static std::wstring wide(const std::string &s)
{
    check_path(s);
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(),
        static_cast<int>(s.size()), nullptr, 0);
    if (!n) win_error("invalid UTF-8 path");
    std::wstring w(n, L'\0');
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(),
        static_cast<int>(s.size()), &w[0], n)) win_error("path conversion");
    for (wchar_t &c : w) if (c == L'/') c = L'\\';
    return w;
}

std::string utf8(const std::wstring &w)
{
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, w.data(),
        static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (!n) win_error("invalid native pathname");
    std::string s(n, '\0');
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, w.data(),
        static_cast<int>(w.size()), &s[0], n, nullptr, nullptr))
        win_error("native pathname conversion");
    return s;
}

std::wstring wide_path(const std::string &p)
{
    std::string normalized = scenery_path(p);
    WinPathKind kind = windows_path_kind(normalized);
    if (kind == WinPathKind::unsupported_namespace || kind == WinPathKind::drive_relative)
        fail("unsupported Windows pathname");
    std::wstring w = wide(normalized);
    if (kind == WinPathKind::extended_unc)
        w = L"\\\\" + w.substr(8);
    else if (kind == WinPathKind::extended_drive)
        w = w.substr(4);
    if (w.compare(0, 4, L"\\\\.\\") == 0) fail("device pathname unsupported");
    DWORD n = GetFullPathNameW(w.c_str(), 0, nullptr, nullptr);
    if (!n || n > path_limit) win_error("absolute pathname");
    std::vector<wchar_t> b(n);
    DWORD used = GetFullPathNameW(w.c_str(), n, b.data(), nullptr);
    if (!used || used >= n) win_error("absolute pathname");
    w.assign(b.data(), used);
    if (w.compare(0, 2, L"\\\\") == 0)
        return L"\\\\?\\UNC\\" + w.substr(2);
    return L"\\\\?\\" + w;
}

struct Native {
    HANDLE h;
    explicit Native(HANDLE handle) : h(handle) {}
    ~Native() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
    Native(const Native &) = delete;
    void close() {
        HANDLE x = h; h = INVALID_HANDLE_VALUE;
        if (!CloseHandle(x)) win_error("close source");
    }
};

static HANDLE open_native(const std::string &p, bool dir, bool nofollow = false)
{
    return CreateFileW(wide_path(p).c_str(),
        dir ? FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES : GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS |
        (nofollow ? FILE_FLAG_OPEN_REPARSE_POINT : 0), nullptr);
}

static Metadata win_metadata(uint64_t volume, const FILE_ID_128 &id,
    uint64_t size, uint64_t mtime, uint64_t ctime)
{
    uint64_t a = 0, b = 0;
    for (unsigned i = 0; i < 8; ++i) {
        a |= uint64_t(id.Identifier[i]) << (8 * i);
        b |= uint64_t(id.Identifier[i + 8]) << (8 * i);
    }
    if (!a && !b) fail("unavailable source file identity");
    Metadata m;
    m.id = "win:" + hex_id(volume, a) + hex_id(b, 0);
    m.size = size;
    m.mtime = mtime;
    m.ctime = ctime;
    if (!m.ctime) fail("unavailable source metadata");
    return m;
}

static Metadata metadata(HANDLE h, bool dir)
{
    FILE_BASIC_INFO basic;
    FILE_STANDARD_INFO standard;
    FILE_ID_INFO id;
    if (GetFileType(h) != FILE_TYPE_DISK ||
        !GetFileInformationByHandleEx(h, FileBasicInfo, &basic, sizeof(basic)) ||
        !GetFileInformationByHandleEx(h, FileStandardInfo, &standard, sizeof(standard)) ||
        !GetFileInformationByHandleEx(h, FileIdInfo, &id, sizeof(id)))
        win_error("source identity/metadata");
    if (!!standard.Directory != dir || standard.DeletePending)
        fail("unexpected source type");
    return win_metadata(id.VolumeSerialNumber, id.FileId,
        dir ? 0 : static_cast<uint64_t>(standard.EndOfFile.QuadPart),
        basic.LastWriteTime.QuadPart, basic.ChangeTime.QuadPart);
}


static bool absent(const std::string &p, DWORD error)
{
    if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND)
        win_error("open source", error);
    Native link(open_native(p, true, true));
    if (link.h != INVALID_HANDLE_VALUE) fail("unresolved source target");
    DWORD e = GetLastError();
    if (e != ERROR_FILE_NOT_FOUND && e != ERROR_PATH_NOT_FOUND)
        win_error("inspect missing source", e);
    std::string up = parent(p);
    if (up == scenery_path(p) || up.empty()) fail("unavailable source root");
    directory_exists(up);
    return true;
}

static bool inspect(const std::string &p, bool dir, Metadata &m, bool required = false)
{
    Native h(open_native(p, dir));
    if (h.h == INVALID_HANDLE_VALUE) {
        DWORD error = GetLastError();
        if (required) win_error("open scenery apt.dat", error);
        return !absent(p, error);
    }
    m = metadata(h.h, dir);
    h.close();
    return true;
}

Root resolve_root(const std::string &p)
{
    Native h(open_native(p, true));
    if (h.h == INVALID_HANDLE_VALUE) win_error("open simulator root");
    auto m = metadata(h.h, true);
    DWORD n = GetFinalPathNameByHandleW(h.h, nullptr, 0, FILE_NAME_NORMALIZED);
    if (!n || n > path_limit) win_error("resolve simulator root");
    std::vector<wchar_t> b(n);
    DWORD used = GetFinalPathNameByHandleW(h.h, b.data(), n, FILE_NAME_NORMALIZED);
    if (!used || used >= n) win_error("resolve simulator root");
    Root r{utf8(std::wstring(b.data(), used)), m.id};
    for (char &c : r.path) if (c == '\\') c = '/';
    check_path(r.path);
    h.close();
    return r;
}

void enumerate(const std::string &p,
    const std::function<void(const std::string &)> &visit)
{
    Metadata before, after;
    if (!inspect(p, true, before)) fail("missing directory during enumeration");
    WIN32_FIND_DATAW data;
    HANDLE search = FindFirstFileW(wide_path(join(p, "*")).c_str(), &data);
    if (search == INVALID_HANDLE_VALUE) {
        if (GetLastError() != ERROR_FILE_NOT_FOUND) win_error("enumerate source directory");
    } else {
        try {
            do {
                std::string name = utf8(data.cFileName);
                if (name != "." && name != "..") visit(name);
            } while (FindNextFileW(search, &data));
            if (GetLastError() != ERROR_NO_MORE_FILES) win_error("enumerate source directory");
        } catch (...) { FindClose(search); throw; }
        if (!FindClose(search)) win_error("close directory enumeration");
    }
    if (!inspect(p, true, after) || !(before == after))
        fail("RETRY: directory changed during enumeration");
}

SourceFile::SourceFile(const std::string &p) : path_(p)
{
    Native h(open_native(p, false));
    if (h.h == INVALID_HANDLE_VALUE) win_error("open source for reading");
    meta_ = cache_detail::metadata(h.h, false);
    int fd = _open_osfhandle(reinterpret_cast<intptr_t>(h.h), _O_RDONLY | _O_BINARY);
    if (fd < 0) fail("source descriptor conversion");
    h.h = INVALID_HANDLE_VALUE;
    file_ = _fdopen(fd, "rb");
    if (!file_) { _close(fd); fail("source stream conversion"); }
}

static Metadata stream_metadata(FILE *f)
{
    return metadata(reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(f))), false);
}

#else
static void posix_error(const char *operation, int code = errno)
{
    fail(std::string(operation) + ": " + std::strerror(code));
}

struct Native {
    int fd;
    explicit Native(int descriptor) : fd(descriptor) {}
    ~Native() { if (fd >= 0) close(fd); }
    Native(const Native &) = delete;
    void finish() {
        int x = fd; fd = -1;
        if (close(x)) posix_error("close source");
    }
};

static Metadata metadata(const struct stat &s, bool dir)
{
    if (dir ? !S_ISDIR(s.st_mode) : !S_ISREG(s.st_mode))
        fail("unexpected source type");
    Metadata m;
    m.id = "posix:" + hex_id(s.st_dev, s.st_ino);
    m.size = dir ? 0 : static_cast<uint64_t>(s.st_size);
#ifdef __APPLE__
    m.mtime = s.st_mtimespec.tv_sec; m.mtime_sub = s.st_mtimespec.tv_nsec;
    m.ctime = s.st_ctimespec.tv_sec; m.ctime_sub = s.st_ctimespec.tv_nsec;
#else
    m.mtime = s.st_mtim.tv_sec; m.mtime_sub = s.st_mtim.tv_nsec;
    m.ctime = s.st_ctim.tv_sec; m.ctime_sub = s.st_ctim.tv_nsec;
#endif
    return m;
}

static Metadata metadata(int fd, bool dir)
{
    struct stat s;
    if (fstat(fd, &s)) posix_error("source metadata");
    return metadata(s, dir);
}

static bool absent(const std::string &p, int error)
{
    if (error != ENOENT) posix_error("open source", error);
    struct stat s;
    if (lstat(p.c_str(), &s) == 0) fail("unresolved source target");
    if (errno != ENOENT) posix_error("inspect missing source");
    std::string up = parent(p);
    if (up == p) fail("unavailable source root");
    directory_exists(up);
    return true;
}

static bool inspect(const std::string &p, bool dir, Metadata &m, bool required = false)
{
    check_path(p);
    if (!dir) {
        // Metadata-only probes must not open every CIFP file on a cache hit.
        // Actual reads are still sealed against the descriptor in SourceFile.
        // An open-only failure (e.g. a temporary write lease) is not tested
        // by this probe; unchanged cached facts do not require a content read.
        struct stat s;
        if (stat(p.c_str(), &s)) {
            if (required) posix_error("inspect scenery apt.dat");
            return !absent(p, errno);
        }
        m = metadata(s, false);
        if (faccessat(AT_FDCWD, p.c_str(), R_OK, AT_EACCESS)) {
            if (errno == ENOENT) fail("RETRY: source disappeared during metadata probe");
            posix_error("source read access");
        }
        return true;
    }
    Native h(open(p.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK |
        (dir ? O_DIRECTORY : 0)));
    if (h.fd < 0) return !absent(p, errno);
    m = metadata(h.fd, dir);
    h.finish();
    return true;
}

Root resolve_root(const std::string &p)
{
    check_path(p);
#if defined(__linux__)
    // An unversioned plugin import may bind to glibc's pre-2.3 realpath.
    char buffer[PATH_MAX];
    if (!realpath(p.c_str(), buffer)) posix_error("resolve simulator root");
    std::string path(buffer);
#else
    char *resolved = realpath(p.c_str(), nullptr);
    if (!resolved) posix_error("resolve simulator root");
    std::string path(resolved);
    free(resolved);
#endif
    Metadata m;
    if (!inspect(path, true, m)) fail("missing simulator root");
    return Root{path, m.id};
}

void enumerate(const std::string &p,
    const std::function<void(const std::string &)> &visit)
{
    DIR *d = opendir(p.c_str());
    if (!d) posix_error("open source directory");
    Metadata before;
    try {
        before = metadata(dirfd(d), true);
        for (;;) {
            errno = 0;
            dirent *entry = readdir(d);
            if (!entry) {
                if (errno) posix_error("enumerate source directory");
                break;
            }
            std::string name(entry->d_name);
            if (name != "." && name != "..") visit(name);
        }
        if (!(metadata(dirfd(d), true) == before))
            fail("RETRY: directory changed during enumeration");
    } catch (...) { closedir(d); throw; }
    if (closedir(d)) posix_error("close source directory");
    Metadata after;
    if (!inspect(p, true, after) || !(before == after))
        fail("RETRY: directory replaced during enumeration");
}

SourceFile::SourceFile(const std::string &p) : path_(p)
{
    check_path(p);
    Native h(open(p.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK));
    if (h.fd < 0) posix_error("open source for reading");
    meta_ = cache_detail::metadata(h.fd, false);
    file_ = fdopen(h.fd, "rb");
    if (!file_) posix_error("source stream conversion");
    h.fd = -1;
}

static Metadata stream_metadata(FILE *f) { return metadata(fileno(f), false); }
#endif

bool directory_exists(const std::string &p)
{
    Metadata ignored;
    return probe_directory(p, ignored);
}

bool probe_directory(const std::string &p, Metadata &out)
{
    return inspect(p, true, out);
}

bool probe_file(const std::string &p, Metadata &out)
{
    return inspect(p, false, out);
}

namespace {

// Keep package reachability separate from source identity. In particular,
// absent() walks parents with the strict FileIdInfo probe on Windows.
[[noreturn]] void package_changed(const std::string &path)
{
    fail("RETRY: scenery directory unavailable or changed: " + path);
}

#ifdef _WIN32
using Handle = std::unique_ptr<Native>;

Handle open_package_dir(const std::wstring &path, bool nofollow, bool shared_delete = false,
    bool list = true)
{
    Handle dir(new Native(CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES |
        (list ? FILE_LIST_DIRECTORY : 0),
        FILE_SHARE_READ | FILE_SHARE_WRITE | (shared_delete ? FILE_SHARE_DELETE : 0),
        nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS |
        (nofollow ? FILE_FLAG_OPEN_REPARSE_POINT : 0), nullptr)));
    if (dir->h == INVALID_HANDLE_VALUE) win_error("open scenery directory");
    return dir;
}

FILE_BASIC_INFO package_info(HANDLE h)
{
    FILE_BASIC_INFO basic;
    FILE_STANDARD_INFO standard;
    if (GetFileType(h) != FILE_TYPE_DISK ||
        !GetFileInformationByHandleEx(h, FileStandardInfo, &standard, sizeof(standard)) ||
        !GetFileInformationByHandleEx(h, FileBasicInfo, &basic, sizeof(basic)))
        win_error("inspect scenery directory");
    if (!standard.Directory || standard.DeletePending ||
        (basic.FileAttributes & FILE_ATTRIBUTE_OFFLINE))
        fail("unavailable scenery directory");
    return basic;
}

std::wstring target_path(HANDLE h, DWORD format)
{
    std::vector<wchar_t> text(32768);
    DWORD n = GetFinalPathNameByHandleW(h, text.data(), DWORD(text.size()), format);
    if (!n || n >= text.size()) win_error("resolve scenery directory");
    return std::wstring(text.data(), n);
}

std::vector<unsigned char> reparse_data(HANDLE h)
{
    std::vector<unsigned char> bytes(MAXIMUM_REPARSE_DATA_BUFFER_SIZE);
    DWORD n = 0;
    if (!DeviceIoControl(h, FSCTL_GET_REPARSE_POINT, nullptr, 0,
            bytes.data(), DWORD(bytes.size()), &n, nullptr) || n < 8)
        win_error("read scenery link");
    bytes.resize(n);
    return bytes;
}

// A mounted volume can already hold delete access to the mount point.
// Only its link may share deletion, never the directory behind it.
Handle guard_component(const std::wstring &path, bool list)
{
    HANDLE h = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES | (list ? FILE_LIST_DIRECTORY : 0),
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (h != INVALID_HANDLE_VALUE) return Handle(new Native(h));
    DWORD error = GetLastError();
    if (error != ERROR_SHARING_VIOLATION) win_error("guard scenery component", error);
    Handle link = open_package_dir(path, true, true, list);
    FILE_ATTRIBUTE_TAG_INFO tag;
    if (!GetFileInformationByHandleEx(link->h, FileAttributeTagInfo, &tag, sizeof(tag)) ||
        tag.ReparseTag != IO_REPARSE_TAG_MOUNT_POINT ||
        target_path(open_package_dir(path, false, false, list)->h, VOLUME_NAME_NONE) != L"\\")
        win_error("guard scenery component", error);
    return link;
}

class PackageDir {
    std::wstring native_;
    std::vector<Handle> guards_;
    std::vector<std::pair<std::wstring, std::vector<unsigned char>>> links_;
    Handle dir_;
    FILE_BASIC_INFO initial_;
    std::wstring target_;

    void guard_path()
    {
        size_t start = 7; // Skip the extended drive root.
        if (native_.compare(0, 8, L"\\\\?\\UNC\\") == 0) {
            size_t server = native_.find(L'\\', 8);
            if (server == std::wstring::npos) package_changed(path);
            size_t share = native_.find(L'\\', server + 1);
            if (share == std::wstring::npos) return;
            start = share + 1;
        }
        for (size_t i = start; i <= native_.size(); ++i) {
            if (i != native_.size() && native_[i] != L'\\') continue;
            auto part = native_.substr(0, i);
            // Traversal does not imply permission to list a parent directory.
            if (i != native_.size()) {
                DWORD attributes = GetFileAttributesW(part.c_str());
                if (attributes == INVALID_FILE_ATTRIBUTES) win_error("inspect scenery parent");
                if (!(attributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
            }
            auto guard = guard_component(part, i == native_.size());
            if (package_info(guard->h).FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
                links_.emplace_back(part, reparse_data(guard->h));
            guards_.push_back(std::move(guard));
        }
    }

    bool find_child(const std::wstring &child) const
    {
        WIN32_FIND_DATAW data;
        HANDLE search = FindFirstFileW(child.c_str(), &data);
        if (search == INVALID_HANDLE_VALUE) {
            DWORD error = GetLastError();
            if (error != ERROR_FILE_NOT_FOUND) win_error("find scenery child", error);
            return false;
        }
        if (!FindClose(search)) win_error("close scenery search");
        if (data.dwFileAttributes & FILE_ATTRIBUTE_OFFLINE) package_changed(path);
        return true;
    }

public:
    const std::string path;
    explicit PackageDir(const std::string &p, const PackageDir * = nullptr)
        : native_(wide_path(p)), path(p)
    {
        guard_path();
        dir_ = open_package_dir(native_, false);
        initial_ = package_info(dir_->h);
        if (!links_.empty()) target_ = target_path(dir_->h, VOLUME_NAME_NT);
    }

    void verify() const
    {
        auto current = open_package_dir(native_, false);
        auto held = package_info(dir_->h);
        auto now = package_info(current->h);
        if ((!target_.empty() && target_path(current->h, VOLUME_NAME_NT) != target_) ||
            held.ChangeTime.QuadPart != initial_.ChangeTime.QuadPart ||
            now.ChangeTime.QuadPart != initial_.ChangeTime.QuadPart ||
            now.CreationTime.QuadPart != initial_.CreationTime.QuadPart ||
            now.LastWriteTime.QuadPart != initial_.LastWriteTime.QuadPart)
            package_changed(path);
        for (const auto &link : links_) {
            auto raw = open_package_dir(link.first, true, true, false);
            if (reparse_data(raw->h) != link.second) package_changed(path);
        }
    }

    bool child(const std::string &name) const
    {
        const auto candidate = join(path, name);
        const auto native = wide_path(candidate);
        if (find_child(native)) return true;
        Native raw(open_native(candidate, true, true));
        if (raw.h != INVALID_HANDLE_VALUE) package_changed(candidate);
        DWORD error = GetLastError();
        if (error != ERROR_FILE_NOT_FOUND) win_error("inspect missing scenery child", error);
        verify();
        if (find_child(native)) package_changed(candidate);
        verify();
        return false;
    }
};
#else
class PackageDir {
    Native dir_;
    Metadata initial_;
public:
    const std::string path;
    explicit PackageDir(const std::string &p, const PackageDir *parent = nullptr)
        : dir_(openat(parent ? parent->dir_.fd : AT_FDCWD,
              parent ? p.c_str() + parent->path.size() + (parent->path.back() == '/' ? 0 : 1)
                     : p.c_str(),
              O_DIRECTORY | O_RDONLY | O_NONBLOCK | O_CLOEXEC)), path(p)
    {
        if (dir_.fd < 0) {
            int error = errno;
            struct stat s;
            if (error == ENOENT && !lstat(p.c_str(), &s)) fail("unresolved source target");
            posix_error("open scenery directory", error);
        }
        initial_ = metadata(dir_.fd, true);
        if (faccessat(dir_.fd, ".", R_OK | X_OK, AT_EACCESS))
            posix_error("access scenery directory");
    }

    void verify() const
    {
        struct stat s;
        if (stat(path.c_str(), &s) || !(metadata(s, true) == initial_) ||
            faccessat(dir_.fd, ".", R_OK | X_OK, AT_EACCESS))
            package_changed(path);
    }

    bool child(const std::string &name) const
    {
        struct stat s;
        if (!fstatat(dir_.fd, name.c_str(), &s, AT_SYMLINK_NOFOLLOW)) return true;
        if (errno != ENOENT) posix_error("inspect scenery child");
        verify();
        return false;
    }
};
#endif

bool package_apt(const PackageDir &pack, Metadata &out)
{
    if (!pack.child("Earth nav data")) return false;
    PackageDir earth(join(pack.path, "Earth nav data"), &pack);
    bool present = earth.child("apt.dat");
    if (present) inspect(join(earth.path, "apt.dat"), false, out, true);
    earth.verify();
    pack.verify();
    return present;
}

} // namespace

bool probe_package_apt(const std::string &pack, Metadata &out, const char *unavailable)
{
    std::unique_ptr<PackageDir> dir;
    try {
        dir.reset(new PackageDir(pack));
    } catch (const std::runtime_error &e) {
        fail(std::string(unavailable) + ": " + pack + ": " + e.what());
    }
    return package_apt(*dir, out);
}

bool probe_legacy_apt(const std::string &root, const std::string &pack, Metadata &out)
{
    // The historical root-prefixed path is optional, unlike the actual pack.
#ifdef _WIN32
    // Normalize the entire path before testing for a missing component.
    const auto full = wide_path(join(root, pack));
    const auto base = wide_path(root);
    // A reachable legacy pack needs traversal, not listing, on its ancestors.
    // Only walk components to establish where an optional path is missing.
    if (GetFileAttributesW(full.c_str()) != INVALID_FILE_ATTRIBUTES)
        return package_apt(PackageDir(join(root, pack)), out);
    DWORD error = GetLastError();
    if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND)
        win_error("inspect legacy scenery pack", error);
    if (full == base) return package_apt(PackageDir(root), out);
    auto prefix = base + (base.back() == L'\\' ? L"" : L"\\");
    if (full.compare(0, prefix.size(), prefix) != 0)
        fail("legacy scenery path outside simulator root");
    const auto relative = scenery_path(utf8(full.substr(prefix.size())));
#else
    const auto &relative = pack;
#endif
    std::unique_ptr<PackageDir> dir(new PackageDir(root));
    size_t pos = 0;
    while (pos < relative.size()) {
        size_t slash = relative.find('/', pos);
        auto part = relative.substr(pos, slash - pos);
        if (!part.empty() && part != ".") {
            if (part != ".." && !dir->child(part)) return false;
            std::unique_ptr<PackageDir> next(new PackageDir(join(dir->path, part), dir.get()));
            dir->verify();
            dir.swap(next);
        }
        if (slash == std::string::npos) break;
        pos = slash + 1;
    }
    return package_apt(*dir, out);
}

bool probe_cifp_file(const std::string &p, Metadata &out)
{
#ifdef _WIN32
    // CIFP selection is by provider and filename. Like the Zibo cache,
    // use size and write time without opening every regular source on HIT.
    WIN32_FILE_ATTRIBUTE_DATA attrs{};
    constexpr DWORD special = FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT |
        FILE_ATTRIBUTE_DEVICE | FILE_ATTRIBUTE_OFFLINE;
    if (GetFileAttributesExW(wide_path(p).c_str(), GetFileExInfoStandard, &attrs) &&
        !(attrs.dwFileAttributes & special)) {
        out = Metadata();
        out.id = "cifp:" + p.substr(p.find_last_of('/') + 1);
        out.size = (uint64_t(attrs.nFileSizeHigh) << 32) | attrs.nFileSizeLow;
        out.mtime = (uint64_t(attrs.ftLastWriteTime.dwHighDateTime) << 32) |
            attrs.ftLastWriteTime.dwLowDateTime;
        if (out.mtime) return true;
    }
#endif
    return probe_file(p, out);
}

SourceFile::~SourceFile() { if (file_) fclose(file_); }

void SourceFile::finish(bool require_eof)
{
    bool read_failed = ferror(file_) || (require_eof && !feof(file_));
    if (!(stream_metadata(file_) == meta_)) fail("RETRY: source changed while reading");
    FILE *f = file_;
    file_ = nullptr;
    if (fclose(f)) fail("source close failed");
    Metadata actual;
    bool present;
    try {
        present = probe_file(path_, actual);
    } catch (const std::runtime_error &e) {
        fail(std::string("RETRY: source became unavailable while reading: ") + e.what());
    }
    if (!present || !(actual == meta_))
        fail("RETRY: source replaced while reading");
    if (read_failed) fail("source read incomplete or failed");
}

bool read_line(FILE *file, std::string &line)
{
    line.clear();
    int c;
    while ((c = fgetc(file)) != EOF) {
        if (c == '\n') return true;
        if (line.size() == line_limit) fail("source line exceeds limit");
        if (!c) fail("NUL in source control line");
        line.push_back(static_cast<char>(c));
    }
    if (ferror(file)) fail("source read failed");
    return !line.empty();
}

std::string trim(const std::string &s)
{
    size_t start = s.find_first_not_of(" \t\r\n\v\f");
    if (start == std::string::npos) return "";
    return s.substr(start, s.find_last_not_of(" \t\r\n\v\f") - start + 1);
}

} // namespace cache_detail
} // namespace bpapt

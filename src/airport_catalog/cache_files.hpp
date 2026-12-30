/* CDDL-1.0; see the project's COPYING.
 * Independent transactional file operations.
 */
#ifndef BP_APT_CACHE_FILES_HPP
#define BP_APT_CACHE_FILES_HPP

#include "source_io.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <vector>
#ifdef _WIN32
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0602
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <aclapi.h>
#else
#include <cerrno>
#include <dirent.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace bpapt {
namespace cache_detail {

using Bytes = std::vector<uint8_t>;

inline std::string hex_number(uint64_t n)
{
    const char *digits = "0123456789abcdef";
    std::string s(16, '0');
    for (int i = 15; i >= 0; --i) { s[i] = digits[n & 15]; n >>= 4; }
    return s;
}

inline bool temp_name(const std::string &name)
{
    if (name.size() != 45 || name.compare(0, 12, "catalog.tmp.") || name[28] != '.')
        return false;
    for (size_t i = 12; i < name.size(); ++i)
        if (i != 28 && std::strchr("0123456789abcdef", name[i]) == nullptr)
            return false;
    return true;
}

#ifdef _WIN32

inline void cache_os_error(const std::string &what, DWORD e = GetLastError())
{
    fail(std::string(what) + " (Windows error " + std::to_string(e) + ")");
}

struct FileToken {
    FILE_ID_INFO id = {};
    FILE_BASIC_INFO info = {};
    uint64_t size = 0;
    bool exists = false;
    std::string identity() const {
        uint64_t a = 0, b = 0;
        for (unsigned i = 0; i < 8; ++i) {
            a |= uint64_t(id.FileId.Identifier[i]) << (8 * i);
            b |= uint64_t(id.FileId.Identifier[i + 8]) << (8 * i);
        }
        return "win:" + hex_number(id.VolumeSerialNumber) + hex_number(a) +
            hex_number(b) + hex_number(0);
    }
    bool operator==(const FileToken &o) const {
        return exists == o.exists && (!exists ||
            (id.VolumeSerialNumber == o.id.VolumeSerialNumber &&
             !std::memcmp(id.FileId.Identifier, o.id.FileId.Identifier, 16) &&
             info.LastWriteTime.QuadPart == o.info.LastWriteTime.QuadPart &&
             info.ChangeTime.QuadPart == o.info.ChangeTime.QuadPart && size == o.size));
    }
};

class CacheHandle {
public:
    HANDLE h = INVALID_HANDLE_VALUE;
    CacheHandle() = default;
    explicit CacheHandle(HANDLE value) : h(value) {}
    ~CacheHandle() { if (valid()) CloseHandle(h); }
    CacheHandle(const CacheHandle &) = delete;
    CacheHandle &operator=(const CacheHandle &) = delete;
    CacheHandle(CacheHandle &&other) : h(other.h) { other.h = INVALID_HANDLE_VALUE; }
    CacheHandle &operator=(CacheHandle &&other) {
        if (valid()) CloseHandle(h);
        h = other.h; other.h = INVALID_HANDLE_VALUE; return *this;
    }
    bool valid() const { return h != INVALID_HANDLE_VALUE; }
    void finish() {
        HANDLE x = h; h = INVALID_HANDLE_VALUE;
        if (!CloseHandle(x)) cache_os_error("close cache file");
    }
};

inline void check_owner_result(const std::string &path, DWORD result, bool has_owner, bool same)
{
    if (result != ERROR_SUCCESS) cache_os_error("read cache owner: " + path, result);
    if (!has_owner) fail("missing cache owner SID: " + path);
    if (!same) fail("cache owner is not current user: " + path);
}

inline void check_owner(HANDLE h, const std::string &path)
{
    HANDLE raw;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw)) {
        DWORD e = GetLastError();
        cache_os_error("open owner token: " + path, e);
    }
    CacheHandle token(raw);
    DWORD size = 0;
    if (!GetTokenInformation(token.h, TokenUser, nullptr, 0, &size)) {
        DWORD e = GetLastError();
        if (e != ERROR_INSUFFICIENT_BUFFER)
            cache_os_error("query owner token size: " + path, e);
    }
    if (!size || size > 65536) fail("invalid owner token size: " + path);
    std::vector<uint8_t> user(size);
    if (!GetTokenInformation(token.h, TokenUser, user.data(), size, &size)) {
        DWORD e = GetLastError();
        cache_os_error("read owner token: " + path, e);
    }
    PSID owner = nullptr;
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    DWORD result = GetSecurityInfo(h, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION,
        &owner, nullptr, nullptr, nullptr, &descriptor);
    const bool has_owner = result == ERROR_SUCCESS && owner != nullptr;
    const bool same = has_owner && EqualSid(owner, reinterpret_cast<TOKEN_USER *>(user.data())->User.Sid);
    if (descriptor) LocalFree(descriptor);
    check_owner_result(path, result, has_owner, same);
}

inline FileToken file_token(HANDLE h, const std::string &path, bool directory, bool owner = true)
{
    FileToken result;
    BY_HANDLE_FILE_INFORMATION b;
    FILE_STANDARD_INFO s;
    if (GetFileType(h) != FILE_TYPE_DISK) fail("not a disk cache object: " + path);
    if (!GetFileInformationByHandle(h, &b) ||
        !GetFileInformationByHandleEx(h, FileBasicInfo, &result.info, sizeof(result.info)) ||
        !GetFileInformationByHandleEx(h, FileIdInfo, &result.id, sizeof(result.id)) ||
        !GetFileInformationByHandleEx(h, FileStandardInfo, &s, sizeof(s))) {
        DWORD e = GetLastError();
        cache_os_error("inspect cache object: " + path, e);
    }
    if (!!s.Directory != directory || s.DeletePending ||
        (b.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
        (!directory && s.NumberOfLinks != 1))
        fail("unsafe cache object (type, hardlink or reparse point): " + path);
    if (owner) check_owner(h, path);
    result.exists = true;
    result.size = s.EndOfFile.QuadPart;
    return result;
}

class CacheFiles {
    std::string dir_, pending_;
    std::vector<CacheHandle> dirs_;
    CacheHandle lock_;
    FileToken active_, candidate_;

    std::wstring path(const std::string &name) const { return wide_path(join(dir_, name)); }
    CacheHandle open_file(const std::string &name, DWORD access, DWORD creation,
        bool optional = false) const {
        const auto native = path(name);
        CacheHandle h(CreateFileW(native.c_str(), access | READ_CONTROL,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, creation,
            FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr));
        if (!h.valid()) {
            DWORD e = GetLastError();
            if (optional && e == ERROR_FILE_NOT_FOUND) return h;
            cache_os_error("open cache file: " + join(dir_, name), e);
        }
        file_token(h.h, join(dir_, name), false);
        return h;
    }
    FileToken token(const std::string &name) const {
        auto h = open_file(name, GENERIC_READ, OPEN_EXISTING, true);
        if (!h.valid()) return FileToken();
        FileToken t = file_token(h.h, join(dir_, name), false);
        h.finish();
        return t;
    }
    Bytes read(const std::string &name, FileToken &t, bool optional) const {
        auto h = open_file(name, GENERIC_READ, OPEN_EXISTING, optional);
        if (!h.valid()) { t = FileToken(); return {}; }
        t = file_token(h.h, join(dir_, name), false);
        if (t.size > cache_limit) { h.finish(); return {}; }
        Bytes b(static_cast<size_t>(t.size));
        size_t pos = 0;
        while (pos < b.size()) {
            DWORD got;
            DWORD want = static_cast<DWORD>(std::min<size_t>(b.size() - pos, 65536));
            if (!ReadFile(h.h, b.data() + pos, want, &got, nullptr) || !got)
                cache_os_error("read cache file");
            pos += got;
        }
        uint8_t extra;
        DWORD got;
        if (!ReadFile(h.h, &extra, 1, &got, nullptr) || got ||
            !(file_token(h.h, join(dir_, name), false) == t)) fail("cache changed while reading");
        h.finish();
        return b;
    }
    void cleanup() {
        WIN32_FIND_DATAW data;
        HANDLE find = FindFirstFileW(path("catalog.tmp.*").c_str(), &data);
        if (find == INVALID_HANDLE_VALUE) {
            if (GetLastError() == ERROR_FILE_NOT_FOUND) return;
            cache_os_error("list orphan cache candidates");
        }
        try {
            size_t examined = 0, removed = 0;
            do {
                if (++examined > 1024 || removed >= 64) break;
                std::string name = utf8(data.cFileName);
                if (temp_name(name)) {
                    if (token(name).exists && !DeleteFileW(path(name).c_str()))
                        cache_os_error("remove orphan candidate");
                    ++removed;
                }
            } while (FindNextFileW(find, &data));
            if (examined <= 1024 && removed < 64 &&
                GetLastError() != ERROR_NO_MORE_FILES) cache_os_error("list orphan candidates");
        } catch (...) { FindClose(find); throw; }
        if (!FindClose(find)) cache_os_error("close orphan search");
    }
public:
    explicit CacheFiles(const Root &root) : dir_(root.path) {
        // Hold non-delete-shared directory handles for the whole transaction.
        // The root has already been resolved through any installation alias.
        enum class Directory { root, shared, private_cache };
        auto open_directory = [&](bool owner) {
            DWORD access = FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES;
            if (owner) access |= READ_CONTROL;
            const auto native = wide_path(dir_);
            CacheHandle h(CreateFileW(native.c_str(),
                access,
                FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
            if (!h.valid()) {
                DWORD e = GetLastError();
                cache_os_error("open cache directory: " + dir_, e);
            }
            return h;
        };
        auto hold = [&](Directory role) {
            const bool owner = role == Directory::private_cache;
            auto h = open_directory(owner);
            auto t = file_token(h.h, dir_, true, owner);
            if (role == Directory::root && t.identity() != root.identity)
                fail("cache root changed before lock: " + dir_);
            dirs_.push_back(std::move(h));
            return t.identity();
        };
        auto create = [&](const char *name, Directory role) {
            // An empty directory can acquire a reparse point in place even
            // while its handle is held. Recheck the parent around creation.
            const auto parent = dir_;
            const auto parent_handle = dirs_.back().h;
            file_token(parent_handle, parent, true, false);
            dir_ = join(dir_, name);
            const auto native = wide_path(dir_);
            if (!CreateDirectoryW(native.c_str(), nullptr)) {
                DWORD e = GetLastError();
                if (e != ERROR_ALREADY_EXISTS)
                    cache_os_error("create cache directory: " + dir_, e);
            }
            const auto identity = hold(role);
            file_token(parent_handle, parent, true, false);
            // Do not open files through a path that no longer identifies
            // the directory we pinned, even if a junction has disappeared.
            auto current = open_directory(false);
            if (file_token(current.h, dir_, true, false).identity() != identity)
                fail("cache directory changed before use: " + dir_);
        };
        hold(Directory::root);
        create("Output", Directory::shared);
        create("caches", Directory::shared);
        create("BetterPushbackAirports.v2.cache", Directory::private_cache);
        lock_ = open_file("writer.lock", GENERIC_READ | GENERIC_WRITE, OPEN_ALWAYS);
        OVERLAPPED range = {};
        if (!LockFileEx(lock_.h, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY,
                0, 1, 0, &range)) {
            if (GetLastError() == ERROR_LOCK_VIOLATION) fail("BUSY: airport cache writer");
            cache_os_error("lock airport cache");
        }
    }
    ~CacheFiles() {
        if (!pending_.empty()) {
            try { if (token(pending_) == candidate_) DeleteFileW(path(pending_).c_str()); }
            catch (...) {}
        }
    }
    Bytes load() { return read("catalog.bpb", active_, true); }
    Bytes stage(const Bytes &bytes) {
        cleanup();
        pending_ = "catalog.tmp." + hex_number(GetCurrentProcessId()) + "." +
            hex_number(std::chrono::steady_clock::now().time_since_epoch().count());
        CacheHandle h;
        try { h = open_file(pending_, GENERIC_READ | GENERIC_WRITE, CREATE_NEW); }
        catch (...) { pending_.clear(); throw; }
        candidate_ = file_token(h.h, join(dir_, pending_), false);
        try {
            size_t pos = 0;
            while (pos < bytes.size()) {
                DWORD got, want = static_cast<DWORD>(std::min<size_t>(bytes.size() - pos, 65536));
                if (!WriteFile(h.h, bytes.data() + pos, want, &got, nullptr) || !got)
                    cache_os_error("write cache candidate");
                pos += got;
            }
            if (!FlushFileBuffers(h.h)) cache_os_error("flush cache candidate");
            candidate_ = file_token(h.h, join(dir_, pending_), false);
            h.finish();
            // Windows can finalize last-write/change timestamps on close.
            FileToken closed = token(pending_);
            if (!closed.exists || closed.identity() != candidate_.identity() ||
                closed.size != bytes.size()) fail("candidate replaced after close");
            candidate_ = closed;
        } catch (...) {
            if (h.valid()) {
                try { candidate_ = file_token(h.h, join(dir_, pending_), false); } catch (...) {}
            }
            throw;
        }
        FileToken reread;
        Bytes actual = read(pending_, reread, false);
        if (!(reread == candidate_)) fail("candidate replaced before reread");
        return actual;
    }
    void publish(bool hit, const std::function<bool()> &authorize) {
        if (!(token("catalog.bpb") == active_)) fail("committed cache changed externally");
        if (!hit && (pending_.empty() || !(token(pending_) == candidate_)))
            fail("cache candidate changed before publication");
        if (!authorize()) fail("publication authorization lost");
        if (hit) return;
        BOOL ok = active_.exists ?
            ReplaceFileW(path("catalog.bpb").c_str(), path(pending_).c_str(),
                nullptr, 0, nullptr, nullptr) :
            MoveFileExW(path(pending_).c_str(), path("catalog.bpb").c_str(), MOVEFILE_WRITE_THROUGH);
        if (!ok) cache_os_error("atomic cache replacement (commit not confirmed)");
        pending_.clear();
        // ReplaceFileW has no supported WRITE_THROUGH flag. Flush the
        // replacement itself; Windows exposes no portable directory fsync.
        try {
            auto h = open_file("catalog.bpb", GENERIC_READ | GENERIC_WRITE, OPEN_EXISTING);
            if (!FlushFileBuffers(h.h)) cache_os_error("flush committed cache");
            h.finish();
        } catch (const std::exception &e) {
            fail(std::string("uncertain durable cache commit: ") + e.what());
        }
    }
};

#else

inline void cache_os_error(const std::string &what, int e = errno)
{
    fail(std::string(what) + ": " + std::strerror(e));
}

struct FileToken {
    bool exists = false;
    struct stat s = {};
    bool operator==(const FileToken &o) const {
        if (exists != o.exists) return false;
        if (!exists) return true;
        if (s.st_dev != o.s.st_dev || s.st_ino != o.s.st_ino || s.st_size != o.s.st_size)
            return false;
#ifdef __APPLE__
        return s.st_mtimespec.tv_sec == o.s.st_mtimespec.tv_sec &&
            s.st_mtimespec.tv_nsec == o.s.st_mtimespec.tv_nsec &&
            s.st_ctimespec.tv_sec == o.s.st_ctimespec.tv_sec &&
            s.st_ctimespec.tv_nsec == o.s.st_ctimespec.tv_nsec;
#else
        return s.st_mtim.tv_sec == o.s.st_mtim.tv_sec && s.st_mtim.tv_nsec == o.s.st_mtim.tv_nsec &&
            s.st_ctim.tv_sec == o.s.st_ctim.tv_sec && s.st_ctim.tv_nsec == o.s.st_ctim.tv_nsec;
#endif
    }
};

class CacheHandle {
public:
    int fd = -1;
    CacheHandle() = default;
    explicit CacheHandle(int value) : fd(value) {}
    ~CacheHandle() { if (fd >= 0) close(fd); }
    CacheHandle(const CacheHandle &) = delete;
    CacheHandle &operator=(const CacheHandle &) = delete;
    CacheHandle(CacheHandle &&o) : fd(o.fd) { o.fd = -1; }
    CacheHandle &operator=(CacheHandle &&o) {
        if (fd >= 0) close(fd);
        fd = o.fd; o.fd = -1; return *this;
    }
    void finish() {
        int f = fd; fd = -1;
        if (close(f)) cache_os_error("close cache file");
    }
};

enum class CacheObject { root, shared_directory, private_directory, file };

inline void check_stat(const struct stat &s, CacheObject object, const std::string &path)
{
    const bool file = object == CacheObject::file;
    if (file ? !S_ISREG(s.st_mode) : !S_ISDIR(s.st_mode))
        fail("unsafe cache object type: " + path);
    if (file && s.st_nlink != 1) fail("unsafe cache hardlink: " + path);
    if ((file || object == CacheObject::private_directory) && s.st_uid != geteuid())
        fail("cache owner is not current user: " + path);
    if (!file && object != CacheObject::root && (s.st_mode & (S_IWGRP | S_IWOTH)))
        fail("cache directory writable by group or others: " + path);
}

inline FileToken file_token(int fd, CacheObject object, const std::string &path)
{
    FileToken t;
    if (fstat(fd, &t.s)) {
        const int e = errno;
        cache_os_error("inspect cache object: " + path, e);
    }
    check_stat(t.s, object, path);
    t.exists = true;
    return t;
}

class CacheFiles {
    std::vector<CacheHandle> dirs_;
    CacheHandle lock_;
    std::string root_, directory_, pending_;
    FileToken active_, candidate_;

    int dir() const { return dirs_.back().fd; }
    FileToken file_token(int fd, const std::string &name) const {
        return cache_detail::file_token(fd, CacheObject::file, join(directory_, name));
    }
    FileToken token(const std::string &name) const {
        FileToken t;
        if (fstatat(dir(), name.c_str(), &t.s, AT_SYMLINK_NOFOLLOW)) {
            if (errno == ENOENT) return t;
            const int e = errno;
            cache_os_error("inspect cache path: " + join(directory_, name), e);
        }
        check_stat(t.s, CacheObject::file, join(directory_, name));
        t.exists = true;
        return t;
    }
    CacheHandle open_file(const std::string &name, int flags, bool optional = false) const {
        CacheHandle h(openat(dir(), name.c_str(), flags | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0600));
        if (h.fd < 0) {
            if (optional && errno == ENOENT) return h;
            const int e = errno;
            cache_os_error("open cache file: " + join(directory_, name), e);
        }
        file_token(h.fd, name);
        return h;
    }
    Bytes read_file(const std::string &name, FileToken &t, bool optional) const {
        auto h = open_file(name, O_RDONLY, optional);
        if (h.fd < 0) { t = FileToken(); return {}; }
        t = file_token(h.fd, name);
        if (t.s.st_size < 0 || uint64_t(t.s.st_size) > cache_limit) {
            h.finish(); return {};
        }
        Bytes b(static_cast<size_t>(t.s.st_size));
        size_t pos = 0;
        while (pos < b.size()) {
            ssize_t n = read(h.fd, b.data() + pos, std::min<size_t>(65536, b.size() - pos));
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) fail("cache read failed or truncated");
            pos += static_cast<size_t>(n);
        }
        uint8_t extra;
        ssize_t n;
        do { n = read(h.fd, &extra, 1); } while (n < 0 && errno == EINTR);
        if (n != 0 || !(file_token(h.fd, name) == t))
            fail("cache changed while reading");
        h.finish();
        if (!(token(name) == t)) fail("cache replaced while reading");
        return b;
    }
    void cleanup() {
        int fd = openat(dir(), ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (fd < 0) cache_os_error("open orphan scan");
        DIR *d = fdopendir(fd);
        if (!d) { close(fd); cache_os_error("open orphan scan"); }
        try {
            size_t examined = 0, removed = 0;
            while (examined++ < 1024 && removed < 64) {
                errno = 0;
                dirent *entry = readdir(d);
                if (!entry) {
                    if (errno) cache_os_error("scan orphan candidates");
                    break;
                }
                std::string name(entry->d_name);
                if (!temp_name(name)) continue;
                if (token(name).exists && unlinkat(dir(), name.c_str(), 0))
                    cache_os_error("remove orphan candidate");
                ++removed;
            }
        } catch (...) { closedir(d); throw; }
        if (closedir(d)) cache_os_error("close orphan scan");
    }
    struct Directory {
        const char *name;
        CacheObject object;
    };
    static const std::array<Directory, 3> &directories() {
        static const std::array<Directory, 3> chain = {{
            {"Output", CacheObject::shared_directory},
            {"caches", CacheObject::shared_directory},
            {"BetterPushbackAirports.v2.cache", CacheObject::private_directory}
        }};
        return chain;
    }
    void check_directory_chain() const {
        std::string path = root_;
        for (size_t i = 0; i < directories().size(); ++i) {
            const auto &entry = directories()[i];
            path = join(path, entry.name);
            struct stat s;
            if (fstatat(dirs_[i].fd, entry.name, &s, AT_SYMLINK_NOFOLLOW)) {
                const int e = errno;
                cache_os_error("revalidate cache directory: " + path, e);
            }
            check_stat(s, entry.object, path);
            auto prior = cache_detail::file_token(dirs_[i + 1].fd, entry.object, path);
            if (s.st_dev != prior.s.st_dev || s.st_ino != prior.s.st_ino)
                fail("cache directory replaced: " + path);
        }
    }
public:
    explicit CacheFiles(const Root &root) : root_(root.path), directory_(root.path) {
        CacheHandle base(open(root.path.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
        if (base.fd < 0) {
            const int e = errno;
            cache_os_error("open cache root: " + root_, e);
        }
        auto t = cache_detail::file_token(base.fd, CacheObject::root, root_);
        if ("posix:" + hex_number(t.s.st_dev) + hex_number(t.s.st_ino) != root.identity)
            fail("cache root changed before lock: " + root_);
        dirs_.push_back(std::move(base));
        for (const auto &entry : directories()) {
            directory_ = join(directory_, entry.name);
            bool created = mkdirat(dir(), entry.name, 0700) == 0;
            if (!created && errno != EEXIST) {
                const int e = errno;
                cache_os_error("create cache directory: " + directory_, e);
            }
            CacheHandle h(openat(dir(), entry.name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
            if (h.fd < 0) {
                const int e = errno;
                cache_os_error("open cache directory: " + directory_, e);
            }
            cache_detail::file_token(h.fd, entry.object, directory_);
            if (created && fsync(dir())) cache_os_error("flush new cache directory parent");
            dirs_.push_back(std::move(h));
        }
        lock_ = open_file("writer.lock", O_RDWR | O_CREAT);
        if (flock(lock_.fd, LOCK_EX | LOCK_NB)) {
            if (errno == EWOULDBLOCK || errno == EAGAIN) fail("BUSY: airport cache writer");
            cache_os_error("lock airport cache");
        }
    }
    ~CacheFiles() {
        if (!pending_.empty()) {
            try { if (token(pending_) == candidate_) unlinkat(dir(), pending_.c_str(), 0); }
            catch (...) {}
        }
    }
    Bytes load() { return read_file("catalog.bpb", active_, true); }
    Bytes stage(const Bytes &bytes) {
        cleanup();
        pending_ = "catalog.tmp." + hex_number(getpid()) + "." +
            hex_number(std::chrono::steady_clock::now().time_since_epoch().count());
        CacheHandle h;
        try { h = open_file(pending_, O_RDWR | O_CREAT | O_EXCL); }
        catch (...) { pending_.clear(); throw; }
        candidate_ = file_token(h.fd, pending_);
        try {
            size_t pos = 0;
            while (pos < bytes.size()) {
                ssize_t n = write(h.fd, bytes.data() + pos, std::min<size_t>(65536, bytes.size() - pos));
                if (n < 0 && errno == EINTR) continue;
                if (n <= 0) cache_os_error("write cache candidate");
                pos += static_cast<size_t>(n);
            }
            if (fsync(h.fd)) cache_os_error("flush cache candidate");
            candidate_ = file_token(h.fd, pending_);
            h.finish();
        } catch (...) {
            if (h.fd >= 0) {
                try { candidate_ = file_token(h.fd, pending_); } catch (...) {}
            }
            throw;
        }
        FileToken reread;
        Bytes actual = read_file(pending_, reread, false);
        if (!(candidate_ == reread)) fail("candidate replaced before reread");
        return actual;
    }
    void publish(bool hit, const std::function<bool()> &authorize) {
        check_directory_chain();
        if (!(token("writer.lock") == file_token(lock_.fd, "writer.lock")))
            fail("writer lock replaced");
        if (!(token("catalog.bpb") == active_)) fail("committed cache changed externally");
        if (!hit && (pending_.empty() || !(token(pending_) == candidate_)))
            fail("cache candidate changed before publication");
        if (!authorize()) fail("publication authorization lost");
        if (hit) return;
        if (renameat(dir(), pending_.c_str(), dir(), "catalog.bpb"))
            cache_os_error("atomic cache replacement");
        pending_.clear();
        if (fsync(dir())) cache_os_error("uncertain durable cache commit");
    }
};
#endif

} // namespace cache_detail
} // namespace bpapt
#endif

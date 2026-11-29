// src/platform/file_props.cpp: navigator/properties.hpp — extended metadata (statx, readlink,
// passwd/group names), POSIX permission changes and the /proc/*/fd "who holds this file open"
// scan (v0.2.0 Properties dialog).
//
// Thread-safety: no shared state; getpwuid_r/getgrgid_r are reentrant. Every function performs
// blocking I/O (statx, NSS lookups, /proc walks) and must run off the UI thread.
#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include <dirent.h>
#include <fcntl.h>
#include <grp.h>
#include <pwd.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

#include <navigator/mime.hpp>
#include <navigator/properties.hpp>

#include "errno_util.hpp"

namespace navigator::properties {
namespace {

using platform_internal::errno_error;

[[nodiscard]] fs::EntryKind kind_of(mode_t mode) noexcept {
    if (S_ISREG(mode)) {
        return fs::EntryKind::File;
    }
    if (S_ISDIR(mode)) {
        return fs::EntryKind::Directory;
    }
    if (S_ISLNK(mode)) {
        return fs::EntryKind::Symlink;
    }
    return fs::EntryKind::Other;
}

[[nodiscard]] Timestamp to_ts(const struct statx_timestamp& t) noexcept {
    return Timestamp{std::chrono::seconds{t.tv_sec} + std::chrono::nanoseconds{t.tv_nsec}};
}

[[nodiscard]] std::string user_name(std::uint32_t uid) {
    std::vector<char> buf(4096);
    struct passwd pw {};
    struct passwd* res = nullptr;
    for (int i = 0; i < 4; ++i) {
        const int rc = ::getpwuid_r(uid, &pw, buf.data(), buf.size(), &res);
        if (rc == ERANGE) {
            buf.resize(buf.size() * 4);
            continue;
        }
        if (rc == 0 && res != nullptr && res->pw_name != nullptr) {
            return res->pw_name;
        }
        break;
    }
    return std::to_string(uid);
}

[[nodiscard]] std::string group_name(std::uint32_t gid) {
    std::vector<char> buf(4096);
    struct group gr {};
    struct group* res = nullptr;
    for (int i = 0; i < 4; ++i) {
        const int rc = ::getgrgid_r(gid, &gr, buf.data(), buf.size(), &res);
        if (rc == ERANGE) {
            buf.resize(buf.size() * 4);
            continue;
        }
        if (rc == 0 && res != nullptr && res->gr_name != nullptr) {
            return res->gr_name;
        }
        break;
    }
    return std::to_string(gid);
}

[[nodiscard]] Result<std::string> read_link(const char* path) {
    std::string buf(256, '\0');
    for (;;) {
        const ssize_t n = ::readlink(path, buf.data(), buf.size());
        if (n < 0) {
            return Unexpected<Error>(errno_error(errno, "cannot read link", Path(path)));
        }
        if (static_cast<std::size_t>(n) < buf.size()) {
            buf.resize(static_cast<std::size_t>(n));
            return buf;
        }
        buf.resize(buf.size() * 2);
    }
}

// Small /proc file (comm, cmdline, fdinfo): at most `limit` bytes, empty on error.
[[nodiscard]] std::string read_small(const std::string& path,
                                     std::size_t limit = std::size_t{64} * 1024U) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOCTTY);
    if (fd < 0) {
        return {};
    }
    std::string out;
    std::array<char, 4096> chunk{};
    while (out.size() < limit) {
        const ssize_t n = ::read(fd, chunk.data(), chunk.size());
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            break;
        }
        out.append(chunk.data(), static_cast<std::size_t>(n));
    }
    ::close(fd);
    if (out.size() > limit) {
        out.resize(limit);
    }
    return out;
}

[[nodiscard]] bool is_pid_name(std::string_view s) noexcept {
    return !s.empty() &&
           std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; });
}

// O_ACCMODE of the "flags:" line in /proc/<pid>/fdinfo/<fd> (octal); -1 when unknown.
[[nodiscard]] int fd_access_mode(const std::string& fdinfo) {
    const std::size_t pos = fdinfo.find("flags:");
    if (pos == std::string::npos) {
        return -1;
    }
    std::size_t i = pos + 6;
    while (i < fdinfo.size() && (fdinfo[i] == ' ' || fdinfo[i] == '\t')) {
        ++i;
    }
    unsigned flags = 0;
    const auto [ptr, ec] =
        std::from_chars(fdinfo.data() + i, fdinfo.data() + fdinfo.size(), flags, 8);
    (void)ptr;
    if (ec != std::errc{}) {
        return -1;
    }
    return static_cast<int>(flags & static_cast<unsigned>(O_ACCMODE));
}

// Applies `mode` below `dirfd` (an open directory), children before the directory itself so
// removing x/r bits from folders never locks the walk out. Symlinks are never followed or
// changed. Returns the first error; the walk stops there.
[[nodiscard]] Result<void> chmod_tree(int dirfd, const Path& shown, mode_t mode,
                                      const std::stop_token& stop, int depth) {
    if (depth > 4096) {
        return fail(ErrorCode::InvalidArgument, "folder tree too deep: " + shown.native());
    }
    const int dup = ::fcntl(dirfd, F_DUPFD_CLOEXEC, 0);
    if (dup < 0) {
        return Unexpected<Error>(errno_error(errno, "cannot open folder", shown));
    }
    DIR* d = ::fdopendir(dup);
    if (d == nullptr) {
        const int err = errno;
        ::close(dup);
        return Unexpected<Error>(errno_error(err, "cannot open folder", shown));
    }
    Result<void> status = ok();
    while (const dirent* ent = ::readdir(d)) { // NOLINT(concurrency-mt-unsafe): one DIR per call
        if (stop.stop_requested()) {
            status = fail(ErrorCode::Cancelled, "cancelled");
            break;
        }
        const std::string_view nm(ent->d_name);
        if (nm == "." || nm == "..") {
            continue;
        }
        struct stat st {};
        if (::fstatat(dirfd, ent->d_name, &st, AT_SYMLINK_NOFOLLOW) != 0) {
            status = Unexpected<Error>(errno_error(errno, "cannot read", shown / std::string(nm)));
            break;
        }
        if (S_ISLNK(st.st_mode)) {
            continue;
        }
        if (S_ISDIR(st.st_mode)) {
            const int child =
                ::openat(dirfd, ent->d_name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
            if (child < 0) {
                status = Unexpected<Error>(
                    errno_error(errno, "cannot open folder", shown / std::string(nm)));
                break;
            }
            status = chmod_tree(child, shown / std::string(nm), mode, stop, depth + 1);
            if (status && ::fchmod(child, mode) != 0) {
                status = Unexpected<Error>(
                    errno_error(errno, "cannot change permissions", shown / std::string(nm)));
            }
            ::close(child);
            if (!status) {
                break;
            }
            continue;
        }
        if (::fchmodat(dirfd, ent->d_name, mode, 0) != 0) {
            status = Unexpected<Error>(
                errno_error(errno, "cannot change permissions", shown / std::string(nm)));
            break;
        }
    }
    ::closedir(d);
    return status;
}

} // namespace

Result<FileProperties> read_file_properties(const Path& path, bool follow_symlinks) {
    if (path.empty() || !path.is_absolute()) {
        return fail(ErrorCode::InvalidArgument, "properties: path must be absolute");
    }
    struct statx sx {};
    const int flags = (follow_symlinks ? 0 : AT_SYMLINK_NOFOLLOW) | AT_STATX_SYNC_AS_STAT;
    if (::statx(AT_FDCWD, path.c_str(), flags, STATX_BASIC_STATS | STATX_BTIME, &sx) != 0) {
        return Unexpected<Error>(errno_error(errno, "cannot read properties of", path));
    }
    FileProperties p;
    p.path = path;
    p.name = path.has_filename() ? path.filename().native() : path.native();
    p.kind = kind_of(sx.stx_mode);
    p.size = sx.stx_size;
    p.disk_bytes = sx.stx_blocks * 512U;
    p.hardlink_count = sx.stx_nlink;
    // Same device numbering as stat(2) (makedev), so FileIds compare with the rest of Navigator.
    p.id = FileId{static_cast<std::uint64_t>(::makedev(sx.stx_dev_major, sx.stx_dev_minor)),
                  sx.stx_ino};
    p.mode = PosixMode{static_cast<std::uint32_t>(sx.stx_mode) & PosixMode::kPermMask};
    p.uid = sx.stx_uid;
    p.gid = sx.stx_gid;
    p.owner_name = user_name(p.uid);
    p.group_name = group_name(p.gid);
    p.atime = to_ts(sx.stx_atime);
    p.mtime = to_ts(sx.stx_mtime);
    p.ctime = to_ts(sx.stx_ctime);
    if ((sx.stx_mask & STATX_BTIME) != 0U) {
        p.btime = to_ts(sx.stx_btime);
    }
    fs::DirEntry entry;
    entry.name = p.name;
    entry.kind = p.kind;
    entry.size = p.size;
    entry.mode = sx.stx_mode;
    if (p.kind == fs::EntryKind::Symlink) {
        if (auto target = read_link(path.c_str())) {
            p.symlink_target = Path(*target);
        }
        struct stat tst {};
        if (::stat(path.c_str(), &tst) == 0) {
            p.target_kind = kind_of(tst.st_mode);
        } else {
            p.dangling_symlink = errno == ENOENT || errno == ENOTDIR;
        }
        entry.target_kind = p.target_kind;
        entry.dangling = p.dangling_symlink;
    }
    p.mime_type = std::string(mime::guess_for_entry(entry));
    const uid_t euid = ::geteuid();
    p.can_chmod = p.kind != fs::EntryKind::Symlink && (euid == 0 || euid == p.uid);
    return p;
}

Result<void> apply_posix_mode(const Path& path, PosixMode mode, bool recursive,
                              const std::stop_token& stop) {
    if (path.empty() || !path.is_absolute()) {
        return fail(ErrorCode::InvalidArgument, "chmod: path must be absolute");
    }
    if ((mode.bits & ~PosixMode::kPermMask) != 0U) {
        return fail(ErrorCode::InvalidArgument, "chmod: mode has bits outside 07777");
    }
    if (stop.stop_requested()) {
        return fail(ErrorCode::Cancelled, "cancelled");
    }
    const auto bits = static_cast<mode_t>(mode.bits);
    struct stat st {};
    if (::stat(path.c_str(), &st) != 0) { // a top-level link: its target (like chmod(1))
        return Unexpected<Error>(errno_error(errno, "cannot change permissions of", path));
    }
    if (recursive && S_ISDIR(st.st_mode)) {
        const int fd = ::open(path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (fd < 0) {
            return Unexpected<Error>(errno_error(errno, "cannot open folder", path));
        }
        auto r = chmod_tree(fd, path, bits, stop, 0);
        if (r && ::fchmod(fd, bits) != 0) {
            r = Unexpected<Error>(errno_error(errno, "cannot change permissions of", path));
        }
        ::close(fd);
        return r;
    }
    if (::chmod(path.c_str(), bits) != 0) {
        return Unexpected<Error>(errno_error(errno, "cannot change permissions of", path));
    }
    return ok();
}

Result<std::vector<LockerProcess>> find_locking_processes(const Path& path,
                                                          const std::stop_token& stop) {
    if (path.empty() || !path.is_absolute()) {
        return fail(ErrorCode::InvalidArgument, "lockers: path must be absolute");
    }
    struct stat target_st {};
    if (::stat(path.c_str(), &target_st) != 0) {
        return Unexpected<Error>(errno_error(errno, "cannot find", path));
    }
    std::error_code ec;
    const Path real = std::filesystem::canonical(path, ec);
    const std::string target = ec ? path.lexically_normal().native() : real.native();
    const bool is_dir = S_ISDIR(target_st.st_mode);
    const std::string prefix = target == "/" ? target : target + "/";

    DIR* proc = ::opendir("/proc");
    if (proc == nullptr) {
        return fail(ErrorCode::Unsupported, "lockers: /proc is not available");
    }
    std::vector<LockerProcess> out;
    while (const dirent* pe = ::readdir(proc)) { // NOLINT(concurrency-mt-unsafe): local DIR
        if (stop.stop_requested()) {
            ::closedir(proc);
            return fail(ErrorCode::Cancelled, "cancelled");
        }
        const std::string_view pid_name(pe->d_name);
        if (!is_pid_name(pid_name)) {
            continue;
        }
        const std::string base = "/proc/" + std::string(pid_name);
        DIR* fds = ::opendir((base + "/fd").c_str());
        if (fds == nullptr) {
            continue; // another user's process or already gone: skipped cleanly
        }
        std::vector<LockerProcess> found;
        while (const dirent* fe = ::readdir(fds)) { // NOLINT(concurrency-mt-unsafe): local DIR
            const std::string_view fd_name(fe->d_name);
            if (!is_pid_name(fd_name)) {
                continue;
            }
            const std::string link_path = base + "/fd/" + std::string(fd_name);
            auto link = read_link(link_path.c_str());
            if (!link || link->empty() || link->front() != '/') {
                continue; // sockets, pipes, anon inodes
            }
            const bool hit = *link == target || (is_dir && link->starts_with(prefix));
            if (!hit) {
                continue;
            }
            LockerProcess lp;
            (void)std::from_chars(pid_name.data(), pid_name.data() + pid_name.size(), lp.pid);
            (void)std::from_chars(fd_name.data(), fd_name.data() + fd_name.size(), lp.fd);
            const int acc = fd_access_mode(read_small(base + "/fdinfo/" + std::string(fd_name)));
            lp.writable = acc == O_WRONLY || acc == O_RDWR;
            found.push_back(std::move(lp));
        }
        ::closedir(fds);
        if (found.empty()) {
            continue;
        }
        std::string comm = read_small(base + "/comm", 256);
        while (!comm.empty() && (comm.back() == '\n' || comm.back() == '\0')) {
            comm.pop_back();
        }
        std::string cmdline = read_small(base + "/cmdline");
        while (!cmdline.empty() && cmdline.back() == '\0') {
            cmdline.pop_back();
        }
        std::replace(cmdline.begin(), cmdline.end(), '\0', ' ');
        std::string user;
        struct stat pst {};
        if (::stat(base.c_str(), &pst) == 0) {
            user = user_name(pst.st_uid);
        }
        for (LockerProcess& lp : found) {
            lp.name = comm;
            lp.cmdline = cmdline;
            lp.user = user;
            out.push_back(std::move(lp));
        }
    }
    ::closedir(proc);
    std::sort(out.begin(), out.end(), [](const LockerProcess& a, const LockerProcess& b) {
        return a.pid != b.pid ? a.pid < b.pid : a.fd < b.fd;
    });
    return out;
}

} // namespace navigator::properties

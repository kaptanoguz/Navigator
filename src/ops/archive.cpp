// Phase 10 archive browsing and extraction (navigator/archive.hpp).
// Backed by libarchive when NAVIGATOR_HAVE_LIBARCHIVE=1; clean stub otherwise.
//
// v0.2.0 additions (bottom of this file):
//   - create_archive(): .zip, .tar.zst, .tar.gz, .7z written into a hidden temp file next to the
//     destination (".<name>.navigator-XXXXXXXX.part", mode 0600) and published with
//     renameat2(RENAME_NOREPLACE): an existing archive is never overwritten (AlreadyExists) and a
//     cancelled or failed run leaves nothing behind. Sources are walked with lstat and never
//     followed (symlinks are stored as links); FIFOs, sockets and devices are skipped.
//   - extract_smart(): one top-level folder -> extracted straight into dest_dir; anything else
//     (several roots, a lone file, or a top-level folder whose name is already taken in dest_dir)
//     -> a fresh, uniquely named sub-folder named after the archive. Nothing existing is ever
//     overwritten (files are created O_EXCL | O_NOFOLLOW). Zip Slip guard: entries with "..",
//     absolute names or paths through an extracted symlink are skipped; symlinks are recreated
//     only when their target is relative and stays inside the output root; hard links only to
//     files extracted earlier in the same run. setuid/setgid bits are dropped. A cancelled
//     extraction keeps what it already wrote (never deletes) and returns Cancelled.
#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#include <navigator/archive.hpp>
#include <navigator/ops.hpp>

#if defined(NAVIGATOR_HAVE_LIBARCHIVE) && NAVIGATOR_HAVE_LIBARCHIVE
#include <archive.h>
#include <archive_entry.h>
#endif

namespace navigator::archive {

namespace {

std::string lowercase_ascii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (char ch : sv) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    return out;
}

std::string normalize_inner(std::string_view raw) {
    std::string s(raw);
    for (char& c : s) {
        if (c == '\\') {
            c = '/';
        }
    }
    while (!s.empty() && s.front() == '/') {
        s.erase(0, 1);
    }
    while (s.size() >= 2 && s[0] == '.' && s[1] == '/') {
        s.erase(0, 2);
    }
    while (!s.empty() && s.back() == '/') {
        s.pop_back();
    }
    return s;
}

// Rejects empty, absolute, or ".." path-traversal archive entries (Zip Slip guard).
bool is_safe_inner_path(std::string_view normalized) noexcept {
    if (normalized.empty() || normalized.front() == '/') {
        return false;
    }
    std::size_t pos = 0;
    while (pos < normalized.size()) {
        const std::size_t slash = normalized.find('/', pos);
        const std::size_t end = (slash == std::string_view::npos) ? normalized.size() : slash;
        const std::string_view part = normalized.substr(pos, end - pos);
        if (part.empty() || part == "." || part == "..") {
            return false;
        }
        if (slash == std::string_view::npos) {
            break;
        }
        pos = slash + 1;
    }
    return true;
}

#if defined(NAVIGATOR_HAVE_LIBARCHIVE) && NAVIGATOR_HAVE_LIBARCHIVE

struct ArchiveReader {
    struct ::archive* ptr = nullptr;

    ArchiveReader() : ptr(archive_read_new()) {
        if (ptr != nullptr) {
            archive_read_support_filter_all(ptr);
            archive_read_support_format_all(ptr);
        }
    }
    ~ArchiveReader() {
        if (ptr != nullptr) {
            archive_read_free(ptr);
        }
    }
    ArchiveReader(const ArchiveReader&) = delete;
    ArchiveReader& operator=(const ArchiveReader&) = delete;
};

Result<void> copy_archive_data_to_stream(struct ::archive* ar, std::ofstream& out,
                                         const std::stop_token& stop) {
    std::array<char, 65536> buf{};
    while (true) {
        if (stop.stop_requested()) {
            return fail(ErrorCode::Cancelled, "archive: cancelled");
        }
        const la_ssize_t n = archive_read_data(ar, buf.data(), buf.size());
        if (n < 0) {
            const char* err = archive_error_string(ar);
            return fail(ErrorCode::IoError,
                        err != nullptr ? std::string(err) : std::string("archive: read error"));
        }
        if (n == 0) {
            break;
        }
        out.write(buf.data(), n);
        if (!out) {
            return fail(ErrorCode::IoError, "archive: failed to write extracted file");
        }
    }
    return ok();
}

#endif

} // namespace

bool libarchive_available() noexcept {
#if defined(NAVIGATOR_HAVE_LIBARCHIVE) && NAVIGATOR_HAVE_LIBARCHIVE
    return true;
#else
    return false;
#endif
}

bool is_archive_name(std::string_view name) noexcept {
    const std::string lower = lowercase_ascii(name);
    constexpr std::array<std::string_view, 14> kSuffixes = {
        ".tar.gz", ".tar.bz2", ".tar.xz", ".tar.zst", ".zip", ".tar", ".tgz",
        ".tbz2",   ".txz",     ".7z",     ".cbz",     ".jar", ".apk", ".rar",
    };
    for (std::string_view sfx : kSuffixes) {
        if (lower.size() > sfx.size() && lower.ends_with(sfx)) {
            return true;
        }
    }
    return false;
}

std::optional<ArchivePathRef> parse_archive_path(std::string_view raw) {
    const std::size_t sep = raw.find(kArchiveSeparator);
    if (sep == std::string_view::npos || sep == 0) {
        return std::nullopt;
    }
    ArchivePathRef ref;
    ref.archive_file = Path(std::string(raw.substr(0, sep)));
    ref.inner_path = normalize_inner(raw.substr(sep + kArchiveSeparator.size()));
    return ref;
}

Path make_archive_path(const Path& archive_file, std::string_view inner_path) {
    const std::string norm = normalize_inner(inner_path);
    std::string out = archive_file.native();
    out.append(kArchiveSeparator);
    out.append(norm);
    return {std::move(out)};
}

Result<std::vector<fs::DirEntry>> list_archive_directory(const Path& archive_file,
                                                         std::string_view inner_dir,
                                                         const std::stop_token& stop) {
#if defined(NAVIGATOR_HAVE_LIBARCHIVE) && NAVIGATOR_HAVE_LIBARCHIVE
    try {
        if (stop.stop_requested()) {
            return fail(ErrorCode::Cancelled, "archive: cancelled");
        }
        std::error_code ec;
        if (!std::filesystem::exists(archive_file, ec)) {
            return fail(ErrorCode::NotFound, "archive: file not found: " + archive_file.native());
        }

        ArchiveReader reader;
        if (reader.ptr == nullptr) {
            return fail(ErrorCode::OutOfMemory, "archive: archive_read_new failed");
        }
        if (archive_read_open_filename(reader.ptr, archive_file.c_str(), 16384) != ARCHIVE_OK) {
            const char* err = archive_error_string(reader.ptr);
            return fail(ErrorCode::IoError,
                        err != nullptr ? std::string(err) : std::string("archive: open failed"));
        }

        const std::string prefix = normalize_inner(inner_dir);
        std::unordered_map<std::string, fs::DirEntry> children;
        bool matched_dir = prefix.empty();

        struct archive_entry* entry = nullptr;
        while (archive_read_next_header(reader.ptr, &entry) == ARCHIVE_OK) {
            if (stop.stop_requested()) {
                return fail(ErrorCode::Cancelled, "archive: cancelled");
            }
            const char* raw_path = archive_entry_pathname(entry);
            if (raw_path == nullptr) {
                archive_read_data_skip(reader.ptr);
                continue;
            }
            const std::string norm = normalize_inner(raw_path);
            if (!is_safe_inner_path(norm)) {
                archive_read_data_skip(reader.ptr);
                continue;
            }

            std::string_view rel = norm;
            if (!prefix.empty()) {
                if (norm == prefix) {
                    matched_dir = true;
                    archive_read_data_skip(reader.ptr);
                    continue;
                }
                if (norm.size() <= prefix.size() + 1 || !norm.starts_with(prefix) ||
                    norm[prefix.size()] != '/') {
                    archive_read_data_skip(reader.ptr);
                    continue;
                }
                matched_dir = true;
                rel = std::string_view(norm).substr(prefix.size() + 1);
            }

            const std::size_t slash = rel.find('/');
            const bool is_descendant = (slash != std::string_view::npos);
            const std::string child_name(is_descendant ? rel.substr(0, slash) : rel);

            if (is_descendant) {
                if (!children.contains(child_name)) {
                    fs::DirEntry dir_ent;
                    dir_ent.name = child_name;
                    dir_ent.kind = fs::EntryKind::Directory;
                    dir_ent.hidden = fs::is_hidden_name(child_name);
                    dir_ent.readable = true;
                    children.emplace(child_name, std::move(dir_ent));
                }
            } else {
                fs::DirEntry ent;
                ent.name = child_name;
                const auto ftype = archive_entry_filetype(entry);
                if (ftype == AE_IFDIR) {
                    ent.kind = fs::EntryKind::Directory;
                } else if (ftype == AE_IFLNK) {
                    ent.kind = fs::EntryKind::Symlink;
                } else if (ftype == AE_IFREG) {
                    ent.kind = fs::EntryKind::File;
                    const auto sz = archive_entry_size(entry);
                    ent.size = sz > 0 ? static_cast<std::uint64_t>(sz) : 0;
                } else {
                    ent.kind = fs::EntryKind::Other;
                }
                if (archive_entry_mtime_is_set(entry) != 0) {
                    const auto sec = archive_entry_mtime(entry);
                    if (sec > 0) {
                        ent.mtime = Timestamp{std::chrono::seconds{sec}};
                    }
                }
                ent.mode = static_cast<std::uint32_t>(archive_entry_mode(entry));
                ent.hidden = fs::is_hidden_name(child_name);
                ent.readable = true;
                children[child_name] = std::move(ent);
            }
            archive_read_data_skip(reader.ptr);
        }

        if (!matched_dir) {
            return fail(ErrorCode::NotFound, "archive: directory not found inside archive");
        }

        std::vector<fs::DirEntry> out;
        out.reserve(children.size());
        for (auto& [k, v] : children) {
            out.push_back(std::move(v));
        }
        return out;
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::OutOfMemory, "archive: out of memory");
    }
#else
    (void)archive_file;
    (void)inner_dir;
    (void)stop;
    return fail(ErrorCode::Unsupported, "archive: built without libarchive support");
#endif
}

Result<void> extract_entry_to_file(const Path& archive_file, std::string_view inner_path,
                                   const Path& dest_file, const std::stop_token& stop) {
#if defined(NAVIGATOR_HAVE_LIBARCHIVE) && NAVIGATOR_HAVE_LIBARCHIVE
    try {
        const std::string target = normalize_inner(inner_path);
        if (!is_safe_inner_path(target)) {
            return fail(ErrorCode::InvalidArgument, "archive: invalid inner path");
        }
        ArchiveReader reader;
        if (reader.ptr == nullptr) {
            return fail(ErrorCode::OutOfMemory, "archive: archive_read_new failed");
        }
        if (archive_read_open_filename(reader.ptr, archive_file.c_str(), 16384) != ARCHIVE_OK) {
            return fail(ErrorCode::NotFound, "archive: cannot open " + archive_file.native());
        }
        struct archive_entry* entry = nullptr;
        while (archive_read_next_header(reader.ptr, &entry) == ARCHIVE_OK) {
            if (stop.stop_requested()) {
                return fail(ErrorCode::Cancelled, "archive: cancelled");
            }
            const char* raw_path = archive_entry_pathname(entry);
            if (raw_path != nullptr && normalize_inner(raw_path) == target) {
                if (archive_entry_filetype(entry) != AE_IFREG) {
                    return fail(ErrorCode::InvalidArgument, "archive: entry is not a regular file");
                }
                if (dest_file.has_parent_path()) {
                    std::error_code ec;
                    std::filesystem::create_directories(dest_file.parent_path(), ec);
                }
                std::ofstream out(dest_file, std::ios::binary | std::ios::trunc);
                if (!out.is_open()) {
                    return fail(ErrorCode::IoError,
                                "archive: cannot create destination file: " + dest_file.native());
                }
                return copy_archive_data_to_stream(reader.ptr, out, stop);
            }
            archive_read_data_skip(reader.ptr);
        }
        return fail(ErrorCode::NotFound, "archive: entry not found: " + target);
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::OutOfMemory, "archive: out of memory");
    }
#else
    (void)archive_file;
    (void)inner_path;
    (void)dest_file;
    (void)stop;
    return fail(ErrorCode::Unsupported, "archive: built without libarchive support");
#endif
}

Result<std::vector<Path>> extract_entries_to_dir(const Path& archive_file,
                                                 const std::vector<std::string>& inner_paths,
                                                 const Path& dest_dir,
                                                 const std::stop_token& stop) {
#if defined(NAVIGATOR_HAVE_LIBARCHIVE) && NAVIGATOR_HAVE_LIBARCHIVE
    try {
        if (dest_dir.empty()) {
            return fail(ErrorCode::InvalidArgument, "archive: destination directory is empty");
        }
        std::vector<std::string> wanted;
        wanted.reserve(inner_paths.size());
        for (const std::string& p : inner_paths) {
            const std::string norm = normalize_inner(p);
            if (!is_safe_inner_path(norm)) {
                return fail(ErrorCode::InvalidArgument, "archive: unsafe inner path: " + p);
            }
            wanted.push_back(norm);
        }

        auto matches_wanted = [&](const std::string& norm) {
            if (wanted.empty()) {
                return true;
            }
            for (const std::string& w : wanted) {
                if (norm == w ||
                    (norm.size() > w.size() && norm.starts_with(w) && norm[w.size()] == '/')) {
                    return true;
                }
            }
            return false;
        };

        ArchiveReader reader;
        if (reader.ptr == nullptr) {
            return fail(ErrorCode::OutOfMemory, "archive: archive_read_new failed");
        }
        if (archive_read_open_filename(reader.ptr, archive_file.c_str(), 16384) != ARCHIVE_OK) {
            return fail(ErrorCode::NotFound, "archive: cannot open " + archive_file.native());
        }

        std::error_code ec;
        std::filesystem::create_directories(dest_dir, ec);
        if (ec) {
            return fail(ErrorCode::IoError, "archive: cannot create destination dir");
        }

        std::vector<Path> extracted;
        struct archive_entry* entry = nullptr;
        while (archive_read_next_header(reader.ptr, &entry) == ARCHIVE_OK) {
            if (stop.stop_requested()) {
                return fail(ErrorCode::Cancelled, "archive: cancelled");
            }
            const char* raw_path = archive_entry_pathname(entry);
            if (raw_path == nullptr) {
                archive_read_data_skip(reader.ptr);
                continue;
            }
            const std::string norm = normalize_inner(raw_path);
            if (!is_safe_inner_path(norm)) {
                // Zip Slip protection: skip unsafe entries.
                archive_read_data_skip(reader.ptr);
                continue;
            }
            if (!matches_wanted(norm)) {
                archive_read_data_skip(reader.ptr);
                continue;
            }

            const Path out_path = dest_dir / norm;
            const auto ftype = archive_entry_filetype(entry);
            if (ftype == AE_IFDIR) {
                std::filesystem::create_directories(out_path, ec);
                extracted.push_back(out_path);
                archive_read_data_skip(reader.ptr);
            } else if (ftype == AE_IFREG) {
                if (out_path.has_parent_path()) {
                    std::filesystem::create_directories(out_path.parent_path(), ec);
                }
                std::ofstream out(out_path, std::ios::binary | std::ios::trunc);
                if (!out.is_open()) {
                    return fail(ErrorCode::IoError,
                                "archive: failed to open output: " + out_path.native());
                }
                auto res = copy_archive_data_to_stream(reader.ptr, out, stop);
                if (!res) {
                    return Unexpected<Error>(std::move(res.error()));
                }
                extracted.push_back(out_path);
            } else {
                // Skip symlinks/special files during extraction to prevent symlink escape.
                archive_read_data_skip(reader.ptr);
            }
        }
        return extracted;
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::OutOfMemory, "archive: out of memory");
    }
#else
    (void)archive_file;
    (void)inner_paths;
    (void)dest_dir;
    (void)stop;
    return fail(ErrorCode::Unsupported, "archive: built without libarchive support");
#endif
}

// ---------------------------------------------------------------------------------------------
// v0.2.0 Archive creation & smart extraction
// ---------------------------------------------------------------------------------------------

namespace {

#if defined(NAVIGATOR_HAVE_LIBARCHIVE) && NAVIGATOR_HAVE_LIBARCHIVE

[[nodiscard]] ErrorCode code_for_errno(int err) {
    switch (err) {
    case ENOENT:
    case ENOTDIR: return ErrorCode::NotFound;
    case EACCES:
    case EPERM: return ErrorCode::PermissionDenied;
    case EEXIST: return ErrorCode::AlreadyExists;
    case ENOSPC:
    case EDQUOT: return ErrorCode::NoSpace;
    case EROFS: return ErrorCode::ReadOnlyFilesystem;
    case ENOMEM: return ErrorCode::OutOfMemory;
    default: return ErrorCode::IoError;
    }
}

[[nodiscard]] Unexpected<Error> errno_fail(int err, std::string_view what, const Path& path) {
    std::string msg(what);
    msg += ": ";
    msg += path.native();
    msg += ": ";
    msg += std::strerror(err); // NOLINT(concurrency-mt-unsafe)
    return fail(code_for_errno(err), std::move(msg));
}

// Name of an archive without its archive extension ("photos.tar.gz" -> "photos").
[[nodiscard]] std::string archive_stem(const Path& archive_file) {
    const std::string name = archive_file.filename().native();
    const std::string lower = lowercase_ascii(name);
    constexpr std::array<std::string_view, 14> kSuffixes = {
        ".tar.gz", ".tar.bz2", ".tar.xz", ".tar.zst", ".tgz", ".tbz2", ".txz",
        ".zip",    ".7z",      ".tar",    ".rar",     ".cbz", ".jar",  ".apk",
    };
    for (std::string_view sfx : kSuffixes) {
        if (lower.size() > sfx.size() && lower.ends_with(sfx)) {
            return name.substr(0, name.size() - sfx.size());
        }
    }
    std::string stem(ops::split_extension(name, false).stem);
    if (stem.empty() || stem == "." || stem == "..") {
        stem = "archive";
    }
    return stem;
}

[[nodiscard]] bool lexists(const Path& p) {
    struct stat st {};
    return ::lstat(p.c_str(), &st) == 0;
}

// Publishes `tmp` as `final_path` without replacing anything (S6-style).
[[nodiscard]] Result<void> publish_no_replace(const Path& tmp, const Path& final_path) {
    if (::renameat2(AT_FDCWD, tmp.c_str(), AT_FDCWD, final_path.c_str(), RENAME_NOREPLACE) == 0) {
        return ok();
    }
    int err = errno;
    if (err == EINVAL || err == ENOSYS) { // filesystems without RENAME_NOREPLACE
        if (::link(tmp.c_str(), final_path.c_str()) == 0) {
            (void)::unlink(tmp.c_str());
            return ok();
        }
        err = errno;
    }
    return errno_fail(err, "archive: cannot publish", final_path);
}

constexpr std::size_t kIoChunk = std::size_t{256} * 1024U;

struct ArchiveWriter {
    struct ::archive* ptr = archive_write_new();
    ArchiveWriter() = default;
    ~ArchiveWriter() {
        if (ptr != nullptr) {
            archive_write_free(ptr);
        }
    }
    ArchiveWriter(const ArchiveWriter&) = delete;
    ArchiveWriter& operator=(const ArchiveWriter&) = delete;
    ArchiveWriter(ArchiveWriter&&) = delete;
    ArchiveWriter& operator=(ArchiveWriter&&) = delete;
};

struct EntryGuard {
    struct ::archive_entry* ptr = archive_entry_new();
    EntryGuard() = default;
    ~EntryGuard() {
        if (ptr != nullptr) {
            archive_entry_free(ptr);
        }
    }
    EntryGuard(const EntryGuard&) = delete;
    EntryGuard& operator=(const EntryGuard&) = delete;
    EntryGuard(EntryGuard&&) = delete;
    EntryGuard& operator=(EntryGuard&&) = delete;
};

class UniqueFd {
public:
    explicit UniqueFd(int fd = -1) noexcept : fd_(fd) {}
    UniqueFd(const UniqueFd&) = delete;
    UniqueFd& operator=(const UniqueFd&) = delete;
    UniqueFd(UniqueFd&&) = delete;
    UniqueFd& operator=(UniqueFd&&) = delete;
    ~UniqueFd() { reset(); }
    void reset() noexcept {
        if (fd_ >= 0) {
            ::close(fd_);
        }
        fd_ = -1;
    }
    [[nodiscard]] int get() const noexcept { return fd_; }

private:
    int fd_;
};

[[nodiscard]] Unexpected<Error> archive_fail(struct ::archive* a, std::string_view what) {
    std::string msg(what);
    const char* err = a != nullptr ? archive_error_string(a) : nullptr;
    if (err != nullptr) {
        msg += ": ";
        msg += err;
    }
    return fail(ErrorCode::IoError, std::move(msg));
}

[[nodiscard]] Result<void> configure_writer(struct ::archive* a,
                                            const CreateArchiveOptions& options) {
    int rc = ARCHIVE_OK;
    std::string module;
    switch (options.format) {
    case ArchiveFormat::Zip:
        rc = archive_write_set_format_zip(a);
        module = "zip";
        break;
    case ArchiveFormat::TarZst:
        rc = archive_write_set_format_pax_restricted(a);
        if (rc == ARCHIVE_OK) {
            rc = archive_write_add_filter_zstd(a);
        }
        module = "zstd";
        break;
    case ArchiveFormat::TarGz:
        rc = archive_write_set_format_pax_restricted(a);
        if (rc == ARCHIVE_OK) {
            rc = archive_write_add_filter_gzip(a);
        }
        module = "gzip";
        break;
    case ArchiveFormat::SevenZ:
        rc = archive_write_set_format_7zip(a);
        module = "7zip";
        break;
    }
    if (rc != ARCHIVE_OK && rc != ARCHIVE_WARN) {
        std::string msg = "archive: format not supported by this libarchive: ";
        msg += to_string(options.format);
        return fail(ErrorCode::Unsupported, std::move(msg));
    }
    if (options.compression_level >= 0) {
        const int level = std::clamp(options.compression_level, 0, 9);
        const std::string value = std::to_string(level);
        // Best effort: a backend that rejects the option keeps its default level.
        (void)archive_write_set_option(a, module.c_str(), "compression-level", value.c_str());
    }
    return ok();
}

// One item to store: host path and its name inside the archive.
struct PlannedEntry {
    Path host;
    std::string inner;
    struct stat st {};
};

// Collects the entries of every source (pre-order, lstat, links not followed). Skips the
// archive's own temp/final paths and, unless include_hidden, dot-entries below the top level.
[[nodiscard]] Result<std::vector<PlannedEntry>> plan_entries(Span<const Path> sources,
                                                             const CreateArchiveOptions& options,
                                                             const Path& skip_a, const Path& skip_b,
                                                             const std::stop_token& stop) {
    std::vector<PlannedEntry> out;
    std::unordered_set<std::string> top_names;
    for (const Path& src : sources) {
        if (src.empty() || !src.is_absolute()) {
            return fail(ErrorCode::InvalidArgument, "archive: sources must be absolute paths");
        }
        const Path norm = src.lexically_normal();
        std::string top = norm.filename().native();
        if (top.empty()) {
            return fail(ErrorCode::InvalidArgument, "archive: cannot archive " + norm.native());
        }
        if (!top_names.insert(top).second) {
            return fail(ErrorCode::InvalidArgument, "archive: two sources are named " + top);
        }
        struct stat st {};
        if (::lstat(norm.c_str(), &st) != 0) {
            return errno_fail(errno, "archive: cannot read", norm);
        }
        std::vector<PlannedEntry> todo;
        todo.push_back(PlannedEntry{norm, top, st});
        while (!todo.empty()) {
            if (stop.stop_requested()) {
                return fail(ErrorCode::Cancelled, "archive: cancelled");
            }
            PlannedEntry e = std::move(todo.back());
            todo.pop_back();
            if (e.host == skip_a || e.host == skip_b) {
                continue;
            }
            const bool is_dir = S_ISDIR(e.st.st_mode);
            if (!is_dir && !S_ISREG(e.st.st_mode) && !S_ISLNK(e.st.st_mode)) {
                continue; // FIFOs, sockets, devices are not archived
            }
            if (is_dir) {
                std::error_code ec;
                std::filesystem::directory_iterator it(e.host, ec);
                if (ec) {
                    return fail(ec == std::errc::permission_denied ? ErrorCode::PermissionDenied
                                                                   : ErrorCode::IoError,
                                "archive: cannot list " + e.host.native());
                }
                std::vector<PlannedEntry> kids;
                for (const auto& de : it) {
                    const std::string nm = de.path().filename().native();
                    if (!options.include_hidden && !nm.empty() && nm.front() == '.') {
                        continue;
                    }
                    struct stat cst {};
                    if (::lstat(de.path().c_str(), &cst) != 0) {
                        return errno_fail(errno, "archive: cannot read", de.path());
                    }
                    kids.push_back(PlannedEntry{de.path(), e.inner + "/" + nm, cst});
                }
                // Reverse name order on the stack gives sorted pre-order output.
                std::sort(
                    kids.begin(), kids.end(),
                    [](const PlannedEntry& a, const PlannedEntry& b) { return a.inner > b.inner; });
                for (PlannedEntry& k : kids) {
                    todo.push_back(std::move(k));
                }
            }
            out.push_back(std::move(e));
        }
    }
    return out;
}

[[nodiscard]] Result<void> write_entry(struct ::archive* a, const PlannedEntry& e,
                                       std::vector<char>& buf, ArchiveProgress& progress,
                                       const ArchiveProgressCallback& on_progress,
                                       const std::stop_token& stop) {
    EntryGuard entry;
    if (entry.ptr == nullptr) {
        return fail(ErrorCode::OutOfMemory, "archive: archive_entry_new failed");
    }
    archive_entry_copy_stat(entry.ptr, &e.st);
    archive_entry_set_pathname(entry.ptr, e.inner.c_str());
    // Regular files are opened before the header so an unreadable file fails cleanly.
    const UniqueFd fd(S_ISREG(e.st.st_mode)
                          ? ::open(e.host.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NOCTTY)
                          : -1);
    if (S_ISREG(e.st.st_mode) && fd.get() < 0) {
        return errno_fail(errno, "archive: cannot open", e.host);
    }
    if (S_ISLNK(e.st.st_mode)) {
        std::string target(static_cast<std::size_t>(std::max<off_t>(e.st.st_size, 0)) + 256U, '\0');
        const ssize_t n = ::readlink(e.host.c_str(), target.data(), target.size());
        if (n < 0) {
            return errno_fail(errno, "archive: cannot read link", e.host);
        }
        target.resize(static_cast<std::size_t>(n));
        archive_entry_set_symlink(entry.ptr, target.c_str());
        archive_entry_set_size(entry.ptr, 0);
    } else if (S_ISDIR(e.st.st_mode)) {
        archive_entry_set_size(entry.ptr, 0);
    }
    if (archive_write_header(a, entry.ptr) < ARCHIVE_WARN) {
        return archive_fail(a, "archive: cannot write header for " + e.inner);
    }
    if (fd.get() >= 0) {
        for (;;) {
            if (stop.stop_requested()) {
                return fail(ErrorCode::Cancelled, "archive: cancelled");
            }
            const ssize_t n = ::read(fd.get(), buf.data(), buf.size());
            if (n < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return errno_fail(errno, "archive: read failed", e.host);
            }
            if (n == 0) {
                break;
            }
            if (archive_write_data(a, buf.data(), static_cast<std::size_t>(n)) < 0) {
                return archive_fail(a, "archive: write failed");
            }
            progress.bytes_done += static_cast<std::uint64_t>(n);
            if (on_progress) {
                on_progress(progress);
            }
        }
    }
    if (archive_write_finish_entry(a) < ARCHIVE_WARN) {
        return archive_fail(a, "archive: cannot finish entry " + e.inner);
    }
    return ok();
}

[[nodiscard]] Result<std::pair<Path, int>> make_temp_beside(const Path& final_path) {
    const Path dir = final_path.parent_path();
    std::random_device rd;
    std::mt19937_64 rng((static_cast<std::uint64_t>(rd()) << 32U) ^ rd());
    for (int attempt = 0; attempt < 16; ++attempt) {
        std::array<char, 17> tag{};
        std::snprintf(tag.data(), tag.size(), "%016llx",
                      static_cast<unsigned long long>(rng())); // NOLINT(google-runtime-int)
        const Path tmp = dir / ("." + final_path.filename().native() + ".navigator-" +
                                std::string(tag.data(), 8) + ".part");
        const int fd =
            ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (fd >= 0) {
            return std::pair<Path, int>{tmp, fd};
        }
        if (errno != EEXIST) {
            return errno_fail(errno, "archive: cannot create temp file in", dir);
        }
    }
    return fail(ErrorCode::IoError, "archive: no free temp name in " + dir.native());
}

// ---- smart extraction -----------------------------------------------------------------------

struct ScanSummary {
    std::set<std::string> roots;
    bool single_root_is_dir = false;
    std::size_t entries = 0;
    std::uint64_t bytes = 0;
};

[[nodiscard]] Result<ScanSummary> summarize_archive(const Path& archive_file,
                                                    const std::stop_token& stop) {
    ArchiveReader reader;
    if (reader.ptr == nullptr) {
        return fail(ErrorCode::OutOfMemory, "archive: archive_read_new failed");
    }
    if (archive_read_open_filename(reader.ptr, archive_file.c_str(), 16384) != ARCHIVE_OK) {
        return archive_fail(reader.ptr, "archive: cannot open " + archive_file.native());
    }
    ScanSummary sum;
    std::set<std::string> dir_roots;
    struct archive_entry* entry = nullptr;
    int rc = ARCHIVE_OK;
    while ((rc = archive_read_next_header(reader.ptr, &entry)) == ARCHIVE_OK) {
        if (stop.stop_requested()) {
            return fail(ErrorCode::Cancelled, "archive: cancelled");
        }
        const char* raw = archive_entry_pathname(entry);
        const std::string norm = raw != nullptr ? normalize_inner(raw) : std::string{};
        if (is_safe_inner_path(norm)) {
            const std::size_t slash = norm.find('/');
            const std::string top = norm.substr(0, slash);
            sum.roots.insert(top);
            if (slash != std::string::npos || archive_entry_filetype(entry) == AE_IFDIR) {
                dir_roots.insert(top);
            }
            ++sum.entries;
            const auto sz = archive_entry_size(entry);
            sum.bytes += sz > 0 ? static_cast<std::uint64_t>(sz) : 0U;
        }
        archive_read_data_skip(reader.ptr);
    }
    if (rc != ARCHIVE_EOF) {
        return archive_fail(reader.ptr, "archive: corrupt or unreadable archive");
    }
    sum.single_root_is_dir = sum.roots.size() == 1 && dir_roots.contains(*sum.roots.begin());
    return sum;
}

[[nodiscard]] Result<void> write_all(int fd, const char* data, std::size_t len, const Path& p) {
    while (len > 0) {
        const ssize_t n = ::write(fd, data, len);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return errno_fail(errno, "archive: write failed", p);
        }
        data += n;
        len -= static_cast<std::size_t>(n);
    }
    return ok();
}

// True when `target` (a symlink stored at `link_inner`) resolves lexically inside the root.
[[nodiscard]] bool symlink_stays_inside(std::string_view link_inner, std::string_view target) {
    if (target.empty() || target.front() == '/') {
        return false;
    }
    std::vector<std::string_view> stack;
    std::string_view base = link_inner;
    const std::size_t last = base.rfind('/');
    base = last == std::string_view::npos ? std::string_view{} : base.substr(0, last);
    auto push_parts = [&stack](std::string_view s) {
        std::size_t pos = 0;
        while (pos <= s.size()) {
            const std::size_t slash = s.find('/', pos);
            const std::size_t end = slash == std::string_view::npos ? s.size() : slash;
            const std::string_view part = s.substr(pos, end - pos);
            if (part == "..") {
                if (stack.empty()) {
                    return false;
                }
                stack.pop_back();
            } else if (!part.empty() && part != ".") {
                stack.push_back(part);
            }
            if (slash == std::string_view::npos) {
                break;
            }
            pos = slash + 1;
        }
        return true;
    };
    return push_parts(base) && push_parts(target);
}

class SmartExtractor {
public:
    SmartExtractor(Path root, ArchiveProgress& progress, const ArchiveProgressCallback& on_progress,
                   const std::stop_token& stop)
        : root_(std::move(root)), progress_(progress), on_progress_(on_progress), stop_(stop) {}

    [[nodiscard]] Result<std::vector<Path>> run(const Path& archive_file) {
        ArchiveReader reader;
        if (reader.ptr == nullptr) {
            return fail(ErrorCode::OutOfMemory, "archive: archive_read_new failed");
        }
        if (archive_read_open_filename(reader.ptr, archive_file.c_str(), 16384) != ARCHIVE_OK) {
            return archive_fail(reader.ptr, "archive: cannot open " + archive_file.native());
        }
        std::vector<char> buf(kIoChunk);
        struct archive_entry* entry = nullptr;
        int rc = ARCHIVE_OK;
        while ((rc = archive_read_next_header(reader.ptr, &entry)) == ARCHIVE_OK) {
            if (stop_.stop_requested()) {
                return fail(ErrorCode::Cancelled, "archive: cancelled");
            }
            const char* raw = archive_entry_pathname(entry);
            const std::string norm = raw != nullptr ? normalize_inner(raw) : std::string{};
            if (!is_safe_inner_path(norm) || passes_through_link(norm)) {
                archive_read_data_skip(reader.ptr); // Zip Slip: skipped
                continue;
            }
            const Path out = root_ / norm;
            progress_.current_entry = out;
            auto r = extract_one(reader.ptr, entry, norm, out, buf);
            if (!r) {
                return Unexpected<Error>(std::move(r.error()));
            }
            ++progress_.entries_done;
            if (on_progress_) {
                on_progress_(progress_);
            }
        }
        if (rc != ARCHIVE_EOF) {
            return archive_fail(reader.ptr, "archive: corrupt or unreadable archive");
        }
        return std::move(created_);
    }

private:
    [[nodiscard]] bool passes_through_link(std::string_view norm) const {
        std::size_t pos = norm.find('/');
        while (pos != std::string_view::npos) {
            if (links_.contains(std::string(norm.substr(0, pos)))) {
                return true;
            }
            pos = norm.find('/', pos + 1);
        }
        return links_.contains(std::string(norm));
    }

    [[nodiscard]] Result<void> ensure_dirs(const Path& dir) {
        if (dir == root_) {
            return ok();
        }
        struct stat st {};
        if (::lstat(dir.c_str(), &st) == 0) {
            if (S_ISDIR(st.st_mode)) {
                return ok();
            }
            return fail(ErrorCode::AlreadyExists, "archive: not a folder: " + dir.native());
        }
        auto parent = ensure_dirs(dir.parent_path());
        if (!parent) {
            return parent;
        }
        if (::mkdir(dir.c_str(), 0755) != 0 && errno != EEXIST) {
            return errno_fail(errno, "archive: cannot create folder", dir);
        }
        created_.push_back(dir);
        return ok();
    }

    [[nodiscard]] Result<void> extract_one(struct ::archive* a, struct ::archive_entry* entry,
                                           const std::string& norm, const Path& out,
                                           std::vector<char>& buf) {
        auto parents = ensure_dirs(out.parent_path());
        if (!parents) {
            return parents;
        }
        const auto mode = static_cast<mode_t>(archive_entry_perm(entry)) & 0777U;
        const auto ftype = archive_entry_filetype(entry);
        if (const char* hard = archive_entry_hardlink(entry); hard != nullptr) {
            const std::string target = normalize_inner(hard);
            if (is_safe_inner_path(target) && files_.contains(target)) {
                if (::link((root_ / target).c_str(), out.c_str()) != 0) {
                    return errno_fail(errno, "archive: cannot create hard link", out);
                }
                files_.insert(norm);
                created_.push_back(out);
            }
            archive_read_data_skip(a);
            return ok();
        }
        if (ftype == AE_IFDIR) {
            struct stat st {};
            if (::lstat(out.c_str(), &st) == 0) {
                if (!S_ISDIR(st.st_mode)) {
                    return fail(ErrorCode::AlreadyExists, "archive: name taken: " + out.native());
                }
            } else if (::mkdir(out.c_str(), mode | 0700U) != 0) {
                return errno_fail(errno, "archive: cannot create folder", out);
            } else {
                created_.push_back(out);
            }
            archive_read_data_skip(a);
            return ok();
        }
        if (ftype == AE_IFLNK) {
            const char* target = archive_entry_symlink(entry);
            if (target != nullptr && symlink_stays_inside(norm, target)) {
                if (::symlink(target, out.c_str()) != 0) {
                    return errno_fail(errno, "archive: cannot create link", out);
                }
                links_.insert(norm);
                created_.push_back(out);
            } else {
                links_.insert(norm); // escaping link: skipped, and nothing may pass through it
            }
            archive_read_data_skip(a);
            return ok();
        }
        if (ftype != AE_IFREG) {
            archive_read_data_skip(a); // devices, FIFOs, sockets: never extracted
            return ok();
        }
        UniqueFd fd(::open(out.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC,
                           (mode | 0600U) & 0777U));
        if (fd.get() < 0) {
            return errno_fail(errno, "archive: cannot create file", out);
        }
        created_.push_back(out);
        files_.insert(norm);
        for (;;) {
            if (stop_.stop_requested()) {
                return fail(ErrorCode::Cancelled, "archive: cancelled");
            }
            const la_ssize_t n = archive_read_data(a, buf.data(), buf.size());
            if (n < 0) {
                return archive_fail(a, "archive: read error in " + norm);
            }
            if (n == 0) {
                break;
            }
            auto w = write_all(fd.get(), buf.data(), static_cast<std::size_t>(n), out);
            if (!w) {
                return w;
            }
            progress_.bytes_done += static_cast<std::uint64_t>(n);
            if (on_progress_) {
                on_progress_(progress_);
            }
        }
        (void)::fchmod(fd.get(), mode); // exact bits (umask-independent), setuid/setgid dropped
        if (archive_entry_mtime_is_set(entry) != 0) {
            std::array<struct timespec, 2> times{};
            times[0].tv_nsec = UTIME_OMIT;
            times[1].tv_sec = archive_entry_mtime(entry);
            times[1].tv_nsec = archive_entry_mtime_nsec(entry);
            (void)::futimens(fd.get(), times.data());
        }
        return ok();
    }

    Path root_;
    ArchiveProgress& progress_;
    const ArchiveProgressCallback& on_progress_;
    const std::stop_token& stop_;
    std::vector<Path> created_;
    std::unordered_set<std::string> files_; // regular files extracted (hard-link targets)
    std::unordered_set<std::string> links_; // symlink entries (extracted or refused)
};

#endif

} // namespace

Result<Path> create_archive(Span<const Path> sources, const Path& archive_file,
                            const CreateArchiveOptions& options,
                            const ArchiveProgressCallback& on_progress,
                            const std::stop_token& stop) {
#if defined(NAVIGATOR_HAVE_LIBARCHIVE) && NAVIGATOR_HAVE_LIBARCHIVE
    try {
        if (sources.empty()) {
            return fail(ErrorCode::InvalidArgument, "archive: nothing to archive");
        }
        if (archive_file.empty() || !archive_file.is_absolute() || !archive_file.has_filename()) {
            return fail(ErrorCode::InvalidArgument, "archive: destination must be absolute");
        }
        const Path dest = archive_file.lexically_normal();
        struct stat dst {};
        if (::stat(dest.parent_path().c_str(), &dst) != 0) {
            return errno_fail(errno, "archive: destination folder", dest.parent_path());
        }
        if (!S_ISDIR(dst.st_mode)) {
            return fail(ErrorCode::InvalidArgument, "archive: destination folder is not a folder");
        }
        if (lexists(dest)) {
            return fail(ErrorCode::AlreadyExists, "archive: already exists: " + dest.native());
        }
        if (stop.stop_requested()) {
            return fail(ErrorCode::Cancelled, "archive: cancelled");
        }
        auto temp = make_temp_beside(dest);
        if (!temp) {
            return Unexpected<Error>(std::move(temp.error()));
        }
        const Path tmp_path = temp->first;
        UniqueFd out_fd(temp->second);
        bool published = false;
        struct TempCleanup {
            const Path& path;
            const bool& published;
            TempCleanup(const Path& p, const bool& done) : path(p), published(done) {}
            TempCleanup(const TempCleanup&) = delete;
            TempCleanup& operator=(const TempCleanup&) = delete;
            TempCleanup(TempCleanup&&) = delete;
            TempCleanup& operator=(TempCleanup&&) = delete;
            ~TempCleanup() {
                if (!published) {
                    (void)::unlink(path.c_str()); // our own temp file only (S1d)
                }
            }
        } cleanup{tmp_path, published};

        auto planned = plan_entries(sources, options, tmp_path, dest, stop);
        if (!planned) {
            return Unexpected<Error>(std::move(planned.error()));
        }
        ArchiveProgress progress;
        progress.entries_total = planned->size();
        for (const PlannedEntry& e : *planned) {
            if (S_ISREG(e.st.st_mode)) {
                progress.bytes_total += static_cast<std::uint64_t>(e.st.st_size);
            }
        }
        if (on_progress) {
            on_progress(progress);
        }

        ArchiveWriter writer;
        if (writer.ptr == nullptr) {
            return fail(ErrorCode::OutOfMemory, "archive: archive_write_new failed");
        }
        auto cfg = configure_writer(writer.ptr, options);
        if (!cfg) {
            return Unexpected<Error>(std::move(cfg.error()));
        }
        if (archive_write_open_fd(writer.ptr, out_fd.get()) != ARCHIVE_OK) {
            return archive_fail(writer.ptr, "archive: cannot open output");
        }
        std::vector<char> buf(kIoChunk);
        for (const PlannedEntry& e : *planned) {
            if (stop.stop_requested()) {
                return fail(ErrorCode::Cancelled, "archive: cancelled");
            }
            progress.current_entry = e.host;
            auto w = write_entry(writer.ptr, e, buf, progress, on_progress, stop);
            if (!w) {
                return Unexpected<Error>(std::move(w.error()));
            }
            ++progress.entries_done;
            if (on_progress) {
                on_progress(progress);
            }
        }
        if (archive_write_close(writer.ptr) != ARCHIVE_OK) {
            return archive_fail(writer.ptr, "archive: cannot finish archive");
        }
        if (::fsync(out_fd.get()) != 0) {
            return errno_fail(errno, "archive: fsync failed", tmp_path);
        }
        // Archives get the usual file mode (0666 & ~umask), not the temp file's 0600.
        const mode_t mask = ::umask(0);
        ::umask(mask);
        (void)::fchmod(out_fd.get(), 0666U & ~mask);
        out_fd.reset();
        auto pub = publish_no_replace(tmp_path, dest);
        if (!pub) {
            return Unexpected<Error>(std::move(pub.error()));
        }
        published = true;
        return Path(dest);
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::OutOfMemory, "archive: out of memory");
    }
#else
    (void)sources;
    (void)archive_file;
    (void)options;
    (void)on_progress;
    (void)stop;
    return fail(ErrorCode::Unsupported, "archive: built without libarchive support");
#endif
}

Result<SmartExtractResult> extract_smart(const Path& archive_file, const Path& dest_dir,
                                         const ArchiveProgressCallback& on_progress,
                                         const std::stop_token& stop) {
#if defined(NAVIGATOR_HAVE_LIBARCHIVE) && NAVIGATOR_HAVE_LIBARCHIVE
    try {
        if (archive_file.empty() || !archive_file.is_absolute() || dest_dir.empty() ||
            !dest_dir.is_absolute()) {
            return fail(ErrorCode::InvalidArgument, "archive: paths must be absolute");
        }
        struct stat ast {};
        if (::stat(archive_file.c_str(), &ast) != 0) {
            return errno_fail(errno, "archive: cannot open", archive_file);
        }
        struct stat dst {};
        if (::stat(dest_dir.c_str(), &dst) != 0) {
            return errno_fail(errno, "archive: destination folder", dest_dir);
        }
        if (!S_ISDIR(dst.st_mode)) {
            return fail(ErrorCode::InvalidArgument, "archive: destination is not a folder");
        }
        auto summary = summarize_archive(archive_file, stop);
        if (!summary) {
            return Unexpected<Error>(std::move(summary.error()));
        }
        const Path dest = dest_dir.lexically_normal();
        SmartExtractResult result;
        Path root = dest;
        const bool direct = summary->single_root_is_dir && !lexists(dest / *summary->roots.begin());
        if (!direct) {
            const std::string base = archive_stem(archive_file);
            std::string name = base;
            unsigned n = 1;
            while (::mkdir((dest / name).c_str(), 0755) != 0) {
                if (errno != EEXIST) {
                    return errno_fail(errno, "archive: cannot create folder", dest / name);
                }
                if (++n > 10000) {
                    return fail(ErrorCode::AlreadyExists, "archive: no free folder name");
                }
                name = ops::keep_both_name(base, n, true);
            }
            root = dest / name;
            result.created_subfolder = true;
            result.extracted_paths.push_back(root);
        }
        result.output_root = root;
        ArchiveProgress progress;
        progress.entries_total = summary->entries;
        progress.bytes_total = summary->bytes;
        if (on_progress) {
            on_progress(progress);
        }
        SmartExtractor extractor(root, progress, on_progress, stop);
        auto created = extractor.run(archive_file);
        if (!created) {
            return Unexpected<Error>(std::move(created.error()));
        }
        for (Path& p : *created) {
            result.extracted_paths.push_back(std::move(p));
        }
        return result;
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::OutOfMemory, "archive: out of memory");
    }
#else
    (void)archive_file;
    (void)dest_dir;
    (void)on_progress;
    (void)stop;
    return fail(ErrorCode::Unsupported, "archive: built without libarchive support");
#endif
}

} // namespace navigator::archive

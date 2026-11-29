// navigator/properties.hpp
//
// Purpose: v0.2.0 Properties & File Hashes contracts:
//            - FileProperties & POSIX rwx/special permission bit manipulation
//            - /proc/*/fd locking-process discovery (LockerProcess)
//            - Pure C++20/23 CRC32, MD5, SHA-1, SHA-256, SHA-512 digest computation with
//              progress callbacks, cancellation, and paste-to-compare normalization.
//          No SDL, no OpenSSL, no UI dependencies.
// Owner:   contracts (header); POSIX/proc in src/platform/file_props.cpp (role: platform);
//          cryptographic hashes in src/ops/hash.cpp (role: ops).
// Thread-safety: Value types and inline helpers are pure and thread-safe. read_file_properties(),
//                apply_posix_mode(), find_locking_processes(), and compute_hashes() perform
//                blocking I/O and must run off the UI thread.
// Errors:  navigator::Result (types.hpp). Cancelled operations return ErrorCode::Cancelled.
#pragma once

#include <algorithm>
#include <cstdint>
#include <functional>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include <navigator/fs.hpp>
#include <navigator/types.hpp>

namespace navigator::properties {

// ---------------------------------------------------------------------------------------------
// POSIX Permissions
// ---------------------------------------------------------------------------------------------

struct PosixMode {
    static constexpr std::uint32_t kOwnerRead = 0400U;
    static constexpr std::uint32_t kOwnerWrite = 0200U;
    static constexpr std::uint32_t kOwnerExec = 0100U;
    static constexpr std::uint32_t kGroupRead = 0040U;
    static constexpr std::uint32_t kGroupWrite = 0020U;
    static constexpr std::uint32_t kGroupExec = 0010U;
    static constexpr std::uint32_t kOtherRead = 0004U;
    static constexpr std::uint32_t kOtherWrite = 0002U;
    static constexpr std::uint32_t kOtherExec = 0001U;
    static constexpr std::uint32_t kSetUid = 04000U;
    static constexpr std::uint32_t kSetGid = 02000U;
    static constexpr std::uint32_t kSticky = 01000U;
    static constexpr std::uint32_t kPermMask = 07777U;

    std::uint32_t bits = 0; // low 12 permission/special bits (mode & 07777)

    [[nodiscard]] constexpr bool owner_read() const noexcept { return (bits & kOwnerRead) != 0U; }
    [[nodiscard]] constexpr bool owner_write() const noexcept { return (bits & kOwnerWrite) != 0U; }
    [[nodiscard]] constexpr bool owner_exec() const noexcept { return (bits & kOwnerExec) != 0U; }
    [[nodiscard]] constexpr bool group_read() const noexcept { return (bits & kGroupRead) != 0U; }
    [[nodiscard]] constexpr bool group_write() const noexcept { return (bits & kGroupWrite) != 0U; }
    [[nodiscard]] constexpr bool group_exec() const noexcept { return (bits & kGroupExec) != 0U; }
    [[nodiscard]] constexpr bool other_read() const noexcept { return (bits & kOtherRead) != 0U; }
    [[nodiscard]] constexpr bool other_write() const noexcept { return (bits & kOtherWrite) != 0U; }
    [[nodiscard]] constexpr bool other_exec() const noexcept { return (bits & kOtherExec) != 0U; }
    [[nodiscard]] constexpr bool setuid() const noexcept { return (bits & kSetUid) != 0U; }
    [[nodiscard]] constexpr bool setgid() const noexcept { return (bits & kSetGid) != 0U; }
    [[nodiscard]] constexpr bool sticky() const noexcept { return (bits & kSticky) != 0U; }

    constexpr void set_bit(std::uint32_t mask, bool on) noexcept {
        if (on) {
            bits = (bits | mask) & kPermMask;
        } else {
            bits = (bits & ~mask) & kPermMask;
        }
    }

    friend constexpr bool operator==(PosixMode, PosixMode) = default;
};

// Formats as 4 octal digits, e.g. "0755" or "4755". Pure.
[[nodiscard]] inline std::string format_octal_mode(PosixMode mode) {
    const std::uint32_t v = mode.bits & PosixMode::kPermMask;
    std::string out(4, '0');
    out[0] = static_cast<char>('0' + ((v >> 9U) & 7U));
    out[1] = static_cast<char>('0' + ((v >> 6U) & 7U));
    out[2] = static_cast<char>('0' + ((v >> 3U) & 7U));
    out[3] = static_cast<char>('0' + (v & 7U));
    return out;
}

// Parses 3 or 4 octal digits (optional leading "0o"/"0O"). Returns nullopt on invalid input. Pure.
[[nodiscard]] inline std::optional<PosixMode> parse_octal_mode(std::string_view text) noexcept {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) {
        text.remove_prefix(1);
    }
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) {
        text.remove_suffix(1);
    }
    if (text.size() >= 2 && text[0] == '0' && (text[1] == 'o' || text[1] == 'O')) {
        text.remove_prefix(2);
    }
    if (text.size() < 3 || text.size() > 4) {
        return std::nullopt;
    }
    std::uint32_t val = 0;
    for (const char c : text) {
        if (c < '0' || c > '7') {
            return std::nullopt;
        }
        val = (val << 3U) | static_cast<std::uint32_t>(c - '0');
    }
    return PosixMode{val & PosixMode::kPermMask};
}

// Formats as 9-character POSIX mode string, e.g. "rwxr-xr-x" or "rwsr-sr-t". Pure.
[[nodiscard]] inline std::string format_symbolic_mode(PosixMode mode) {
    std::string s(9, '-');
    s[0] = mode.owner_read() ? 'r' : '-';
    s[1] = mode.owner_write() ? 'w' : '-';
    if (mode.setuid()) {
        s[2] = mode.owner_exec() ? 's' : 'S';
    } else {
        s[2] = mode.owner_exec() ? 'x' : '-';
    }
    s[3] = mode.group_read() ? 'r' : '-';
    s[4] = mode.group_write() ? 'w' : '-';
    if (mode.setgid()) {
        s[5] = mode.group_exec() ? 's' : 'S';
    } else {
        s[5] = mode.group_exec() ? 'x' : '-';
    }
    s[6] = mode.other_read() ? 'r' : '-';
    s[7] = mode.other_write() ? 'w' : '-';
    if (mode.sticky()) {
        s[8] = mode.other_exec() ? 't' : 'T';
    } else {
        s[8] = mode.other_exec() ? 'x' : '-';
    }
    return s;
}

// ---------------------------------------------------------------------------------------------
// File Metadata & Locking Processes (implemented in src/platform/file_props.cpp)
// ---------------------------------------------------------------------------------------------

struct FileProperties {
    Path path;
    std::string name;
    fs::EntryKind kind = fs::EntryKind::Unknown;
    fs::EntryKind target_kind = fs::EntryKind::Unknown;
    bool dangling_symlink = false;
    Path symlink_target;
    std::string mime_type;
    std::uint64_t size = 0;
    std::uint64_t disk_bytes = 0;
    std::uint64_t hardlink_count = 0;
    FileId id;
    PosixMode mode;
    std::uint32_t uid = 0;
    std::uint32_t gid = 0;
    std::string owner_name;
    std::string group_name;
    bool can_chmod = false;
    Timestamp atime{};
    Timestamp mtime{};
    Timestamp ctime{};
    Timestamp btime{};

    friend bool operator==(const FileProperties&, const FileProperties&) = default;
};

struct LockerProcess {
    std::int32_t pid = 0;
    std::string name;
    std::string cmdline;
    std::string user;
    int fd = -1;
    bool writable = false;

    friend bool operator==(const LockerProcess&, const LockerProcess&) = default;
};

// Reads extended metadata (stat/statx, readlink, getpwuid_r/getgrgid_r). Blocking I/O.
[[nodiscard]] Result<FileProperties> read_file_properties(const Path& path,
                                                          bool follow_symlinks = false);

// Updates POSIX permission bits on `path` (and descendants when `recursive` is true).
// Errors: InvalidArgument, NotFound, PermissionDenied, Cancelled, IoError.
[[nodiscard]] Result<void> apply_posix_mode(const Path& path, PosixMode mode,
                                            bool recursive = false,
                                            const std::stop_token& stop = {});

// Scans accessible `/proc/*/fd` entries to list processes currently holding `path` (or files
// underneath `path` if it is a directory) open. Unreadable PIDs are skipped cleanly.
[[nodiscard]] Result<std::vector<LockerProcess>>
find_locking_processes(const Path& path, const std::stop_token& stop = {});

// ---------------------------------------------------------------------------------------------
// Cryptographic & Checksum Hashes (implemented in src/ops/hash.cpp, pure C++20)
// ---------------------------------------------------------------------------------------------

enum class HashAlgorithm : std::uint8_t {
    Crc32 = 0,
    Md5 = 1,
    Sha1 = 2,
    Sha256 = 3,
    Sha512 = 4,
};

inline constexpr std::size_t kHashAlgorithmCount = 5;

[[nodiscard]] constexpr std::string_view to_string(HashAlgorithm algo) noexcept {
    switch (algo) {
    case HashAlgorithm::Crc32: return "crc32";
    case HashAlgorithm::Md5: return "md5";
    case HashAlgorithm::Sha1: return "sha1";
    case HashAlgorithm::Sha256: return "sha256";
    case HashAlgorithm::Sha512: return "sha512";
    }
    return "sha256";
}

[[nodiscard]] constexpr std::size_t hash_hex_length(HashAlgorithm algo) noexcept {
    switch (algo) {
    case HashAlgorithm::Crc32: return 8;
    case HashAlgorithm::Md5: return 32;
    case HashAlgorithm::Sha1: return 40;
    case HashAlgorithm::Sha256: return 64;
    case HashAlgorithm::Sha512: return 128;
    }
    return 64;
}

// Trims ASCII whitespace and lowercases hex characters. Returns empty if empty or non-hex. Pure.
[[nodiscard]] inline std::string normalize_hash_hex(std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t' || text.front() == '\n' ||
                             text.front() == '\r')) {
        text.remove_prefix(1);
    }
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\n' ||
                             text.back() == '\r')) {
        text.remove_suffix(1);
    }
    if (text.empty()) {
        return {};
    }
    std::string out;
    out.reserve(text.size());
    for (const char c : text) {
        if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')) {
            out.push_back(c);
        } else if (c >= 'A' && c <= 'F') {
            out.push_back(static_cast<char>(c - 'A' + 'a'));
        } else {
            return {};
        }
    }
    return out;
}

// True when both inputs are valid non-empty hex digests with identical normalized text. Pure.
[[nodiscard]] inline bool hashes_match(std::string_view a, std::string_view b) {
    const std::string na = normalize_hash_hex(a);
    const std::string nb = normalize_hash_hex(b);
    return !na.empty() && na == nb;
}

struct HashDigest {
    HashAlgorithm algorithm = HashAlgorithm::Sha256;
    std::string hex; // lowercase hex

    friend bool operator==(const HashDigest&, const HashDigest&) = default;
};

struct HashProgress {
    std::uint64_t bytes_done = 0;
    std::uint64_t bytes_total = 0;

    [[nodiscard]] double fraction() const noexcept {
        if (bytes_total == 0) {
            return 0.0;
        }
        return std::clamp(static_cast<double>(bytes_done) / static_cast<double>(bytes_total), 0.0,
                          1.0);
    }
};

using HashProgressCallback = std::function<void(const HashProgress&)>;

struct HashResult {
    Path path;
    std::uint64_t bytes_hashed = 0;
    std::vector<HashDigest> digests;

    [[nodiscard]] std::optional<std::string_view> find(HashAlgorithm algo) const noexcept {
        for (const HashDigest& d : digests) {
            if (d.algorithm == algo) {
                return std::string_view{d.hex};
            }
        }
        return std::nullopt;
    }

    friend bool operator==(const HashResult&, const HashResult&) = default;
};

// Computes all requested `algorithms` (empty span = all 5 algorithms) in a single streaming pass
// over `file`. Honours `stop` and reports progress. Blocking I/O (run off UI thread).
[[nodiscard]] Result<HashResult> compute_hashes(const Path& file,
                                                Span<const HashAlgorithm> algorithms = {},
                                                const HashProgressCallback& on_progress = {},
                                                const std::stop_token& stop = {});

// Pure in-memory digest computation (for tests and clipboard/buffer checks).
[[nodiscard]] HashResult compute_hashes_memory(Span<const std::uint8_t> data,
                                               Span<const HashAlgorithm> algorithms = {});

} // namespace navigator::properties

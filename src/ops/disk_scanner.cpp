// src/ops/disk_scanner.cpp: navigator/disk_usage.hpp scanner (v0.2.0).
//
// scan_disk_usage() walks a tree with a small pool of worker threads. Every directory is one
// task: a worker opens it (O_DIRECTORY | O_NOFOLLOW), reads it with fstatat(AT_SYMLINK_NOFOLLOW)
// (symlinks are counted as links, never followed), records its files as leaves and queues its
// sub-directories. Hard links (st_nlink > 1) are counted once per (st_dev, st_ino) when
// ScanOptions::deduplicate_hardlinks is set: later sightings stay in the tree with 0 bytes.
// Which sighting wins is decided by scan order and is therefore not deterministic across runs;
// the totals are. Sizes are aggregated bottom-up on the calling thread after the pool drains, and
// children are sorted by size (sort_tree_by_size, src/core).
//
// Thread-safety: no global state. Within one scan the task queue, the hard-link set and the
// progress throttle are guarded by mutexes; counters are atomics. on_progress runs on a worker.
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_set>
#include <utility>
#include <vector>

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <navigator/disk_usage.hpp>
#include <navigator/fs.hpp>
#include <navigator/organizer.hpp>

namespace navigator::disk_usage {
namespace {

using Clock = std::chrono::steady_clock;

constexpr std::size_t kMaxThreads = 16;

struct InodeKey {
    std::uint64_t dev = 0;
    std::uint64_t ino = 0;
    friend bool operator==(const InodeKey&, const InodeKey&) = default;
};

struct InodeKeyHash {
    std::size_t operator()(const InodeKey& k) const noexcept {
        return std::hash<std::uint64_t>{}(k.ino * 0x9E3779B97F4A7C15ULL ^ k.dev);
    }
};

[[nodiscard]] ErrorCode code_for_errno(int err) {
    switch (err) {
    case ENOENT:
    case ENOTDIR: return ErrorCode::NotFound;
    case EACCES:
    case EPERM: return ErrorCode::PermissionDenied;
    case ENOMEM: return ErrorCode::OutOfMemory;
    default: return ErrorCode::IoError;
    }
}

// Treemap colour hint from the organizer's kind token (stable across releases):
// 0 folder, 1 image, 2 video, 3 audio, 4 document, 5 archive, 6 code, 7 program, 8 other.
[[nodiscard]] std::uint8_t color_bucket_for(const std::string& name, bool is_dir, bool is_exec) {
    if (is_dir) {
        return 0;
    }
    fs::DirEntry e;
    e.name = name;
    e.kind = fs::EntryKind::File;
    e.mode = is_exec ? (S_IFREG | 0755U) : (S_IFREG | 0644U);
    const std::string kind = organizer::classify_kind(e);
    static constexpr std::array<std::string_view, 8> kTokens = {
        "folder", "image", "video", "audio", "document", "archive", "code", "program"};
    for (std::size_t i = 0; i < kTokens.size(); ++i) {
        if (kind == kTokens[i]) {
            return static_cast<std::uint8_t>(i);
        }
    }
    return 8;
}

// A directory under construction. Owned by its parent's `dirs`; the scan's root by the scanner.
struct WorkDir {
    std::string name;
    Path path;
    std::size_t depth = 0;
    std::uint64_t own_logical = 0; // files (and links) directly inside
    std::uint64_t own_disk = 0;
    std::uint64_t own_files = 0;
    std::vector<DiskNode> files;
    std::vector<std::unique_ptr<WorkDir>> dirs;
    std::mutex mu; // guards `dirs` while workers append (each WorkDir is filled by one worker)
};

class Scanner {
public:
    Scanner(const ScanOptions& options, const ScanProgressCallback& on_progress,
            const std::stop_token& stop, std::uint64_t root_dev)
        : options_(options), on_progress_(on_progress), stop_(stop), root_dev_(root_dev) {}

    void run(WorkDir& root) {
        {
            const std::lock_guard lock(mu_);
            queue_.push_back(&root);
            pending_ = 1;
        }
        std::size_t n = options_.max_threads;
        if (n == 0) {
            n = std::max<std::size_t>(1, std::thread::hardware_concurrency());
        }
        n = std::clamp<std::size_t>(n, 1, kMaxThreads);
        std::vector<std::jthread> pool;
        pool.reserve(n);
        for (std::size_t i = 0; i < n; ++i) {
            pool.emplace_back([this] { worker(); });
        }
        pool.clear(); // joins
        report(true, {});
    }

    [[nodiscard]] bool cancelled() const noexcept { return stop_.stop_requested(); }
    [[nodiscard]] std::uint64_t skipped() const noexcept { return skipped_.load(); }
    [[nodiscard]] std::uint64_t deduplicated() const noexcept { return deduped_.load(); }

private:
    void worker() {
        for (;;) {
            WorkDir* dir = nullptr;
            {
                std::unique_lock lock(mu_);
                cv_.wait(lock, [this] { return !queue_.empty() || pending_ == 0 || cancelled(); });
                if (pending_ == 0 || cancelled()) {
                    cv_.notify_all();
                    return;
                }
                dir = queue_.front();
                queue_.pop_front();
            }
            scan_dir(*dir);
            {
                const std::lock_guard lock(mu_);
                --pending_;
            }
            cv_.notify_all();
        }
    }

    void enqueue(WorkDir* dir) {
        {
            const std::lock_guard lock(mu_);
            queue_.push_back(dir);
            ++pending_;
        }
        cv_.notify_one();
    }

    // True when (dev, ino) was seen before (the caller counts 0 bytes).
    [[nodiscard]] bool seen_before(const struct stat& st) {
        if (!options_.deduplicate_hardlinks || st.st_nlink <= 1) {
            return false;
        }
        const std::lock_guard lock(links_mu_);
        const bool inserted = links_
                                  .insert(InodeKey{static_cast<std::uint64_t>(st.st_dev),
                                                   static_cast<std::uint64_t>(st.st_ino)})
                                  .second;
        if (!inserted) {
            deduped_.fetch_add(1);
        }
        return !inserted;
    }

    void scan_dir(WorkDir& dir) {
        if (cancelled()) {
            return;
        }
        const int fd =
            ::open(dir.path.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC | O_NOCTTY);
        if (fd < 0) {
            skipped_.fetch_add(1);
            return;
        }
        DIR* d = ::fdopendir(fd);
        if (d == nullptr) {
            ::close(fd);
            skipped_.fetch_add(1);
            return;
        }
        dirs_.fetch_add(1);
        std::size_t since_check = 0;
        for (;;) {
            if (++since_check >= 256) {
                since_check = 0;
                if (cancelled()) {
                    break;
                }
                report(false, dir.path);
            }
            errno = 0;
            const dirent* ent = ::readdir(d); // NOLINT(concurrency-mt-unsafe): one DIR per thread
            if (ent == nullptr) {
                if (errno != 0) {
                    skipped_.fetch_add(1);
                }
                break;
            }
            const std::string_view nm(ent->d_name);
            if (nm == "." || nm == "..") {
                continue;
            }
            if (!options_.include_hidden && nm.front() == '.') {
                continue;
            }
            struct stat st {};
            if (::fstatat(::dirfd(d), ent->d_name, &st, AT_SYMLINK_NOFOLLOW) != 0) {
                skipped_.fetch_add(1);
                continue;
            }
            const std::string name(nm);
            if (S_ISDIR(st.st_mode)) {
                auto child = std::make_unique<WorkDir>();
                child->name = name;
                child->path = dir.path / name;
                child->depth = dir.depth + 1;
                const bool other_fs = options_.stay_on_filesystem &&
                                      static_cast<std::uint64_t>(st.st_dev) != root_dev_;
                const bool too_deep = options_.max_depth != 0 && child->depth > options_.max_depth;
                WorkDir* raw = child.get();
                {
                    const std::lock_guard lock(dir.mu);
                    dir.dirs.push_back(std::move(child));
                }
                if (!other_fs && !too_deep) {
                    enqueue(raw);
                }
                continue;
            }
            const bool dup = seen_before(st);
            DiskNode leaf;
            leaf.name = name;
            leaf.path = dir.path / name;
            leaf.file_count = 1;
            if (!dup) {
                leaf.logical_bytes = static_cast<std::uint64_t>(st.st_size);
                leaf.disk_bytes = static_cast<std::uint64_t>(st.st_blocks) * 512U;
            }
            leaf.color_bucket = color_bucket_for(name, false, (st.st_mode & 0111U) != 0U);
            dir.own_logical += leaf.logical_bytes;
            dir.own_disk += leaf.disk_bytes;
            ++dir.own_files;
            files_.fetch_add(1);
            bytes_.fetch_add(leaf.logical_bytes);
            dir.files.push_back(std::move(leaf));
        }
        ::closedir(d);
    }

    void report(bool force, const Path& current) {
        if (!on_progress_) {
            return;
        }
        std::unique_lock lock(progress_mu_, std::defer_lock);
        if (force) {
            lock.lock();
        } else if (!lock.try_lock()) {
            return;
        }
        const auto now = Clock::now();
        if (!force && now - last_report_ < options_.progress_interval) {
            return;
        }
        last_report_ = now;
        ScanProgress p;
        p.bytes_scanned = bytes_.load();
        p.files_scanned = files_.load();
        p.dirs_scanned = dirs_.load();
        p.skipped_errors = skipped_.load();
        p.current_dir = current;
        on_progress_(p);
    }

    const ScanOptions& options_;
    const ScanProgressCallback& on_progress_;
    const std::stop_token& stop_;
    std::uint64_t root_dev_;

    std::mutex mu_;
    std::condition_variable cv_;
    std::deque<WorkDir*> queue_;
    std::size_t pending_ = 0; // queued + running directory tasks

    std::mutex links_mu_;
    std::unordered_set<InodeKey, InodeKeyHash> links_;

    std::mutex progress_mu_;
    Clock::time_point last_report_{};

    std::atomic<std::uint64_t> bytes_{0};
    std::atomic<std::uint64_t> files_{0};
    std::atomic<std::uint64_t> dirs_{0};
    std::atomic<std::uint64_t> skipped_{0};
    std::atomic<std::uint64_t> deduped_{0};
};

// Converts a finished WorkDir tree into DiskNodes with aggregated totals (post-order, iterative
// over the explicit child lists so very deep trees do not exhaust the stack).
[[nodiscard]] DiskNode build_node(WorkDir& root) {
    struct Frame {
        WorkDir* dir;
        DiskNode node;
        std::size_t next_child = 0;
    };
    std::vector<Frame> stack;
    auto open_frame = [](WorkDir& w) {
        Frame f{&w, DiskNode{}, 0};
        f.node.name = w.name;
        f.node.path = w.path;
        f.node.is_directory = true;
        f.node.logical_bytes = w.own_logical;
        f.node.disk_bytes = w.own_disk;
        f.node.file_count = w.own_files;
        f.node.children.reserve(w.files.size() + w.dirs.size());
        for (DiskNode& leaf : w.files) {
            f.node.children.push_back(std::move(leaf));
        }
        w.files.clear();
        return f;
    };
    stack.push_back(open_frame(root));
    for (;;) {
        Frame& top = stack.back();
        if (top.next_child < top.dir->dirs.size()) {
            WorkDir& child = *top.dir->dirs[top.next_child++];
            stack.push_back(open_frame(child));
            continue;
        }
        DiskNode done = std::move(top.node);
        top.dir->dirs.clear();
        stack.pop_back();
        if (stack.empty()) {
            return done;
        }
        DiskNode& parent = stack.back().node;
        parent.logical_bytes += done.logical_bytes;
        parent.disk_bytes += done.disk_bytes;
        parent.file_count += done.file_count;
        parent.dir_count += done.dir_count + 1;
        parent.children.push_back(std::move(done));
    }
}

[[nodiscard]] Result<struct stat> check_root(const Path& root) {
    if (root.empty() || !root.is_absolute()) {
        return fail(ErrorCode::InvalidArgument, "disk usage: path must be absolute");
    }
    struct stat st {};
    if (::stat(root.c_str(), &st) != 0) {
        const int err = errno;
        return fail(code_for_errno(err), "disk usage: cannot stat " + root.native());
    }
    if (!S_ISDIR(st.st_mode)) {
        return fail(ErrorCode::InvalidArgument, "disk usage: not a directory: " + root.native());
    }
    if (::access(root.c_str(), R_OK | X_OK) != 0) {
        return fail(ErrorCode::PermissionDenied, "disk usage: cannot read " + root.native());
    }
    return st;
}

} // namespace

Result<ScanResult> scan_disk_usage(const Path& root, const ScanOptions& options,
                                   const ScanProgressCallback& on_progress,
                                   const std::stop_token& stop) {
    const auto start = Clock::now();
    auto st = check_root(root);
    if (!st) {
        return fail(st.error().code, st.error().message);
    }
    const Path norm = root.lexically_normal();
    // A symlink given as the root is resolved once, so the walk below never follows links.
    std::error_code ec;
    Path real = std::filesystem::canonical(norm, ec);
    if (ec) {
        real = norm;
    }
    WorkDir top;
    top.name = norm.has_filename() ? norm.filename().native() : norm.native();
    if (top.name.empty()) {
        top.name = norm.native();
    }
    top.path = real;
    Scanner scanner(options, on_progress, stop, static_cast<std::uint64_t>(st->st_dev));
    scanner.run(top);
    if (scanner.cancelled()) {
        return fail(ErrorCode::Cancelled, "disk usage: cancelled");
    }
    ScanResult result;
    result.root = build_node(top);
    result.root.path = norm;
    // Children keep the resolved prefix only when the root itself was a link; rebase them.
    if (real != norm) {
        struct Rebase {
            static void apply(DiskNode& n, const Path& from, const Path& to) {
                for (DiskNode& c : n.children) {
                    c.path = to / c.path.lexically_relative(from);
                    apply(c, from, to);
                }
            }
        };
        Rebase::apply(result.root, real, norm);
    }
    sort_tree_by_size(result.root, true);
    result.skipped_errors = scanner.skipped();
    result.hardlinks_deduplicated = scanner.deduplicated();
    result.elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start);
    return result;
}

Result<std::uint64_t> measure_folder_size(const Path& folder, bool use_disk_bytes,
                                          const std::stop_token& stop) {
    auto st = check_root(folder);
    if (!st) {
        return fail(st.error().code, st.error().message);
    }
    const auto root_dev = static_cast<std::uint64_t>(st->st_dev);
    std::unordered_set<InodeKey, InodeKeyHash> links;
    std::uint64_t total = 0;
    std::vector<Path> todo{folder.lexically_normal()};
    std::size_t since_check = 0;
    while (!todo.empty()) {
        if (stop.stop_requested()) {
            return fail(ErrorCode::Cancelled, "folder size: cancelled");
        }
        const Path dir = std::move(todo.back());
        todo.pop_back();
        const int fd =
            ::open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC | O_NOCTTY);
        if (fd < 0) {
            continue; // unreadable sub-folder: skipped, like the scanner
        }
        DIR* d = ::fdopendir(fd);
        if (d == nullptr) {
            ::close(fd);
            continue;
        }
        while (const dirent* ent = ::readdir(d)) { // NOLINT(concurrency-mt-unsafe)
            if (++since_check >= 1024) {
                since_check = 0;
                if (stop.stop_requested()) {
                    ::closedir(d);
                    return fail(ErrorCode::Cancelled, "folder size: cancelled");
                }
            }
            const std::string_view nm(ent->d_name);
            if (nm == "." || nm == "..") {
                continue;
            }
            struct stat est {};
            if (::fstatat(::dirfd(d), ent->d_name, &est, AT_SYMLINK_NOFOLLOW) != 0) {
                continue;
            }
            if (S_ISDIR(est.st_mode)) {
                if (static_cast<std::uint64_t>(est.st_dev) == root_dev) {
                    todo.push_back(dir / std::string(nm));
                }
                continue;
            }
            if (est.st_nlink > 1 && !links
                                         .insert(InodeKey{static_cast<std::uint64_t>(est.st_dev),
                                                          static_cast<std::uint64_t>(est.st_ino)})
                                         .second) {
                continue;
            }
            total += use_disk_bytes ? static_cast<std::uint64_t>(est.st_blocks) * 512U
                                    : static_cast<std::uint64_t>(est.st_size);
        }
        ::closedir(d);
    }
    return total;
}

} // namespace navigator::disk_usage

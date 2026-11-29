// navigator/disk_usage.hpp
//
// Purpose: v0.2.0 Disk Usage & Interactive Squarified Treemap contract:
//            - Pure squarified treemap layout, tree sorting, and largest-items flattening
//              (implemented in src/core/treemap.cpp).
//            - Multi-threaded, hardlink-deduplicated, std::stop_token-cancellable filesystem
//              scanner and folder-size measurement (implemented in src/ops/disk_scanner.cpp).
//          No SDL, no UI dependencies.
// Owner:   contracts (header); squarify/tree helpers in src/core (role: core-fs); scanner in
//          src/ops (role: ops).
// Thread-safety: DiskNode, TreemapBounds, TreemapRect, FlatEntry, ScanOptions, ScanProgress, and
//                ScanResult are plain values. Pure functions (squarify, squarify_children,
//                sort_tree_by_size, flatten_largest) are reentrant on any thread.
//                scan_disk_usage() and measure_folder_size() perform blocking I/O and must run off
//                the UI thread; `on_progress` is invoked from a worker thread.
// Errors:  navigator::Result (types.hpp). Cancelled scans fail with ErrorCode::Cancelled.
#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <stop_token>
#include <string>
#include <vector>

#include <navigator/types.hpp>

namespace navigator::disk_usage {

struct DiskNode {
    std::string name;
    Path path;
    std::uint64_t logical_bytes = 0;
    std::uint64_t disk_bytes = 0; // st_blocks * 512 for allocated size
    std::uint64_t file_count = 0;
    std::uint64_t dir_count = 0;
    bool is_directory = false;
    std::uint8_t color_bucket = 0; // extension/type color hint for treemap rendering
    std::vector<DiskNode> children;

    [[nodiscard]] constexpr std::uint64_t
    effective_bytes(bool use_disk_bytes = true) const noexcept {
        return use_disk_bytes ? disk_bytes : logical_bytes;
    }

    friend bool operator==(const DiskNode&, const DiskNode&) = default;
};

struct TreemapBounds {
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;

    friend constexpr bool operator==(TreemapBounds, TreemapBounds) = default;
};

struct TreemapRect {
    std::size_t child_index = 0; // index into the input weights / node.children
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;
    std::uint64_t bytes = 0;
    double fraction = 0.0; // share of total positive weights [0.0, 1.0]

    friend constexpr bool operator==(TreemapRect, TreemapRect) = default;
};

struct FlatEntry {
    Path path;
    std::string name;
    std::uint64_t bytes = 0;
    bool is_directory = false;
    double fraction = 0.0; // share relative to root total bytes

    friend bool operator==(const FlatEntry&, const FlatEntry&) = default;
};

// Computes a squarified treemap layout inside `bounds` for positive weights. Zero-weight items
// are omitted from the result; negative/zero bounds return empty. Pure (src/core/treemap.cpp).
[[nodiscard]] std::vector<TreemapRect> squarify(Span<const std::uint64_t> weights,
                                                TreemapBounds bounds);

// Convenience wrapper that squarifies `node.children` by effective_bytes(use_disk_bytes).
// Pure (src/core/treemap.cpp).
[[nodiscard]] std::vector<TreemapRect> squarify_children(const DiskNode& node, TreemapBounds bounds,
                                                         bool use_disk_bytes = true);

// Recursively sorts every node's children in descending byte order (ties broken by name).
// Pure (src/core/treemap.cpp).
void sort_tree_by_size(DiskNode& root, bool use_disk_bytes = true);

// Collects the `limit` largest entries under `root` in descending size order.
// Pure (src/core/treemap.cpp).
[[nodiscard]] std::vector<FlatEntry> flatten_largest(const DiskNode& root, std::size_t limit = 100,
                                                     bool include_directories = false,
                                                     bool use_disk_bytes = true);

struct ScanOptions {
    bool stay_on_filesystem = true;    // do not cross st_dev mount boundaries
    bool deduplicate_hardlinks = true; // count each (st_dev, st_ino) with nlink > 1 once
    bool include_hidden = true;
    std::size_t max_threads = 0; // 0 = auto hardware concurrency
    std::size_t max_depth = 0;   // 0 = unlimited
    std::chrono::milliseconds progress_interval{100};

    friend bool operator==(const ScanOptions&, const ScanOptions&) = default;
};

struct ScanProgress {
    std::uint64_t bytes_scanned = 0;
    std::uint64_t files_scanned = 0;
    std::uint64_t dirs_scanned = 0;
    std::uint64_t skipped_errors = 0;
    Path current_dir;
};

using ScanProgressCallback = std::function<void(const ScanProgress&)>;

struct ScanResult {
    DiskNode root;
    std::uint64_t skipped_errors = 0;
    std::uint64_t hardlinks_deduplicated = 0;
    std::chrono::milliseconds elapsed{0};
    bool cancelled = false;
};

// Scans `root` off the UI thread with hardlink deduplication and optional progress reporting.
// Errors: InvalidArgument (empty/relative or non-directory), NotFound, PermissionDenied, Cancelled.
[[nodiscard]] Result<ScanResult> scan_disk_usage(const Path& root, const ScanOptions& options = {},
                                                 const ScanProgressCallback& on_progress = {},
                                                 const std::stop_token& stop = {});

// Measures total recursive size of `folder` (used for optional folder-size column calculation).
// Errors: InvalidArgument, NotFound, PermissionDenied, Cancelled.
[[nodiscard]] Result<std::uint64_t> measure_folder_size(const Path& folder,
                                                        bool use_disk_bytes = false,
                                                        const std::stop_token& stop = {});

} // namespace navigator::disk_usage

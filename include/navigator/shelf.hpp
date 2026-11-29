// navigator/shelf.hpp
//
// Purpose: v0.2.0 Staging Shelf ("Raf") model: an ordered, deduplicated basket of paths collected
//          across folders for batch Copy Here, Move Here, Compress Here, or Clear actions.
//          No SDL, no UI dependencies.
// Owner:   contracts (header); implementation in src/core (role: core-fs), tests in tests/core.
// Thread-safety: ShelfItem and Shelf are plain values. Distinct instances may be used on any
//                thread; one instance is UI-thread owned or externally synchronized.
//                prune_missing() performs stat I/O on disk when called without a predicate.
// Errors:  Pure container operations never throw; duplicates are ignored and capacity is capped at
//          kMaxShelfItems.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include <navigator/types.hpp>

namespace navigator::shelf {

inline constexpr std::size_t kMaxShelfItems = 1024;

struct ShelfItem {
    Path path;
    std::string display_name;
    bool is_directory = false;
    std::uint64_t size = 0;

    friend bool operator==(const ShelfItem&, const ShelfItem&) = default;
};

class Shelf {
public:
    Shelf() = default;

    // Adds one item if not already present and within kMaxShelfItems. Returns number added (0/1).
    std::size_t add(const Path& path, bool is_directory = false, std::uint64_t size = 0);
    // Adds items in order, skipping duplicates and stopping at kMaxShelfItems. Returns added count.
    std::size_t add_many(Span<const ShelfItem> items);
    std::size_t add_paths(Span<const Path> paths);

    // Removes by path or index. Returns true / count removed.
    bool remove(const Path& path);
    std::size_t remove_many(Span<const Path> paths);
    bool remove_at(std::size_t index);

    // Reorders an item from `from_index` to `to_index`. Returns false if indices are invalid/equal.
    bool move_item(std::size_t from_index, std::size_t to_index);
    void clear() noexcept;

    // Updates entries whose path matches `old_path` or lies beneath `old_path`. Returns count
    // updated (and deduplicates if `new_path` already exists on the shelf).
    std::size_t relocate(const Path& old_path, const Path& new_path);

    // Drops entries for which `exists_fn(path)` returns false. Returns count removed.
    std::size_t prune_missing(const std::function<bool(const Path&)>& exists_fn);
    // Convenience overload using filesystem lstat/exists (blocking I/O: call off UI thread).
    std::size_t prune_missing();

    [[nodiscard]] bool contains(const Path& path) const;
    [[nodiscard]] bool empty() const noexcept { return items_.empty(); }
    [[nodiscard]] std::size_t size() const noexcept { return items_.size(); }
    [[nodiscard]] Span<const ShelfItem> items() const noexcept { return items_; }
    [[nodiscard]] std::vector<Path> paths() const;
    [[nodiscard]] std::uint64_t total_bytes() const noexcept;
    [[nodiscard]] std::uint64_t revision() const noexcept { return revision_; }

    friend bool operator==(const Shelf& a, const Shelf& b) noexcept { return a.items_ == b.items_; }

private:
    std::vector<ShelfItem> items_;
    std::uint64_t revision_ = 0;
};

} // namespace navigator::shelf

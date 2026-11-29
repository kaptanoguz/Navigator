// src/core/shelf.cpp — v0.2.0 Staging Shelf ("Raf", navigator/shelf.hpp): an ordered,
// deduplicated basket of lexically normalized paths with relocate / prune helpers.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <navigator/path_input.hpp>
#include <navigator/shelf.hpp>

namespace navigator::shelf {
namespace {

// The one comparable form of a shelf path: normalize_absolute() for absolute paths, the lexical
// normal form (no trailing separator) otherwise.
[[nodiscard]] Path normalized(const Path& path) {
    if (path.empty()) {
        return {};
    }
    if (path.is_absolute()) {
        return path_input::normalize_absolute(path);
    }
    Path p = path.lexically_normal();
    std::string s = p.native();
    while (s.size() > 1 && s.back() == '/') {
        s.pop_back();
    }
    return {std::move(s)};
}

[[nodiscard]] std::string display_name_of(const Path& p) {
    std::string name = p.filename().native();
    return name.empty() ? p.native() : name;
}

// True when `p` equals `base` or lies beneath it ("/a" covers "/a/b", not "/ab").
[[nodiscard]] bool covers(std::string_view base, std::string_view p) noexcept {
    if (p.size() < base.size() || p.substr(0, base.size()) != base) {
        return false;
    }
    if (p.size() == base.size()) {
        return true;
    }
    return base == "/" || p[base.size()] == '/';
}

} // namespace

std::size_t Shelf::add(const Path& path, bool is_directory, std::uint64_t size) {
    const ShelfItem item{path, {}, is_directory, size};
    return add_many(Span<const ShelfItem>(&item, 1));
}

std::size_t Shelf::add_many(Span<const ShelfItem> items) {
    std::size_t added = 0;
    for (const ShelfItem& in : items) {
        if (items_.size() >= kMaxShelfItems) {
            break;
        }
        Path p = normalized(in.path);
        if (p.empty() || contains(p)) {
            continue;
        }
        ShelfItem item = in;
        item.display_name = in.display_name.empty() ? display_name_of(p) : in.display_name;
        item.path = std::move(p);
        items_.push_back(std::move(item));
        ++added;
    }
    if (added > 0) {
        ++revision_;
    }
    return added;
}

std::size_t Shelf::add_paths(Span<const Path> paths) {
    std::vector<ShelfItem> items;
    items.reserve(paths.size());
    for (const Path& p : paths) {
        items.push_back(ShelfItem{p, {}, false, 0});
    }
    return add_many(items);
}

bool Shelf::remove(const Path& path) {
    const Path p = normalized(path);
    const auto it =
        std::find_if(items_.begin(), items_.end(), [&](const ShelfItem& i) { return i.path == p; });
    if (it == items_.end()) {
        return false;
    }
    items_.erase(it);
    ++revision_;
    return true;
}

std::size_t Shelf::remove_many(Span<const Path> paths) {
    std::size_t removed = 0;
    for (const Path& p : paths) {
        if (remove(p)) {
            ++removed;
        }
    }
    return removed;
}

bool Shelf::remove_at(std::size_t index) {
    if (index >= items_.size()) {
        return false;
    }
    items_.erase(items_.begin() + static_cast<std::ptrdiff_t>(index));
    ++revision_;
    return true;
}

bool Shelf::move_item(std::size_t from_index, std::size_t to_index) {
    if (from_index >= items_.size() || to_index >= items_.size() || from_index == to_index) {
        return false;
    }
    const auto from = items_.begin() + static_cast<std::ptrdiff_t>(from_index);
    const auto to = items_.begin() + static_cast<std::ptrdiff_t>(to_index);
    if (from_index < to_index) {
        std::rotate(from, from + 1, to + 1);
    } else {
        std::rotate(to, from, from + 1);
    }
    ++revision_;
    return true;
}

void Shelf::clear() noexcept {
    if (!items_.empty()) {
        items_.clear();
        ++revision_;
    }
}

std::size_t Shelf::relocate(const Path& old_path, const Path& new_path) {
    const Path from = normalized(old_path);
    const Path to = normalized(new_path);
    if (from.empty() || to.empty() || from == to) {
        return 0;
    }
    const std::string& from_s = from.native();
    std::size_t updated = 0;
    std::vector<ShelfItem> result;
    result.reserve(items_.size());
    for (ShelfItem& item : items_) {
        if (covers(from_s, item.path.native())) {
            std::string rest = item.path.native().substr(from_s.size());
            if (!rest.empty() && rest.front() == '/') {
                rest.erase(rest.begin());
            }
            Path moved = rest.empty() ? to : normalized(to / rest);
            if (item.path == from) {
                item.display_name = display_name_of(moved);
            }
            item.path = std::move(moved);
            ++updated;
        }
        result.push_back(std::move(item));
    }
    // Deduplicate: the first occurrence of each path keeps its place.
    std::vector<ShelfItem> unique;
    unique.reserve(result.size());
    for (ShelfItem& item : result) {
        const bool dup = std::any_of(unique.begin(), unique.end(),
                                     [&](const ShelfItem& u) { return u.path == item.path; });
        if (!dup) {
            unique.push_back(std::move(item));
        }
    }
    items_ = std::move(unique);
    if (updated > 0) {
        ++revision_;
    }
    return updated;
}

std::size_t Shelf::prune_missing(const std::function<bool(const Path&)>& exists_fn) {
    if (!exists_fn) {
        return 0;
    }
    const auto old_size = items_.size();
    items_.erase(std::remove_if(items_.begin(), items_.end(),
                                [&](const ShelfItem& i) { return !exists_fn(i.path); }),
                 items_.end());
    const std::size_t removed = old_size - items_.size();
    if (removed > 0) {
        ++revision_;
    }
    return removed;
}

std::size_t Shelf::prune_missing() {
    // lstat semantics: a dangling symlink is still an entry. Only a definite "not found" drops
    // an item; permission or I/O errors keep it.
    return prune_missing([](const Path& p) {
        std::error_code ec;
        const auto st = std::filesystem::symlink_status(p, ec);
        if (ec) {
            return ec != std::errc::no_such_file_or_directory && ec != std::errc::not_a_directory;
        }
        return st.type() != std::filesystem::file_type::not_found;
    });
}

bool Shelf::contains(const Path& path) const {
    const Path p = normalized(path);
    return std::any_of(items_.begin(), items_.end(),
                       [&](const ShelfItem& i) { return i.path == p; });
}

std::vector<Path> Shelf::paths() const {
    std::vector<Path> out;
    out.reserve(items_.size());
    for (const ShelfItem& i : items_) {
        out.push_back(i.path);
    }
    return out;
}

std::uint64_t Shelf::total_bytes() const noexcept {
    std::uint64_t total = 0;
    for (const ShelfItem& i : items_) {
        if (i.size > std::numeric_limits<std::uint64_t>::max() - total) {
            return std::numeric_limits<std::uint64_t>::max();
        }
        total += i.size;
    }
    return total;
}

} // namespace navigator::shelf

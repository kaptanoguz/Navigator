// navigator/tags.hpp
//
// Purpose: v0.2.0 Color Tags contract: tag definitions (7 built-in colors + user-defined tags),
//          file/folder tag assignments keyed by normalized Path, lookup/filtering helpers, and
//          lenient atomic JSON persistence (`tags.json`). No SDL, no JSON library types.
// Owner:   contracts (header); implementation in src/core (role: core-fs), tests in tests/core.
// Thread-safety: TagDef and TagStore are plain values; distinct instances may be used on any
//                thread, while concurrent mutation of one TagStore requires external locking.
//                load_tags() and save_tags() perform blocking file I/O (worker threads; startup
//                load and quit save are the documented UI-thread exceptions).
// Errors:  navigator::Result (types.hpp). No exceptions escape these functions.
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include <navigator/appearance.hpp>
#include <navigator/types.hpp>

namespace navigator::tags {

inline constexpr std::string_view kTagsFileName = "tags.json";
inline constexpr std::size_t kMaxTags = 64;
inline constexpr std::size_t kMaxTagNameBytes = 64;

[[nodiscard]] inline Path tags_file(const Path& config_root) { return config_root / kTagsFileName; }

struct TagDef {
    std::string id;
    std::string name;
    appearance::Rgba8 color{};
    bool builtin = false;

    friend bool operator==(const TagDef&, const TagDef&) = default;
};

// Returns the 7 default built-in color tags:
//   "red"    #E5534B
//   "orange" #F0883E
//   "yellow" #D29922
//   "green"  #3FB950
//   "blue"   #58A6FF
//   "purple" #BC8CFF
//   "gray"   #8B949E
[[nodiscard]] std::vector<TagDef> default_tags();

class TagStore {
public:
    // Initializes with the 7 default built-in color tags.
    TagStore();

    // Returns an empty store with no tag definitions (useful for tests and lenient parsing).
    [[nodiscard]] static TagStore empty() noexcept;

    [[nodiscard]] Span<const TagDef> definitions() const noexcept { return defs_; }
    [[nodiscard]] const TagDef* find_tag(std::string_view tag_id) const noexcept;

    // Creates a custom tag (rejects empty/too-long names, duplicate ids, or exceeding kMaxTags).
    Result<TagDef> create_tag(std::string_view name, appearance::Rgba8 color,
                              std::string_view preferred_id = {});
    Result<void> rename_tag(std::string_view tag_id, std::string_view new_name);
    Result<void> recolor_tag(std::string_view tag_id, appearance::Rgba8 new_color);
    // Removes a tag definition and clears all assignments referencing it.
    Result<void> delete_tag(std::string_view tag_id);

    // Assigns/unassigns/toggles a tag for `path` (normalized lexically if absolute).
    // Errors: InvalidArgument (empty path), NotFound (unknown tag_id).
    Result<void> assign(const Path& path, std::string_view tag_id);
    Result<void> unassign(const Path& path, std::string_view tag_id);
    // Returns true if the tag is now assigned to `path`, false if removed.
    Result<bool> toggle(const Path& path, std::string_view tag_id);
    void clear_path(const Path& path);

    [[nodiscard]] bool has_tag(const Path& path, std::string_view tag_id) const;
    [[nodiscard]] std::vector<std::string> tag_ids_for(const Path& path) const;
    [[nodiscard]] std::vector<TagDef> tags_for(const Path& path) const;
    [[nodiscard]] std::vector<Path> paths_with_tag(std::string_view tag_id) const;
    [[nodiscard]] std::size_t count_for_tag(std::string_view tag_id) const noexcept;
    [[nodiscard]] std::size_t tagged_path_count() const noexcept { return assignments_.size(); }

    // Updates assignments when a file or folder is moved/renamed.
    void relocate(const Path& old_path, const Path& new_path);
    // Removes assignments for paths known to no longer exist.
    void remove_missing(Span<const Path> removed_paths);

    [[nodiscard]] std::uint64_t revision() const noexcept { return revision_; }

    friend bool operator==(const TagStore& a, const TagStore& b) noexcept {
        return a.defs_ == b.defs_ && a.assignments_ == b.assignments_;
    }

private:
    std::vector<TagDef> defs_;
    std::map<std::string, std::vector<std::string>> assignments_;
    std::uint64_t revision_ = 0;
};

// JSON v1 (UTF-8, 2-space indent, deterministic).
// Errors: InvalidArgument (invalid JSON object), OutOfMemory.
[[nodiscard]] Result<std::string> to_json(const TagStore& store);
[[nodiscard]] Result<TagStore> from_json(std::string_view text);

// Atomic file I/O (dir 0700, file 0600, temp + fsync + rename; corrupt files moved to ".bad").
[[nodiscard]] Result<TagStore> load_tags(const Path& file);
Result<void> save_tags(const Path& file, const TagStore& store);

} // namespace navigator::tags

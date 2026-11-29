// src/core/tags.cpp — v0.2.0 Color Tags (navigator/tags.hpp): TagStore, the 7 built-in colors,
// tag assignments keyed by lexically normalized paths, and lenient atomic `tags.json` I/O.
#include <algorithm>
#include <array>
#include <cstddef>
#include <map>
#include <new>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <navigator/appearance.hpp>
#include <navigator/fs.hpp>
#include <navigator/path_input.hpp>
#include <navigator/tags.hpp>

#include "document_files.hpp"
#include "json_util.hpp"

namespace navigator::tags {
namespace {

using appearance::Rgba8;
using core::json::as_bytes;
using core::json::as_string;
using core::json::bytes_to_json;
using core::json::dump;
using core::json::InJson;
using core::json::member;
using core::json::OutJson;
using core::json::parse_object;

constexpr int kJsonVersion = 1;

struct BuiltinTag {
    std::string_view id;
    std::string_view name;
    Rgba8 color;
};

constexpr std::array<BuiltinTag, 7> kBuiltins{{
    {"red", "Red", Rgba8{0xE5, 0x53, 0x4B, 0xFF}},
    {"orange", "Orange", Rgba8{0xF0, 0x88, 0x3E, 0xFF}},
    {"yellow", "Yellow", Rgba8{0xD2, 0x99, 0x22, 0xFF}},
    {"green", "Green", Rgba8{0x3F, 0xB9, 0x50, 0xFF}},
    {"blue", "Blue", Rgba8{0x58, 0xA6, 0xFF, 0xFF}},
    {"purple", "Purple", Rgba8{0xBC, 0x8C, 0xFF, 0xFF}},
    {"gray", "Gray", Rgba8{0x8B, 0x94, 0x9E, 0xFF}},
}};

[[nodiscard]] bool is_builtin_id(std::string_view id) noexcept {
    return std::any_of(kBuiltins.begin(), kBuiltins.end(),
                       [id](const BuiltinTag& b) { return b.id == id; });
}

[[nodiscard]] bool is_ascii_space(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

[[nodiscard]] std::string_view trim(std::string_view s) noexcept {
    while (!s.empty() && is_ascii_space(s.front())) {
        s.remove_prefix(1);
    }
    while (!s.empty() && is_ascii_space(s.back())) {
        s.remove_suffix(1);
    }
    return s;
}

// Errors: InvalidArgument for an empty (after trimming), too long, or NUL-containing name.
[[nodiscard]] Result<std::string> validate_name(std::string_view raw) {
    const std::string_view name = trim(raw);
    if (name.empty()) {
        return fail(ErrorCode::InvalidArgument, "tag name is empty");
    }
    if (name.size() > kMaxTagNameBytes) {
        return fail(ErrorCode::InvalidArgument, "tag name is longer than kMaxTagNameBytes");
    }
    if (name.find('\0') != std::string_view::npos) {
        return fail(ErrorCode::InvalidArgument, "tag name contains NUL");
    }
    return std::string(name);
}

[[nodiscard]] bool valid_id(std::string_view id) noexcept {
    if (id.empty() || id.size() > kMaxTagNameBytes) {
        return false;
    }
    return std::none_of(id.begin(), id.end(),
                        [](char c) { return c == '\0' || is_ascii_space(c) || c == '/'; });
}

// "My Tag!" -> "my-tag"; non-ASCII bytes are dropped; empty -> "tag".
[[nodiscard]] std::string slugify(std::string_view name) {
    std::string out;
    bool pending_dash = false;
    for (const char c : name) {
        const auto u = static_cast<unsigned char>(c);
        if ((u >= 'a' && u <= 'z') || (u >= '0' && u <= '9')) {
            if (pending_dash && !out.empty()) {
                out.push_back('-');
            }
            pending_dash = false;
            out.push_back(c);
        } else if (u >= 'A' && u <= 'Z') {
            if (pending_dash && !out.empty()) {
                out.push_back('-');
            }
            pending_dash = false;
            out.push_back(static_cast<char>(u - 'A' + 'a'));
        } else {
            pending_dash = true;
        }
        if (out.size() >= kMaxTagNameBytes - 4) {
            break;
        }
    }
    if (out.empty()) {
        out = "tag";
    }
    return out;
}

// Map key for `path`: normalize_absolute() for absolute paths, the raw text otherwise.
[[nodiscard]] std::string key_of(const Path& path) {
    if (path.is_absolute()) {
        return path_input::normalize_absolute(path).native();
    }
    return path.native();
}

// True when `key` equals `base` or lies beneath it ("/a" covers "/a/b", not "/ab").
[[nodiscard]] bool covers(std::string_view base, std::string_view key) noexcept {
    if (key.size() < base.size() || key.substr(0, base.size()) != base) {
        return false;
    }
    if (key.size() == base.size()) {
        return true;
    }
    return base == "/" || key[base.size()] == '/';
}

[[nodiscard]] bool name_taken(const std::vector<TagDef>& defs, std::string_view name,
                              std::string_view except_id) {
    const std::string folded = fs::fold_name(name);
    return std::any_of(defs.begin(), defs.end(), [&](const TagDef& d) {
        return d.id != except_id && fs::fold_name(d.name) == folded;
    });
}

[[nodiscard]] std::size_t def_index(const std::vector<TagDef>& defs, std::string_view id) {
    const auto it =
        std::find_if(defs.begin(), defs.end(), [id](const TagDef& d) { return d.id == id; });
    return static_cast<std::size_t>(it - defs.begin());
}

// Assigned ids are kept in definition order, so equal stores compare equal however the tags
// were assigned (and JSON round-trips exactly).
void sort_by_definition(const std::vector<TagDef>& defs, std::vector<std::string>& ids) {
    std::stable_sort(ids.begin(), ids.end(), [&](const std::string& a, const std::string& b) {
        return def_index(defs, a) < def_index(defs, b);
    });
}

void merge_ids(const std::vector<TagDef>& defs, std::vector<std::string>& into,
               const std::vector<std::string>& from) {
    for (const std::string& id : from) {
        if (std::find(into.begin(), into.end(), id) == into.end()) {
            into.push_back(id);
        }
    }
    sort_by_definition(defs, into);
}

} // namespace

std::vector<TagDef> default_tags() {
    std::vector<TagDef> out;
    out.reserve(kBuiltins.size());
    for (const BuiltinTag& b : kBuiltins) {
        out.push_back(TagDef{std::string(b.id), std::string(b.name), b.color, true});
    }
    return out;
}

TagStore::TagStore() : defs_(default_tags()) {}

TagStore TagStore::empty() noexcept {
    TagStore store;
    store.defs_.clear();
    return store;
}

const TagDef* TagStore::find_tag(std::string_view tag_id) const noexcept {
    const auto it = std::find_if(defs_.begin(), defs_.end(),
                                 [tag_id](const TagDef& d) { return d.id == tag_id; });
    return it == defs_.end() ? nullptr : &*it;
}

Result<TagDef> TagStore::create_tag(std::string_view name, appearance::Rgba8 color,
                                    std::string_view preferred_id) {
    try {
        auto valid = validate_name(name);
        if (!valid) {
            return Unexpected<Error>(valid.error());
        }
        if (defs_.size() >= kMaxTags) {
            return fail(ErrorCode::InvalidArgument, "too many tags (kMaxTags)");
        }
        if (name_taken(defs_, *valid, {})) {
            return fail(ErrorCode::AlreadyExists, "a tag with this name already exists");
        }
        std::string id;
        if (!preferred_id.empty()) {
            if (!valid_id(preferred_id)) {
                return fail(ErrorCode::InvalidArgument, "invalid tag id");
            }
            if (find_tag(preferred_id) != nullptr) {
                return fail(ErrorCode::AlreadyExists, "tag id already exists");
            }
            id = std::string(preferred_id);
        } else {
            const std::string base = slugify(*valid);
            id = base;
            for (int n = 2; find_tag(id) != nullptr; ++n) {
                id = base + "-" + std::to_string(n);
            }
        }
        TagDef def{std::move(id), std::move(*valid), color, false};
        defs_.push_back(def);
        ++revision_;
        return def;
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::OutOfMemory, "out of memory creating a tag");
    }
}

Result<void> TagStore::rename_tag(std::string_view tag_id, std::string_view new_name) {
    try {
        const auto it = std::find_if(defs_.begin(), defs_.end(),
                                     [tag_id](const TagDef& d) { return d.id == tag_id; });
        if (it == defs_.end()) {
            return fail(ErrorCode::NotFound, "unknown tag id");
        }
        auto valid = validate_name(new_name);
        if (!valid) {
            return Unexpected<Error>(valid.error());
        }
        if (name_taken(defs_, *valid, tag_id)) {
            return fail(ErrorCode::AlreadyExists, "a tag with this name already exists");
        }
        if (it->name != *valid) {
            it->name = std::move(*valid);
            ++revision_;
        }
        return ok();
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::OutOfMemory, "out of memory renaming a tag");
    }
}

Result<void> TagStore::recolor_tag(std::string_view tag_id, appearance::Rgba8 new_color) {
    const auto it = std::find_if(defs_.begin(), defs_.end(),
                                 [tag_id](const TagDef& d) { return d.id == tag_id; });
    if (it == defs_.end()) {
        return fail(ErrorCode::NotFound, "unknown tag id");
    }
    if (it->color != new_color) {
        it->color = new_color;
        ++revision_;
    }
    return ok();
}

Result<void> TagStore::delete_tag(std::string_view tag_id) {
    const auto it = std::find_if(defs_.begin(), defs_.end(),
                                 [tag_id](const TagDef& d) { return d.id == tag_id; });
    if (it == defs_.end()) {
        return fail(ErrorCode::NotFound, "unknown tag id");
    }
    defs_.erase(it);
    for (auto a = assignments_.begin(); a != assignments_.end();) {
        auto& ids = a->second;
        ids.erase(std::remove(ids.begin(), ids.end(), tag_id), ids.end());
        if (ids.empty()) {
            a = assignments_.erase(a);
        } else {
            ++a;
        }
    }
    ++revision_;
    return ok();
}

Result<void> TagStore::assign(const Path& path, std::string_view tag_id) {
    try {
        if (path.empty()) {
            return fail(ErrorCode::InvalidArgument, "empty path");
        }
        if (find_tag(tag_id) == nullptr) {
            return fail(ErrorCode::NotFound, "unknown tag id");
        }
        auto& ids = assignments_[key_of(path)];
        if (std::find(ids.begin(), ids.end(), tag_id) == ids.end()) {
            ids.emplace_back(tag_id);
            sort_by_definition(defs_, ids);
            ++revision_;
        }
        return ok();
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::OutOfMemory, "out of memory assigning a tag");
    }
}

Result<void> TagStore::unassign(const Path& path, std::string_view tag_id) {
    try {
        if (path.empty()) {
            return fail(ErrorCode::InvalidArgument, "empty path");
        }
        if (find_tag(tag_id) == nullptr) {
            return fail(ErrorCode::NotFound, "unknown tag id");
        }
        const auto it = assignments_.find(key_of(path));
        if (it == assignments_.end()) {
            return ok();
        }
        auto& ids = it->second;
        const auto pos = std::find(ids.begin(), ids.end(), tag_id);
        if (pos != ids.end()) {
            ids.erase(pos);
            if (ids.empty()) {
                assignments_.erase(it);
            }
            ++revision_;
        }
        return ok();
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::OutOfMemory, "out of memory removing a tag");
    }
}

Result<bool> TagStore::toggle(const Path& path, std::string_view tag_id) {
    if (path.empty()) {
        return fail(ErrorCode::InvalidArgument, "empty path");
    }
    if (find_tag(tag_id) == nullptr) {
        return fail(ErrorCode::NotFound, "unknown tag id");
    }
    if (has_tag(path, tag_id)) {
        auto r = unassign(path, tag_id);
        if (!r) {
            return Unexpected<Error>(r.error());
        }
        return false;
    }
    auto r = assign(path, tag_id);
    if (!r) {
        return Unexpected<Error>(r.error());
    }
    return true;
}

void TagStore::clear_path(const Path& path) {
    if (path.empty()) {
        return;
    }
    if (assignments_.erase(key_of(path)) > 0) {
        ++revision_;
    }
}

bool TagStore::has_tag(const Path& path, std::string_view tag_id) const {
    if (path.empty()) {
        return false;
    }
    const auto it = assignments_.find(key_of(path));
    if (it == assignments_.end()) {
        return false;
    }
    return std::find(it->second.begin(), it->second.end(), tag_id) != it->second.end();
}

std::vector<std::string> TagStore::tag_ids_for(const Path& path) const {
    if (path.empty()) {
        return {};
    }
    const auto it = assignments_.find(key_of(path));
    if (it == assignments_.end()) {
        return {};
    }
    return it->second;
}

std::vector<TagDef> TagStore::tags_for(const Path& path) const {
    std::vector<TagDef> out;
    const std::vector<std::string> ids = tag_ids_for(path);
    // Definition order, so the UI shows the same tag order everywhere.
    for (const TagDef& d : defs_) {
        if (std::find(ids.begin(), ids.end(), d.id) != ids.end()) {
            out.push_back(d);
        }
    }
    return out;
}

std::vector<Path> TagStore::paths_with_tag(std::string_view tag_id) const {
    std::vector<Path> out;
    for (const auto& [key, ids] : assignments_) {
        if (std::find(ids.begin(), ids.end(), tag_id) != ids.end()) {
            out.emplace_back(key);
        }
    }
    return out;
}

std::size_t TagStore::count_for_tag(std::string_view tag_id) const noexcept {
    std::size_t n = 0;
    for (const auto& entry : assignments_) {
        const auto& ids = entry.second;
        if (std::find(ids.begin(), ids.end(), tag_id) != ids.end()) {
            ++n;
        }
    }
    return n;
}

void TagStore::relocate(const Path& old_path, const Path& new_path) {
    if (old_path.empty() || new_path.empty()) {
        return;
    }
    const std::string from = key_of(old_path);
    const std::string to = key_of(new_path);
    if (from == to) {
        return;
    }
    std::vector<std::pair<std::string, std::vector<std::string>>> moved;
    for (auto it = assignments_.begin(); it != assignments_.end();) {
        if (covers(from, it->first)) {
            std::string suffix = it->first.substr(from.size());
            if (from == "/" && !suffix.empty() && suffix.front() != '/') {
                suffix.insert(suffix.begin(), '/');
            }
            std::string target = to;
            if (!suffix.empty()) {
                if (!target.empty() && target.back() == '/') {
                    target.pop_back();
                }
                target += suffix;
            }
            moved.emplace_back(std::move(target), std::move(it->second));
            it = assignments_.erase(it);
        } else {
            ++it;
        }
    }
    if (moved.empty()) {
        return;
    }
    for (auto& [key, ids] : moved) {
        merge_ids(defs_, assignments_[key], ids);
    }
    ++revision_;
}

void TagStore::remove_missing(Span<const Path> removed_paths) {
    bool changed = false;
    for (const Path& p : removed_paths) {
        if (p.empty()) {
            continue;
        }
        const std::string base = key_of(p);
        for (auto it = assignments_.begin(); it != assignments_.end();) {
            if (covers(base, it->first)) {
                it = assignments_.erase(it);
                changed = true;
            } else {
                ++it;
            }
        }
    }
    if (changed) {
        ++revision_;
    }
}

// ---------------------------------------------------------------------------------------------
// JSON
// ---------------------------------------------------------------------------------------------

// {
//   "version": 1,
//   "tags": [ { "id": "red", "name": "Red", "color": "#E5534B", "builtin": true }, ... ],
//   "assignments": [ { "path": <bytes>, "tags": ["red", ...] }, ... ]   (sorted by path bytes)
// }
Result<std::string> to_json(const TagStore& store) {
    try {
        OutJson root = OutJson::object();
        root["version"] = kJsonVersion;
        OutJson tags = OutJson::array();
        for (const TagDef& d : store.definitions()) {
            OutJson t = OutJson::object();
            t["id"] = d.id;
            t["name"] = d.name;
            t["color"] = appearance::format_hex_color(d.color);
            t["builtin"] = d.builtin;
            tags.push_back(std::move(t));
        }
        root["tags"] = std::move(tags);

        // Gather assignments through the public API (definition order of ids per path).
        std::map<std::string, std::vector<std::string>> by_path;
        for (const TagDef& d : store.definitions()) {
            for (const Path& p : store.paths_with_tag(d.id)) {
                by_path[p.native()].push_back(d.id);
            }
        }
        OutJson assignments = OutJson::array();
        for (const auto& [path, ids] : by_path) {
            OutJson a = OutJson::object();
            a["path"] = bytes_to_json(path);
            OutJson list = OutJson::array();
            for (const std::string& id : ids) {
                list.push_back(id);
            }
            a["tags"] = std::move(list);
            assignments.push_back(std::move(a));
        }
        root["assignments"] = std::move(assignments);
        return dump(root);
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::OutOfMemory, "out of memory serializing tags");
    } catch (const nlohmann::json::exception& e) {
        return fail(ErrorCode::InvalidArgument,
                    std::string("tag names must be valid UTF-8: ") + e.what());
    }
}

Result<TagStore> from_json(std::string_view text) {
    try {
        auto parsed = parse_object(text);
        if (!parsed) {
            return Unexpected<Error>(parsed.error());
        }
        const InJson& root = *parsed;
        const InJson* tags = member(root, "tags");
        // No "tags" array at all: keep the built-in defaults (a hand-written file with only
        // assignments still works). An explicit array, even empty, is taken as is.
        // Built-in tags are recognized by id (the "builtin" member is informational only): they
        // start from TagStore()'s defaults, take the saved name/color, and are deleted when the
        // explicit array no longer lists them.
        TagStore store;
        if (tags != nullptr && tags->is_array()) {
            std::vector<std::string> seen_builtins;
            for (const InJson& t : *tags) {
                const auto id = as_string(member(t, "id"));
                const auto name = as_string(member(t, "name"));
                const auto color_text = as_string(member(t, "color"));
                if (!id || !name || !color_text) {
                    continue;
                }
                const auto color = appearance::parse_hex_color(*color_text);
                if (!color || !valid_id(*id)) {
                    continue;
                }
                if (is_builtin_id(*id)) {
                    if (std::find(seen_builtins.begin(), seen_builtins.end(), *id) !=
                        seen_builtins.end()) {
                        continue;
                    }
                    seen_builtins.push_back(*id);
                    (void)store.rename_tag(*id, *name); // keeps the default on a bad name
                    (void)store.recolor_tag(*id, *color);
                    continue;
                }
                auto created = store.create_tag(*name, *color, *id);
                if (!created && created.error().code == ErrorCode::OutOfMemory) {
                    return Unexpected<Error>(created.error());
                }
                // Other failures (duplicate id/name, bad name, kMaxTags): entry skipped.
            }
            for (const BuiltinTag& b : kBuiltins) {
                if (std::find(seen_builtins.begin(), seen_builtins.end(), b.id) ==
                    seen_builtins.end()) {
                    (void)store.delete_tag(b.id);
                }
            }
        }

        if (const InJson* assignments = member(root, "assignments");
            assignments != nullptr && assignments->is_array()) {
            for (const InJson& a : *assignments) {
                const auto path = as_bytes(member(a, "path"));
                const InJson* ids = member(a, "tags");
                if (!path || path->empty() || ids == nullptr || !ids->is_array()) {
                    continue;
                }
                const Path target(*path);
                for (const InJson& id : *ids) {
                    if (const auto s = as_string(&id)) {
                        auto r = store.assign(target, *s);
                        if (!r && r.error().code == ErrorCode::OutOfMemory) {
                            return Unexpected<Error>(r.error());
                        }
                    }
                }
            }
        }
        return store;
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::OutOfMemory, "out of memory parsing tags");
    }
}

Result<TagStore> load_tags(const Path& file) {
    try {
        auto raw = core::read_document(file);
        if (!raw) {
            return Unexpected<Error>(raw.error());
        }
        auto parsed = from_json(*raw);
        if (!parsed && parsed.error().code == ErrorCode::InvalidArgument) {
            return Unexpected<Error>(core::move_aside_bad(file, parsed.error().message));
        }
        return parsed;
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::OutOfMemory, "out of memory loading tags");
    }
}

Result<void> save_tags(const Path& file, const TagStore& store) {
    auto json = to_json(store);
    if (!json) {
        return Unexpected<Error>(json.error());
    }
    return core::write_atomically(file, *json);
}

} // namespace navigator::tags

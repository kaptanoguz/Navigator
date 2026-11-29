// src/core/aliases.cpp — v0.2.0 Folder Aliases (navigator/aliases.hpp): AliasStore, `@alias`
// expansion, prefix completion, and lenient atomic `aliases.json` I/O. Address-bar
// classification (classify_address_input, tokenize_command) lives in path_input.cpp.
#include <algorithm>
#include <cstddef>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <navigator/aliases.hpp>
#include <navigator/fs.hpp>
#include <navigator/path_input.hpp>

#include "document_files.hpp"
#include "json_util.hpp"

namespace navigator::aliases {
namespace {

using core::json::as_bytes;
using core::json::as_string;
using core::json::bytes_to_json;
using core::json::dump;
using core::json::InJson;
using core::json::member;
using core::json::OutJson;
using core::json::parse_object;

constexpr int kJsonVersion = 1;
constexpr std::size_t kMaxAliasNameBytes = 64;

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

// Trimmed name without one leading '@'.
[[nodiscard]] std::string_view bare_name(std::string_view name) noexcept {
    name = trim(name);
    if (!name.empty() && name.front() == '@') {
        name.remove_prefix(1);
    }
    return name;
}

[[nodiscard]] bool valid_name(std::string_view name) noexcept {
    if (name.empty() || name.size() > kMaxAliasNameBytes || name.front() == '@') {
        return false;
    }
    return std::none_of(name.begin(), name.end(),
                        [](char c) { return c == '/' || c == '\0' || is_ascii_space(c); });
}

} // namespace

Result<void> AliasStore::set(std::string_view name, const Path& target) {
    try {
        const std::string_view n = bare_name(name);
        if (!valid_name(n)) {
            return fail(ErrorCode::InvalidArgument,
                        "alias name must be non-empty without '/', whitespace or NUL");
        }
        if (!target.is_absolute()) {
            return fail(ErrorCode::InvalidArgument, "alias target must be an absolute path");
        }
        Path normalized = path_input::normalize_absolute(target);
        const auto it = std::lower_bound(
            aliases_.begin(), aliases_.end(), n,
            [](const FolderAlias& a, std::string_view key) { return a.name < key; });
        if (it != aliases_.end() && it->name == n) {
            it->target = std::move(normalized);
            return ok();
        }
        if (aliases_.size() >= kMaxAliases) {
            return fail(ErrorCode::InvalidArgument, "too many aliases (kMaxAliases)");
        }
        aliases_.insert(it, FolderAlias{std::string(n), std::move(normalized)});
        return ok();
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::OutOfMemory, "out of memory storing an alias");
    }
}

bool AliasStore::remove(std::string_view name) {
    const std::string_view n = bare_name(name);
    const auto it = std::find_if(aliases_.begin(), aliases_.end(),
                                 [n](const FolderAlias& a) { return a.name == n; });
    if (it == aliases_.end()) {
        return false;
    }
    aliases_.erase(it);
    return true;
}

void AliasStore::clear() noexcept { aliases_.clear(); }

std::optional<Path> AliasStore::lookup(std::string_view name) const {
    const std::string_view n = bare_name(name);
    const auto it = std::find_if(aliases_.begin(), aliases_.end(),
                                 [n](const FolderAlias& a) { return a.name == n; });
    if (it == aliases_.end()) {
        return std::nullopt;
    }
    return it->target;
}

std::optional<Path> AliasStore::resolve_alias_path(std::string_view input) const {
    const std::string_view text = trim(input);
    if (text.size() < 2 || text.front() != '@') {
        return std::nullopt;
    }
    const std::string_view body = text.substr(1);
    const auto slash = body.find('/');
    const std::string_view name = body.substr(0, slash);
    auto target = lookup(name);
    if (!target) {
        return std::nullopt;
    }
    if (slash == std::string_view::npos) {
        return target;
    }
    const std::string_view rest = body.substr(slash + 1);
    if (rest.empty()) {
        return target;
    }
    return path_input::normalize_absolute(*target / Path(std::string(rest)));
}

std::vector<AliasCompletion> AliasStore::complete(std::string_view input,
                                                  std::size_t max_results) const {
    std::vector<AliasCompletion> out;
    std::string_view text = input;
    while (!text.empty() && is_ascii_space(text.front())) {
        text.remove_prefix(1);
    }
    if (text.empty() || text.front() != '@' || text.find('/') != std::string_view::npos) {
        return out;
    }
    const std::size_t limit = max_results == 0 ? 1 : max_results;
    const std::string prefix = fs::fold_name(text.substr(1));
    // aliases_ is sorted by name, so completions come out in name order.
    for (const FolderAlias& a : aliases_) {
        if (out.size() >= limit) {
            break;
        }
        const std::string folded = fs::fold_name(a.name);
        if (folded.compare(0, prefix.size(), prefix) == 0) {
            out.push_back(AliasCompletion{a.name, "@" + a.name + "/", a.target});
        }
    }
    return out;
}

// { "version": 1, "aliases": [ { "name": "proj", "target": <bytes> }, ... ] }  (name order)
Result<std::string> to_json(const AliasStore& store) {
    try {
        OutJson root = OutJson::object();
        root["version"] = kJsonVersion;
        OutJson list = OutJson::array();
        for (const FolderAlias& a : store.all()) {
            OutJson o = OutJson::object();
            o["name"] = a.name;
            o["target"] = bytes_to_json(a.target.native());
            list.push_back(std::move(o));
        }
        root["aliases"] = std::move(list);
        return dump(root);
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::OutOfMemory, "out of memory serializing aliases");
    } catch (const nlohmann::json::exception& e) {
        return fail(ErrorCode::InvalidArgument,
                    std::string("alias names must be valid UTF-8: ") + e.what());
    }
}

Result<AliasStore> from_json(std::string_view text) {
    try {
        auto parsed = parse_object(text);
        if (!parsed) {
            return Unexpected<Error>(parsed.error());
        }
        AliasStore store;
        const InJson* list = member(*parsed, "aliases");
        if (list == nullptr || !list->is_array()) {
            return store;
        }
        for (const InJson& a : *list) {
            const auto name = as_string(member(a, "name"));
            const auto target = as_bytes(member(a, "target"));
            if (!name || !target || store.lookup(*name).has_value()) {
                continue; // first entry of a duplicated name wins
            }
            auto r = store.set(*name, Path(*target));
            if (!r && r.error().code == ErrorCode::OutOfMemory) {
                return Unexpected<Error>(r.error());
            }
        }
        return store;
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::OutOfMemory, "out of memory parsing aliases");
    }
}

Result<AliasStore> load_aliases(const Path& file) {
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
        return fail(ErrorCode::OutOfMemory, "out of memory loading aliases");
    }
}

Result<void> save_aliases(const Path& file, const AliasStore& store) {
    auto json = to_json(store);
    if (!json) {
        return Unexpected<Error>(json.error());
    }
    return core::write_atomically(file, *json);
}

} // namespace navigator::aliases

// src/core/organizer.cpp — v0.2.0 Folder Organizer planner (navigator/organizer.hpp): rule
// matching, template expansion, the path-escape-safe dry-run plan, and `organizer_rules.json`.
// Applying a plan is src/ops (apply_organizer_plan); nothing here touches the filesystem except
// load_rules() / save_rules().
#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <map>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <navigator/fs.hpp>
#include <navigator/organizer.hpp>
#include <navigator/path_input.hpp>

#include "document_files.hpp"
#include "json_util.hpp"
#include "utf8.hpp"

namespace navigator::organizer {
namespace {

using core::json::as_bool;
using core::json::as_integer;
using core::json::as_string;
using core::json::dump;
using core::json::InJson;
using core::json::member;
using core::json::OutJson;
using core::json::parse_object;

constexpr int kJsonVersion = 1;

[[nodiscard]] char32_t ascii_lower(char32_t c) noexcept {
    return (c >= U'A' && c <= U'Z') ? c - U'A' + U'a' : c;
}

[[nodiscard]] std::string ascii_lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

[[nodiscard]] bool is_ascii_space(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

// Extension of a file name without the dot: the text after the last '.', unless that dot is the
// first character (".bashrc" has none) or the last.
[[nodiscard]] std::string_view extension_of(std::string_view name) noexcept {
    const auto dot = name.rfind('.');
    if (dot == std::string_view::npos || dot == 0 || dot + 1 == name.size()) {
        return {};
    }
    return name.substr(dot + 1);
}

[[nodiscard]] std::string_view stem_of(std::string_view name) noexcept {
    const std::string_view ext = extension_of(name);
    if (ext.empty()) {
        return name;
    }
    return name.substr(0, name.size() - ext.size() - 1);
}

struct KindTable {
    std::string_view kind;
    std::array<std::string_view, 40> exts;
};

// Extension -> kind token (lowercase). Kept small and conventional; "program" also covers
// executable files without an extension (see classify_kind).
constexpr std::array<KindTable, 6> kKinds{{
    {"image", {"jpg",  "jpeg", "png", "gif", "bmp", "webp", "tif", "tiff", "svg", "ico", "heic",
               "heif", "avif", "raw", "cr2", "nef", "arw",  "dng", "psd",  "xcf", "jxl", "tga"}},
    {"video",
     {"mp4", "mkv", "avi", "mov", "webm", "wmv", "flv", "m4v", "mpg", "mpeg", "3gp", "ogv", "ts",
      "vob", "mts", "m2ts"}},
    {"audio",
     {"mp3", "wav", "flac", "ogg", "oga", "opus", "m4a", "aac", "wma", "aiff", "aif", "alac", "mid",
      "midi", "ape"}},
    {"document",
     {"pdf", "doc",  "docx", "odt",  "rtf",  "txt",  "md",  "xls",   "xlsx",    "ods", "csv",
      "ppt", "pptx", "odp",  "epub", "mobi", "djvu", "tex", "pages", "numbers", "key", "odg"}},
    {"archive", {"zip", "rar",  "7z", "tar", "gz",  "tgz", "bz2", "tbz2", "xz",  "txz",  "zst",
                 "lz",  "lzma", "z",  "cab", "iso", "img", "dmg", "deb",  "rpm", "zipx", "lz4"}},
    {"code", {"c",    "h",   "cc",   "cpp", "cxx",  "hpp",  "hh",    "rs",    "go",   "py",
              "js",   "mjs", "ts",   "tsx", "jsx",  "java", "kt",    "swift", "rb",   "php",
              "cs",   "sh",  "bash", "zsh", "fish", "lua",  "pl",    "json",  "yaml", "yml",
              "toml", "xml", "html", "css", "scss", "sql",  "cmake", "mk",    "ini",  "vue"}},
}};

constexpr std::array<std::string_view, 8> kProgramExts{"appimage", "run", "bin",        "exe",
                                                       "msi",      "apk", "flatpakref", "snap"};

[[nodiscard]] std::string two_digits(unsigned v) {
    std::array<char, 8> buf{};
    std::snprintf(buf.data(), buf.size(), "%02u", v % 100U);
    return {buf.data()};
}

[[nodiscard]] std::string four_digits(int v) {
    std::array<char, 16> buf{};
    std::snprintf(buf.data(), buf.size(), "%04d", v);
    return {buf.data()};
}

// Comma/space separated extension list, each without a leading dot, lowercased.
[[nodiscard]] std::vector<std::string> extension_list(std::string_view pattern) {
    std::vector<std::string> out;
    std::string cur;
    const auto flush = [&] {
        std::string_view v = cur;
        while (!v.empty() && v.front() == '.') {
            v.remove_prefix(1);
        }
        if (!v.empty()) {
            out.push_back(ascii_lower(v));
        }
        cur.clear();
    };
    for (const char c : pattern) {
        if (c == ',' || c == ';' || is_ascii_space(c)) {
            flush();
        } else {
            cur.push_back(c);
        }
    }
    flush();
    return out;
}

[[nodiscard]] bool eval_condition(const RuleCondition& c, const fs::DirEntry& entry,
                                  Timestamp now) {
    bool result = false;
    switch (c.kind) {
    case ConditionKind::NameGlob: result = match_glob(c.pattern, entry.name); break;
    case ConditionKind::NameContains:
        result = c.pattern.empty() ||
                 fs::fold_name(entry.name).find(fs::fold_name(c.pattern)) != std::string::npos;
        break;
    case ConditionKind::Extension: {
        if (fs::is_directory_like(entry)) {
            break;
        }
        const std::string ext = ascii_lower(extension_of(entry.name));
        if (ext.empty()) {
            break;
        }
        const auto list = extension_list(c.pattern);
        result = std::find(list.begin(), list.end(), ext) != list.end();
        break;
    }
    case ConditionKind::FileKind: {
        const auto kinds = extension_list(c.pattern);
        const std::string kind = classify_kind(entry);
        result = std::find(kinds.begin(), kinds.end(), kind) != kinds.end();
        break;
    }
    case ConditionKind::SizeAtLeast: result = entry.size >= c.numeric_value; break;
    case ConditionKind::SizeAtMost: result = entry.size <= c.numeric_value; break;
    case ConditionKind::OlderThanDays:
    case ConditionKind::NewerThanDays: {
        if (entry.mtime == Timestamp{}) {
            break; // unknown time never matches an age condition
        }
        const auto age = now > entry.mtime ? now - entry.mtime : Timestamp::duration::zero();
        // Saturate: more than ~290 years of days overflows nanoseconds.
        constexpr std::uint64_t kMaxDays = 100'000;
        const auto limit = std::chrono::duration_cast<Timestamp::duration>(
            std::chrono::days(static_cast<std::int64_t>(std::min(c.numeric_value, kMaxDays))));
        result = c.kind == ConditionKind::OlderThanDays ? age >= limit : age <= limit;
        break;
    }
    }
    return c.negate ? !result : result;
}

// Splits on '/' and rejects absolute paths, "..", NUL, and an empty result. "." and empty
// components are dropped. Returns nullopt with `why` on failure.
[[nodiscard]] std::optional<std::vector<std::string>> safe_components(std::string_view text,
                                                                      std::string& why) {
    if (text.find('\0') != std::string_view::npos) {
        why = "target contains NUL";
        return std::nullopt;
    }
    if (!text.empty() && text.front() == '/') {
        why = "target must be relative to the organized folder";
        return std::nullopt;
    }
    std::vector<std::string> parts;
    std::size_t start = 0;
    while (start <= text.size()) {
        const auto slash = text.find('/', start);
        const std::size_t end = slash == std::string_view::npos ? text.size() : slash;
        const std::string_view part = text.substr(start, end - start);
        if (part == "..") {
            why = "target escapes the organized folder ('..')";
            return std::nullopt;
        }
        if (!part.empty() && part != ".") {
            parts.emplace_back(part);
        }
        if (slash == std::string_view::npos) {
            break;
        }
        start = slash + 1;
    }
    return parts;
}

// True when `p` equals `base` or lies beneath it.
[[nodiscard]] bool covers(std::string_view base, std::string_view p) noexcept {
    if (p.size() < base.size() || p.substr(0, base.size()) != base) {
        return false;
    }
    if (p.size() == base.size()) {
        return true;
    }
    return base == "/" || p[base.size()] == '/';
}

[[nodiscard]] bool valid_entry_name(std::string_view name) noexcept {
    return !name.empty() && name != "." && name != ".." &&
           name.find('/') == std::string_view::npos && name.find('\0') == std::string_view::npos;
}

// ---- JSON enum tokens --------------------------------------------------------------------

struct ConditionToken {
    ConditionKind kind;
    std::string_view token;
};

constexpr std::array<ConditionToken, 8> kConditionTokens{{
    {ConditionKind::NameGlob, "name_glob"},
    {ConditionKind::NameContains, "name_contains"},
    {ConditionKind::Extension, "extension"},
    {ConditionKind::FileKind, "file_kind"},
    {ConditionKind::SizeAtLeast, "size_at_least"},
    {ConditionKind::SizeAtMost, "size_at_most"},
    {ConditionKind::OlderThanDays, "older_than_days"},
    {ConditionKind::NewerThanDays, "newer_than_days"},
}};

struct ActionToken {
    ActionKind kind;
    std::string_view token;
};

constexpr std::array<ActionToken, 3> kActionTokens{{
    {ActionKind::MoveToFolder, "move_to_folder"},
    {ActionKind::Rename, "rename"},
    {ActionKind::MoveToTrash, "move_to_trash"},
}};

[[nodiscard]] std::string_view token_of(ConditionKind k) noexcept {
    for (const auto& t : kConditionTokens) {
        if (t.kind == k) {
            return t.token;
        }
    }
    return "extension";
}

[[nodiscard]] std::string_view token_of(ActionKind k) noexcept {
    for (const auto& t : kActionTokens) {
        if (t.kind == k) {
            return t.token;
        }
    }
    return "move_to_folder";
}

[[nodiscard]] std::optional<ConditionKind> condition_from(std::string_view s) noexcept {
    for (const auto& t : kConditionTokens) {
        if (t.token == s) {
            return t.kind;
        }
    }
    return std::nullopt;
}

[[nodiscard]] std::optional<ActionKind> action_from(std::string_view s) noexcept {
    for (const auto& t : kActionTokens) {
        if (t.token == s) {
            return t.kind;
        }
    }
    return std::nullopt;
}

[[nodiscard]] std::optional<OrganizerRule> rule_from_json(const InJson& r, std::size_t index) {
    if (!r.is_object()) {
        return std::nullopt;
    }
    OrganizerRule rule;
    if (const auto id = as_string(member(r, "id")); id && !id->empty()) {
        rule.id = *id;
    } else {
        rule.id = "rule-" + std::to_string(index + 1);
    }
    rule.name = as_string(member(r, "name")).value_or(rule.id);
    rule.enabled = as_bool(member(r, "enabled"), rule.enabled);
    rule.match_all = as_bool(member(r, "match_all"), rule.match_all);
    rule.include_directories = as_bool(member(r, "include_directories"), rule.include_directories);
    rule.include_hidden = as_bool(member(r, "include_hidden"), rule.include_hidden);

    const InJson* action = member(r, "action");
    if (action == nullptr || !action->is_object()) {
        return std::nullopt;
    }
    const auto kind = as_string(member(*action, "kind"));
    const auto ak = kind ? action_from(*kind) : std::nullopt;
    if (!ak) {
        return std::nullopt;
    }
    rule.action.kind = *ak;
    rule.action.target_template = as_string(member(*action, "target")).value_or("");

    // A condition that cannot be read drops the whole rule: silently ignoring one would make an
    // AND rule match more files than the user wrote.
    if (const InJson* conds = member(r, "conditions"); conds != nullptr) {
        if (!conds->is_array()) {
            return std::nullopt;
        }
        for (const InJson& c : *conds) {
            const auto ck_text = as_string(member(c, "kind"));
            const auto ck = ck_text ? condition_from(*ck_text) : std::nullopt;
            if (!ck) {
                return std::nullopt;
            }
            RuleCondition cond;
            cond.kind = *ck;
            cond.pattern = as_string(member(c, "pattern")).value_or("");
            const auto v = as_integer(member(c, "value"));
            cond.numeric_value = (v && *v > 0) ? static_cast<std::uint64_t>(*v) : 0;
            cond.negate = as_bool(member(c, "negate"), false);
            rule.conditions.push_back(std::move(cond));
        }
    }
    return rule;
}

} // namespace

bool match_glob(std::string_view pattern, std::string_view text) noexcept {
    // Iterative wildcard match over code points with single-star backtracking. Invalid UTF-8
    // bytes decode to their own escape code points (utf8.hpp), so '?' matches one of them.
    std::size_t p = 0;
    std::size_t t = 0;
    std::size_t star_p = std::string_view::npos;
    std::size_t star_t = 0;
    while (t < text.size()) {
        if (p < pattern.size()) {
            const core::Decoded pd = core::decode_utf8(pattern, p);
            if (pd.cp == U'*') {
                p += pd.length;
                star_p = p;
                star_t = t;
                continue;
            }
            const core::Decoded td = core::decode_utf8(text, t);
            if (pd.cp == U'?' || ascii_lower(pd.cp) == ascii_lower(td.cp)) {
                p += pd.length;
                t += td.length;
                continue;
            }
        }
        if (star_p == std::string_view::npos) {
            return false;
        }
        // Let the last '*' absorb one more code point.
        star_t += core::decode_utf8(text, star_t).length;
        t = star_t;
        p = star_p;
    }
    while (p < pattern.size() && pattern[p] == '*') {
        ++p;
    }
    return p == pattern.size();
}

std::string classify_kind(const fs::DirEntry& entry) {
    if (fs::is_directory_like(entry)) {
        return "folder";
    }
    const std::string ext = ascii_lower(extension_of(entry.name));
    if (!ext.empty()) {
        for (const KindTable& k : kKinds) {
            if (std::find(k.exts.begin(), k.exts.end(), ext) != k.exts.end()) {
                return std::string(k.kind);
            }
        }
        if (std::find(kProgramExts.begin(), kProgramExts.end(), ext) != kProgramExts.end()) {
            return "program";
        }
        return "other";
    }
    constexpr std::uint32_t kAnyExec = 0111;
    if (entry.kind == fs::EntryKind::File && (entry.mode & kAnyExec) != 0) {
        return "program";
    }
    return "other";
}

std::string expand_template(std::string_view tmpl, const fs::DirEntry& entry) {
    std::string out;
    out.reserve(tmpl.size() + entry.name.size());
    const bool dir = fs::is_directory_like(entry);
    const std::string_view name = dir ? std::string_view(entry.name) : stem_of(entry.name);
    const std::string_view ext = dir ? std::string_view{} : extension_of(entry.name);

    // Dates are the UTC calendar date of mtime (Timestamp is UTC); the epoch means "unknown".
    std::string year = "unknown";
    std::string month = "unknown";
    std::string day = "unknown";
    if (entry.mtime != Timestamp{}) {
        const std::chrono::year_month_day ymd{std::chrono::floor<std::chrono::days>(entry.mtime)};
        year = four_digits(static_cast<int>(ymd.year()));
        month = two_digits(static_cast<unsigned>(ymd.month()));
        day = two_digits(static_cast<unsigned>(ymd.day()));
    }

    std::size_t i = 0;
    while (i < tmpl.size()) {
        if (tmpl[i] == '{') {
            const auto close = tmpl.find('}', i + 1);
            if (close != std::string_view::npos) {
                const std::string_view key = tmpl.substr(i + 1, close - i - 1);
                bool known = true;
                if (key == "name") {
                    out += name;
                } else if (key == "ext") {
                    out += ext;
                } else if (key == "kind") {
                    out += classify_kind(entry);
                } else if (key == "year") {
                    out += year;
                } else if (key == "month") {
                    out += month;
                } else if (key == "day") {
                    out += day;
                } else {
                    known = false;
                }
                if (known) {
                    i = close + 1;
                    continue;
                }
            }
        }
        out.push_back(tmpl[i]);
        ++i;
    }
    return out;
}

bool matches_rule(const OrganizerRule& rule, const fs::DirEntry& entry, Timestamp now) {
    if (!rule.enabled || rule.conditions.empty()) {
        return false;
    }
    if (entry.metadata_error.has_value() || !valid_entry_name(entry.name)) {
        return false;
    }
    if ((entry.hidden || fs::is_hidden_name(entry.name)) && !rule.include_hidden) {
        return false;
    }
    if (fs::is_directory_like(entry) && !rule.include_directories) {
        return false;
    }
    if (rule.match_all) {
        return std::all_of(rule.conditions.begin(), rule.conditions.end(),
                           [&](const RuleCondition& c) { return eval_condition(c, entry, now); });
    }
    return std::any_of(rule.conditions.begin(), rule.conditions.end(),
                       [&](const RuleCondition& c) { return eval_condition(c, entry, now); });
}

OrganizerPlan dry_run_plan(const Path& root, Span<const fs::DirEntry> entries,
                           Span<const OrganizerRule> rules, Timestamp now) {
    OrganizerPlan plan;
    plan.root = root.is_absolute() ? path_input::normalize_absolute(root) : Path{};
    const std::string& root_s = plan.root.native();

    // Names already present in root (another entry occupying a rename target).
    std::vector<std::string> existing;
    existing.reserve(entries.size());
    for (const fs::DirEntry& e : entries) {
        existing.push_back(e.name);
    }
    std::sort(existing.begin(), existing.end());

    for (const fs::DirEntry& entry : entries) {
        const auto rule_it = std::find_if(rules.begin(), rules.end(), [&](const OrganizerRule& r) {
            return matches_rule(r, entry, now);
        });
        if (rule_it == rules.end()) {
            ++plan.skipped_count;
            continue;
        }
        const OrganizerRule& rule = *rule_it;
        PlanStep step;
        step.rule_id = rule.id;
        step.rule_name = rule.name;
        step.action = rule.action.kind;

        if (root_s.empty()) {
            step.source = Path(entry.name);
            step.status = StepStatus::InvalidTarget;
            step.reason = "organized folder must be an absolute path";
            plan.steps.push_back(std::move(step));
            continue;
        }
        step.source = plan.root / entry.name;

        const std::string expanded = expand_template(rule.action.target_template, entry);
        std::string why;
        switch (rule.action.kind) {
        case ActionKind::MoveToTrash: break;
        case ActionKind::MoveToFolder: {
            const auto parts = safe_components(expanded, why);
            if (!parts) {
                step.status = StepStatus::InvalidTarget;
                break;
            }
            Path dest = plan.root;
            for (const std::string& part : *parts) {
                dest /= part;
            }
            dest /= entry.name;
            step.destination = path_input::normalize_absolute(dest);
            break;
        }
        case ActionKind::Rename: {
            if (expanded.empty() || expanded == "." || expanded == ".." ||
                !valid_entry_name(expanded)) {
                why = "rename target must be a plain file name";
                step.status = StepStatus::InvalidTarget;
                break;
            }
            step.destination = plan.root / expanded;
            break;
        }
        }

        if (step.status == StepStatus::Ready && rule.action.kind != ActionKind::MoveToTrash) {
            const std::string& dest_s = step.destination.native();
            if (!covers(root_s, dest_s) || dest_s == root_s) {
                step.status = StepStatus::InvalidTarget;
                why = "target escapes the organized folder";
            } else if (step.destination == step.source) {
                step.status = StepStatus::NoChange;
                why = "already in place";
            } else if (covers(step.source.native(), dest_s)) {
                step.status = StepStatus::InvalidTarget;
                why = "cannot move a folder into itself";
            } else if (rule.action.kind == ActionKind::Rename &&
                       std::binary_search(existing.begin(), existing.end(),
                                          step.destination.filename().native())) {
                step.status = StepStatus::Collision;
                why = "an entry with this name already exists";
            }
        }
        step.reason = std::move(why);
        plan.steps.push_back(std::move(step));
    }

    // Intra-plan collisions: every Ready step sharing a destination with another step.
    std::map<std::string, std::vector<std::size_t>> by_dest;
    for (std::size_t i = 0; i < plan.steps.size(); ++i) {
        const PlanStep& s = plan.steps[i];
        if (!s.destination.empty() &&
            (s.status == StepStatus::Ready || s.status == StepStatus::Collision)) {
            by_dest[s.destination.native()].push_back(i);
        }
    }
    for (const auto& [dest, idx] : by_dest) {
        if (idx.size() < 2) {
            continue;
        }
        for (const std::size_t i : idx) {
            PlanStep& s = plan.steps[i];
            if (s.status == StepStatus::Ready) {
                s.status = StepStatus::Collision;
                s.reason = "another entry in this plan targets the same path";
            }
        }
    }

    for (const PlanStep& s : plan.steps) {
        switch (s.status) {
        case StepStatus::Ready: ++plan.ready_count; break;
        case StepStatus::Collision: ++plan.collision_count; break;
        case StepStatus::InvalidTarget: ++plan.invalid_count; break;
        case StepStatus::NoChange: break;
        }
    }
    return plan;
}

// {
//   "version": 1,
//   "rules": [ { "id", "name", "enabled", "match_all", "include_directories", "include_hidden",
//                "conditions": [ { "kind": "extension", "pattern": "pdf", "value": 0,
//                                  "negate": false } ],
//                "action": { "kind": "move_to_folder", "target": "{kind}/{year}" } } ]
// }
Result<std::string> rules_to_json(Span<const OrganizerRule> rules) {
    try {
        OutJson root = OutJson::object();
        root["version"] = kJsonVersion;
        OutJson list = OutJson::array();
        for (const OrganizerRule& r : rules) {
            OutJson o = OutJson::object();
            o["id"] = r.id;
            o["name"] = r.name;
            o["enabled"] = r.enabled;
            o["match_all"] = r.match_all;
            o["include_directories"] = r.include_directories;
            o["include_hidden"] = r.include_hidden;
            OutJson conds = OutJson::array();
            for (const RuleCondition& c : r.conditions) {
                OutJson co = OutJson::object();
                co["kind"] = std::string(token_of(c.kind));
                co["pattern"] = c.pattern;
                co["value"] = c.numeric_value;
                co["negate"] = c.negate;
                conds.push_back(std::move(co));
            }
            o["conditions"] = std::move(conds);
            OutJson action = OutJson::object();
            action["kind"] = std::string(token_of(r.action.kind));
            action["target"] = r.action.target_template;
            o["action"] = std::move(action);
            list.push_back(std::move(o));
        }
        root["rules"] = std::move(list);
        return dump(root);
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::OutOfMemory, "out of memory serializing organizer rules");
    } catch (const nlohmann::json::exception& e) {
        return fail(ErrorCode::InvalidArgument,
                    std::string("organizer rules are not valid UTF-8: ") + e.what());
    }
}

Result<std::vector<OrganizerRule>> rules_from_json(std::string_view text) {
    try {
        auto parsed = parse_object(text);
        if (!parsed) {
            return Unexpected<Error>(parsed.error());
        }
        std::vector<OrganizerRule> out;
        const InJson* rules = member(*parsed, "rules");
        if (rules == nullptr || !rules->is_array()) {
            return out;
        }
        std::size_t index = 0;
        for (const InJson& r : *rules) {
            auto rule = rule_from_json(r, index++);
            if (!rule) {
                continue;
            }
            const bool dup = std::any_of(out.begin(), out.end(),
                                         [&](const OrganizerRule& o) { return o.id == rule->id; });
            if (!dup) {
                out.push_back(std::move(*rule));
            }
        }
        return out;
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::OutOfMemory, "out of memory parsing organizer rules");
    }
}

Result<std::vector<OrganizerRule>> load_rules(const Path& file) {
    try {
        auto raw = core::read_document(file);
        if (!raw) {
            return Unexpected<Error>(raw.error());
        }
        auto parsed = rules_from_json(*raw);
        if (!parsed && parsed.error().code == ErrorCode::InvalidArgument) {
            return Unexpected<Error>(core::move_aside_bad(file, parsed.error().message));
        }
        return parsed;
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::OutOfMemory, "out of memory loading organizer rules");
    }
}

Result<void> save_rules(const Path& file, Span<const OrganizerRule> rules) {
    auto json = rules_to_json(rules);
    if (!json) {
        return Unexpected<Error>(json.error());
    }
    return core::write_atomically(file, *json);
}

} // namespace navigator::organizer

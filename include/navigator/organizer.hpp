// navigator/organizer.hpp
//
// Purpose: v0.2.0 Folder Organizer ("Klasör Düzenleyici") contracts:
//            - Rule definitions (glob, substring, extension, kind, size, age -> MoveToFolder /
//              Rename / MoveToTrash)
//            - Template expansion ({name}, {ext}, {kind}, {year}, {month}, {day}) with path-escape
//              protection and mandatory dry-run preview planning (src/core/organizer.cpp)
//            - Undoable batch execution via ops::IOperationQueue / run_operation
//              (src/ops/simple_ops.cpp)
//            - JSON persistence (`organizer_rules.json`).
// Owner:   contracts (header); rules/planner in src/core (role: core-fs); apply in src/ops
//          (role: ops).
// Thread-safety: All types and pure planner/JSON functions are thread-safe. load_rules(),
//                save_rules(), and apply_organizer_plan() perform blocking I/O.
// Errors:  navigator::Result (types.hpp). Path traversal or invalid destinations are flagged per
//          step as StepStatus::InvalidTarget in OrganizerPlan.
#pragma once

#include <cstddef>
#include <cstdint>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include <navigator/fs.hpp>
#include <navigator/ops.hpp>
#include <navigator/types.hpp>

namespace navigator::organizer {

inline constexpr std::string_view kOrganizerRulesFileName = "organizer_rules.json";

[[nodiscard]] inline Path rules_file(const Path& config_root) {
    return config_root / kOrganizerRulesFileName;
}

enum class ConditionKind : std::uint8_t {
    NameGlob = 0,      // wildcard match against entry.name (e.g. "IMG_*.jpg")
    NameContains = 1,  // case-insensitive substring match against entry.name
    Extension = 2,     // extension match without leading dot (case-insensitive, e.g. "pdf")
    FileKind = 3,      // classify_kind(entry) == pattern ("image", "video", "audio", "document",
                       // "archive", "code", "program", "folder", "other")
    SizeAtLeast = 4,   // entry.size >= numeric_value (bytes)
    SizeAtMost = 5,    // entry.size <= numeric_value (bytes)
    OlderThanDays = 6, // (now - entry.mtime) >= numeric_value days
    NewerThanDays = 7, // (now - entry.mtime) <= numeric_value days
};

struct RuleCondition {
    ConditionKind kind = ConditionKind::Extension;
    std::string pattern;
    std::uint64_t numeric_value = 0;
    bool negate = false;

    friend bool operator==(const RuleCondition&, const RuleCondition&) = default;
};

enum class ActionKind : std::uint8_t {
    MoveToFolder = 0, // target_template is a folder/path template relative to `root`
    Rename = 1,       // target_template is a filename template in `root`
    MoveToTrash = 2,  // target_template ignored
};

struct RuleAction {
    ActionKind kind = ActionKind::MoveToFolder;
    std::string target_template; // e.g. "{year}/{month}/{kind}" or "{name}"

    friend bool operator==(const RuleAction&, const RuleAction&) = default;
};

struct OrganizerRule {
    std::string id;
    std::string name;
    bool enabled = true;
    bool match_all = true; // true = AND all conditions, false = OR any condition
    bool include_directories = false;
    bool include_hidden = false;
    std::vector<RuleCondition> conditions;
    RuleAction action;

    friend bool operator==(const OrganizerRule&, const OrganizerRule&) = default;
};

enum class StepStatus : std::uint8_t {
    Ready = 0,
    NoChange = 1,      // resolved destination equals source path
    Collision = 2,     // another step or existing entry targets this path
    InvalidTarget = 3, // empty, path traversal (".." outside root), or invalid name
};

struct PlanStep {
    std::string rule_id;
    std::string rule_name;
    ActionKind action = ActionKind::MoveToFolder;
    Path source;
    Path destination; // empty for MoveToTrash
    StepStatus status = StepStatus::Ready;
    std::string reason;

    friend bool operator==(const PlanStep&, const PlanStep&) = default;
};

struct OrganizerPlan {
    Path root;
    std::vector<PlanStep> steps;
    std::size_t ready_count = 0;
    std::size_t collision_count = 0;
    std::size_t invalid_count = 0;
    std::size_t skipped_count = 0;

    [[nodiscard]] bool can_apply() const noexcept { return ready_count > 0 && invalid_count == 0; }

    friend bool operator==(const OrganizerPlan&, const OrganizerPlan&) = default;
};

// Case-insensitive glob matcher supporting '*' and '?'. Pure (src/core/organizer.cpp).
[[nodiscard]] bool match_glob(std::string_view pattern, std::string_view text) noexcept;

// Maps `entry` to a stable kind token ("folder", "image", "video", "audio", "document",
// "archive", "code", "program", "other"). Pure (src/core/organizer.cpp).
[[nodiscard]] std::string classify_kind(const fs::DirEntry& entry);

// Expands template placeholders ({name}, {ext}, {kind}, {year}, {month}, {day}) for `entry`.
// Pure (src/core/organizer.cpp).
[[nodiscard]] std::string expand_template(std::string_view tmpl, const fs::DirEntry& entry);

// Evaluates whether `entry` matches `rule` at timestamp `now`. Pure (src/core/organizer.cpp).
[[nodiscard]] bool matches_rule(const OrganizerRule& rule, const fs::DirEntry& entry,
                                Timestamp now);

// Builds a dry-run preview plan for `entries` inside `root` against `rules`. First matching
// enabled rule wins per entry. Rejects destinations escaping `root` as InvalidTarget and detects
// intra-plan target collisions. Pure (src/core/organizer.cpp).
[[nodiscard]] OrganizerPlan dry_run_plan(const Path& root, Span<const fs::DirEntry> entries,
                                         Span<const OrganizerRule> rules, Timestamp now);

// JSON persistence for rules (`organizer_rules.json`). Pure & atomic I/O (src/core/organizer.cpp).
[[nodiscard]] Result<std::string> rules_to_json(Span<const OrganizerRule> rules);
[[nodiscard]] Result<std::vector<OrganizerRule>> rules_from_json(std::string_view text);
[[nodiscard]] Result<std::vector<OrganizerRule>> load_rules(const Path& file);
Result<void> save_rules(const Path& file, Span<const OrganizerRule> rules);

// Executes all StepStatus::Ready steps in `plan` through the ops engine so the entire batch
// yields undoable UndoRecord(s). Blocking I/O (implemented in src/ops/simple_ops.cpp).
[[nodiscard]] Result<ops::OpResult> apply_organizer_plan(const OrganizerPlan& plan,
                                                         const ops::EngineOptions& options,
                                                         const ops::ConflictResolver& resolve = {},
                                                         const ops::ProgressSink& progress = {},
                                                         const std::stop_token& stop = {});

} // namespace navigator::organizer

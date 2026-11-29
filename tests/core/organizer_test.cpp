// tests/core/organizer_test.cpp — navigator::organizer planner: glob matching, kind
// classification, template expansion, rule evaluation, the path-escape-safe dry-run plan, and
// organizer_rules.json persistence (temporary fixture directories only).
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include <navigator/organizer.hpp>

#include "temp_dir.hpp"

using namespace navigator;
using namespace navigator::organizer;
using namespace std::chrono_literals;

namespace {

// 2024-03-07 12:00:00 UTC
const Timestamp kMarch7 =
    Timestamp(std::chrono::sys_days(std::chrono::year{2024} / std::chrono::March / 7)) + 12h;
const Timestamp kNow = kMarch7 + std::chrono::days(10);

fs::DirEntry entry(std::string name, std::uint64_t size = 100,
                   fs::EntryKind kind = fs::EntryKind::File, Timestamp mtime = kMarch7) {
    fs::DirEntry e;
    e.hidden = fs::is_hidden_name(name);
    e.name = std::move(name);
    e.kind = kind;
    e.size = size;
    e.mtime = mtime;
    e.mode = kind == fs::EntryKind::Directory ? 040755U : 0100644U;
    e.readable = true;
    return e;
}

OrganizerRule rule(std::string id, std::vector<RuleCondition> conds, ActionKind kind,
                   std::string target) {
    OrganizerRule r;
    r.id = id;
    r.name = std::move(id);
    r.conditions = std::move(conds);
    r.action = RuleAction{kind, std::move(target)};
    return r;
}

} // namespace

TEST_CASE("match_glob is case-insensitive with * and ?", "[core][organizer]") {
    CHECK(match_glob("IMG_*.jpg", "img_0001.JPG"));
    CHECK(match_glob("*", ""));
    CHECK(match_glob("*", "anything"));
    CHECK(match_glob("a?c", "abc"));
    CHECK_FALSE(match_glob("a?c", "ac"));
    CHECK(match_glob("*.tar.*", "x.tar.gz"));
    CHECK(match_glob("**a*b", "zzazzb"));
    CHECK_FALSE(match_glob("*.pdf", "report.pdf.bak"));
    CHECK(match_glob("?.txt", "ş.txt")); // '?' is one code point, not one byte
    CHECK_FALSE(match_glob("", "x"));
    CHECK(match_glob("", ""));
}

TEST_CASE("classify_kind maps extensions, folders and executables", "[core][organizer]") {
    CHECK(classify_kind(entry("photo.JPEG")) == "image");
    CHECK(classify_kind(entry("clip.mkv")) == "video");
    CHECK(classify_kind(entry("song.flac")) == "audio");
    CHECK(classify_kind(entry("paper.pdf")) == "document");
    CHECK(classify_kind(entry("backup.tar.gz")) == "archive");
    CHECK(classify_kind(entry("main.cpp")) == "code");
    CHECK(classify_kind(entry("tool.AppImage")) == "program");
    CHECK(classify_kind(entry("x.unknownext")) == "other");
    CHECK(classify_kind(entry(".bashrc")) == "other");
    CHECK(classify_kind(entry("Photos", 0, fs::EntryKind::Directory)) == "folder");
    auto exe = entry("runme");
    exe.mode = 0100755U;
    CHECK(classify_kind(exe) == "program");
    auto link = entry("link", 0, fs::EntryKind::Symlink);
    link.target_kind = fs::EntryKind::Directory;
    CHECK(classify_kind(link) == "folder");
}

TEST_CASE("expand_template placeholders", "[core][organizer]") {
    const auto e = entry("Report.Final.PDF");
    CHECK(expand_template("{year}/{month}/{day}", e) == "2024/03/07");
    CHECK(expand_template("{kind}/{name}.{ext}", e) == "document/Report.Final.PDF");
    CHECK(expand_template("{unknown}-{name", e) == "{unknown}-{name");
    CHECK(expand_template("", e).empty());
    CHECK(expand_template("{name}", entry("Folder.v2", 0, fs::EntryKind::Directory)) ==
          "Folder.v2");
    CHECK(expand_template("{ext}", entry("noext")).empty());
    CHECK(expand_template("{year}", entry("x", 1, fs::EntryKind::File, Timestamp{})) == "unknown");
}

TEST_CASE("matches_rule evaluates every condition kind", "[core][organizer]") {
    using CK = ConditionKind;
    const auto e = entry("Invoice_2024.pdf", 5000);
    const auto check = [&](const RuleCondition& c, bool expected) {
        const auto r = rule("r", {c}, ActionKind::MoveToTrash, "");
        CHECK(matches_rule(r, e, kNow) == expected);
    };
    check({CK::NameGlob, "invoice_*.PDF"}, true);
    check({CK::NameContains, "VOICE"}, true);
    check({CK::NameContains, "receipt"}, false);
    check({CK::Extension, ".pdf"}, true);
    check({CK::Extension, "jpg, PDF"}, true);
    check({CK::Extension, "doc"}, false);
    check({CK::FileKind, "document"}, true);
    check({CK::FileKind, "image"}, false);
    check({CK::SizeAtLeast, "", 5000}, true);
    check({CK::SizeAtLeast, "", 5001}, false);
    check({CK::SizeAtMost, "", 5000}, true);
    check({CK::SizeAtMost, "", 4999}, false);
    check({CK::OlderThanDays, "", 10}, true);
    check({CK::OlderThanDays, "", 11}, false);
    check({CK::NewerThanDays, "", 10}, true);
    check({CK::NewerThanDays, "", 9}, false);
    check({CK::Extension, "pdf", 0, true}, false); // negate

    // AND vs OR.
    auto both = rule("r", {{CK::Extension, "pdf"}, {CK::SizeAtLeast, "", 1'000'000}},
                     ActionKind::MoveToTrash, "");
    CHECK_FALSE(matches_rule(both, e, kNow));
    both.match_all = false;
    CHECK(matches_rule(both, e, kNow));

    // Disabled, empty, hidden and directory filters.
    auto r = rule("r", {{CK::Extension, "pdf"}}, ActionKind::MoveToTrash, "");
    r.enabled = false;
    CHECK_FALSE(matches_rule(r, e, kNow));
    CHECK_FALSE(matches_rule(rule("r", {}, ActionKind::MoveToTrash, ""), e, kNow));
    auto any = rule("r", {{CK::NameGlob, "*"}}, ActionKind::MoveToTrash, "");
    CHECK_FALSE(matches_rule(any, entry(".hidden.pdf"), kNow));
    CHECK_FALSE(matches_rule(any, entry("dir", 0, fs::EntryKind::Directory), kNow));
    any.include_hidden = true;
    any.include_directories = true;
    CHECK(matches_rule(any, entry(".hidden.pdf"), kNow));
    CHECK(matches_rule(any, entry("dir", 0, fs::EntryKind::Directory), kNow));
    // Unknown mtime never satisfies an age condition.
    CHECK_FALSE(matches_rule(rule("r", {{CK::OlderThanDays, "", 0}}, ActionKind::MoveToTrash, ""),
                             entry("x.pdf", 1, fs::EntryKind::File, Timestamp{}), kNow));
}

TEST_CASE("dry_run_plan builds destinations and flags problems", "[core][organizer]") {
    using CK = ConditionKind;
    const std::vector<OrganizerRule> rules{
        rule("pdf", {{CK::Extension, "pdf"}}, ActionKind::MoveToFolder, "{kind}/{year}"),
        rule("img", {{CK::FileKind, "image"}}, ActionKind::MoveToFolder, "Pictures/{month}"),
        rule("tmp", {{CK::Extension, "tmp"}}, ActionKind::MoveToTrash, ""),
        rule("log", {{CK::Extension, "log"}}, ActionKind::Rename, "{name}-{year}.{ext}"),
    };
    const std::vector<fs::DirEntry> entries{entry("a.pdf"),      entry("b.jpg"),
                                            entry("junk.tmp"),   entry("notes.txt"),
                                            entry("server.log"), entry("server-2024.log")};
    const auto plan = dry_run_plan("/home/u/Downloads/", entries, rules, kNow);
    CHECK(plan.root == Path("/home/u/Downloads"));
    REQUIRE(plan.steps.size() == 5);
    CHECK(plan.skipped_count == 1); // notes.txt

    CHECK(plan.steps[0].rule_id == "pdf");
    CHECK(plan.steps[0].source == Path("/home/u/Downloads/a.pdf"));
    CHECK(plan.steps[0].destination == Path("/home/u/Downloads/document/2024/a.pdf"));
    CHECK(plan.steps[0].status == StepStatus::Ready);
    CHECK(plan.steps[1].destination == Path("/home/u/Downloads/Pictures/03/b.jpg"));
    CHECK(plan.steps[2].action == ActionKind::MoveToTrash);
    CHECK(plan.steps[2].destination.empty());
    CHECK(plan.steps[2].status == StepStatus::Ready);
    // server.log -> server-2024.log, but that name already exists in the folder.
    CHECK(plan.steps[3].destination == Path("/home/u/Downloads/server-2024.log"));
    CHECK(plan.steps[3].status == StepStatus::Collision);
    // server-2024.log -> server-2024-2024.log is fine.
    CHECK(plan.steps[4].status == StepStatus::Ready);

    CHECK(plan.ready_count == 4);
    CHECK(plan.collision_count == 1);
    CHECK(plan.invalid_count == 0);
    CHECK(plan.can_apply());
}

TEST_CASE("dry_run_plan rejects path traversal and other invalid targets", "[core][organizer]") {
    using CK = ConditionKind;
    const auto plan_for = [](const std::string& target, ActionKind kind, fs::DirEntry e) {
        std::vector<OrganizerRule> rules{rule("r", {{CK::NameGlob, "*"}}, kind, target)};
        rules[0].include_hidden = true;
        const std::vector<fs::DirEntry> entries{std::move(e)};
        return dry_run_plan("/root/box", entries, rules, kNow);
    };
    const auto status = [&](const std::string& target, ActionKind kind = ActionKind::MoveToFolder,
                            fs::DirEntry e = entry("f.txt")) {
        const auto plan = plan_for(target, kind, std::move(e));
        REQUIRE(plan.steps.size() == 1);
        return plan.steps[0].status;
    };

    CHECK(status("../outside") == StepStatus::InvalidTarget);
    CHECK(status("a/../../outside") == StepStatus::InvalidTarget);
    CHECK(status("a/..") == StepStatus::InvalidTarget);
    CHECK(status("/etc") == StepStatus::InvalidTarget);
    CHECK(status(std::string("bad\0name", 8)) == StepStatus::InvalidTarget);
    CHECK(status("./sub//dir/") == StepStatus::Ready);
    CHECK(status("") == StepStatus::NoChange); // stays in root
    CHECK(status(".") == StepStatus::NoChange);

    CHECK(status("../x.txt", ActionKind::Rename) == StepStatus::InvalidTarget);
    CHECK(status("sub/x.txt", ActionKind::Rename) == StepStatus::InvalidTarget);
    CHECK(status("..", ActionKind::Rename) == StepStatus::InvalidTarget);
    CHECK(status("", ActionKind::Rename) == StepStatus::InvalidTarget);
    CHECK(status("{name}.{ext}", ActionKind::Rename) == StepStatus::NoChange);
    // A "..." file has stem "..": "{name}" must not become a parent reference.
    CHECK(status("{name}", ActionKind::MoveToFolder, entry("...")) == StepStatus::InvalidTarget);

    // Moving a folder into itself.
    auto d = entry("2024", 0, fs::EntryKind::Directory);
    std::vector<OrganizerRule> rules{
        rule("r", {{CK::FileKind, "folder"}}, ActionKind::MoveToFolder, "{name}")};
    rules[0].include_directories = true;
    const std::vector<fs::DirEntry> entries{d};
    const auto plan = dry_run_plan("/root/box", entries, rules, kNow);
    REQUIRE(plan.steps.size() == 1);
    CHECK(plan.steps[0].status == StepStatus::InvalidTarget);
    CHECK_FALSE(plan.can_apply());

    // A relative root cannot be planned.
    const std::vector<fs::DirEntry> one{entry("f.txt")};
    const std::vector<OrganizerRule> any{
        rule("r", {{CK::NameGlob, "*"}}, ActionKind::MoveToFolder, "x")};
    const auto rel = dry_run_plan("relative/root", one, any, kNow);
    REQUIRE(rel.steps.size() == 1);
    CHECK(rel.steps[0].status == StepStatus::InvalidTarget);
}

TEST_CASE("dry_run_plan detects intra-plan collisions and first rule wins", "[core][organizer]") {
    using CK = ConditionKind;
    const std::vector<OrganizerRule> rules{
        rule("first", {{CK::Extension, "txt"}}, ActionKind::Rename, "same.txt"),
        rule("second", {{CK::NameGlob, "*"}}, ActionKind::MoveToTrash, ""),
    };
    const std::vector<fs::DirEntry> entries{entry("a.txt"), entry("b.txt"), entry("c.md")};
    const auto plan = dry_run_plan("/r", entries, rules, kNow);
    REQUIRE(plan.steps.size() == 3);
    CHECK(plan.steps[0].rule_id == "first");
    CHECK(plan.steps[0].status == StepStatus::Collision);
    CHECK(plan.steps[1].status == StepStatus::Collision);
    CHECK(plan.steps[2].rule_id == "second");
    CHECK(plan.ready_count == 1);
    CHECK(plan.collision_count == 2);
}

TEST_CASE("organizer rules JSON round-trip, leniency and file I/O", "[core][organizer]") {
    using CK = ConditionKind;
    auto r1 = rule("photos", {{CK::FileKind, "image"}, {CK::SizeAtLeast, "", 1024, true}},
                   ActionKind::MoveToFolder, "{year}/{month}");
    r1.name = "Fotoğraflar";
    r1.match_all = false;
    r1.include_hidden = true;
    auto r2 = rule("old", {{CK::OlderThanDays, "", 90}}, ActionKind::MoveToTrash, "");
    r2.enabled = false;
    const std::vector<OrganizerRule> rules{r1, r2};

    const auto json = rules_to_json(rules);
    REQUIRE(json.has_value());
    const auto back = rules_from_json(*json);
    REQUIRE(back.has_value());
    CHECK(*back == rules);

    const auto lenient = rules_from_json(R"({"rules": [
        {"id": "ok", "conditions": [{"kind": "extension", "pattern": "pdf", "value": -5}],
         "action": {"kind": "rename", "target": "{name}"}},
        {"id": "bad-cond", "conditions": [{"kind": "telepathy"}],
         "action": {"kind": "move_to_trash"}},
        {"id": "bad-action", "action": {"kind": "explode"}},
        {"id": "ok", "action": {"kind": "move_to_trash"}},
        {"action": {"kind": "move_to_trash"}},
        42
    ]})");
    REQUIRE(lenient.has_value());
    REQUIRE(lenient->size() == 2);
    CHECK((*lenient)[0].id == "ok");
    CHECK((*lenient)[0].name == "ok");
    CHECK((*lenient)[0].conditions[0].numeric_value == 0);
    CHECK((*lenient)[1].id == "rule-5");

    CHECK(rules_from_json(R"({"version": 1})")->empty());
    CHECK(rules_from_json("[1]").error().code == ErrorCode::InvalidArgument);

    navigator::test::TempDir tmp;
    const Path file = rules_file(tmp.path());
    CHECK(file.filename() == "organizer_rules.json");
    CHECK(load_rules(file).error().code == ErrorCode::NotFound);
    REQUIRE(save_rules(file, rules).has_value());
    const auto loaded = load_rules(file);
    REQUIRE(loaded.has_value());
    CHECK(*loaded == rules);
    {
        std::ofstream out(file);
        out << "garbage";
    }
    CHECK(load_rules(file).error().code == ErrorCode::InvalidArgument);
    CHECK(std::filesystem::exists(file.native() + ".bad"));
}

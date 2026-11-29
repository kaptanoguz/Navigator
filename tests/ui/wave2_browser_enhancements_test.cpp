// Wave 2 (feat/gemini-browser-enhancements) unit tests:
//   1. BrowserModel Color Tags attachment, row_tags/path_tags, live revision refresh, tag filter
//      (inline & SearchWorker path), Escape step, and CommandId::ClearTagFilter.
//   2. BrowserModel on-demand recursive Folder Sizes (FolderSizeWorker, hardlink deduplication,
//      symlink non-following, selected_bytes inclusion, toggle command, suspension cancellation).
//   3. SidebarModel Tags section (built-in EN/TR labels, custom tags, item counts, active-tag
//      highlight, collapsed section, empty state).
//   4. PathEntry @alias prefix completion, @alias/subpath directory completion & Tab prefix
//      preservation, Enter resolution, GoTo Section::Aliases, URI outcomes, and address-bar
//      commands vs existing relative paths.
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <unistd.h>

#include <navigator/aliases.hpp>
#include <navigator/commands.hpp>
#include <navigator/i18n.hpp>
#include <navigator/layout.hpp>
#include <navigator/tags.hpp>

#include "browser/browser_model.hpp"
#include "path/path_entry.hpp"
#include "sidebar/places_model.hpp"
#include "sidebar/sidebar_model.hpp"
#include "ui_fixture.hpp"

using namespace navigator;
using namespace navigator::ui;
using navigator::test::TempDir;

namespace {

constexpr std::chrono::milliseconds kWait{5000};

void load_dir(BrowserModel& m, const Path& dir) {
    m.open_start(dir);
    REQUIRE(m.wait_listing(kWait));
    (void)m.frame_start();
    REQUIRE(m.loaded());
}

} // namespace

TEST_CASE("BrowserModel color tags: row_tags, live revision updates, and tag filtering",
          "[browser][tags][wave2]") {
    TempDir t;
    const Path alpha = t.file("alpha.txt", "aaa");
    const Path beta = t.file("beta.txt", "bbb");
    const Path gamma = t.dir("gamma");

    tags::TagStore store;
    REQUIRE(store.assign(alpha, "red").has_value());
    REQUIRE(store.assign(alpha, "blue").has_value());
    REQUIRE(store.assign(gamma, "red").has_value());

    BrowserModel::Options opts;
    opts.ui_filter_limit = 1; // Exercise the SearchWorker path as well as inline filtering!
    BrowserModel m(opts);
    m.set_tag_store(&store);
    load_dir(m, t.path());
    REQUIRE(m.row_count() == 3);

    const std::size_t alpha_row = m.find_row("alpha.txt");
    REQUIRE(alpha_row != kNoRow);
    const std::vector<tags::TagDef> alpha_tags = m.row_tags(alpha_row);
    REQUIRE(alpha_tags.size() == 2);
    CHECK(alpha_tags[0].id == "red");
    CHECK(alpha_tags[1].id == "blue");

    const std::size_t beta_row = m.find_row("beta.txt");
    REQUIRE(beta_row != kNoRow);
    CHECK(m.row_tags(beta_row).empty());
    CHECK(m.path_tags(gamma).size() == 1);

    // Filter by "red" (exceeds ui_filter_limit == 1 -> runs on SearchWorker cleanly).
    m.set_tag_filter("red");
    CHECK(m.tag_filter() == "red");
    for (int spin = 0; spin < 200 && m.row_count() != 2; ++spin) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        (void)m.frame_start();
    }
    REQUIRE(m.row_count() == 2);
    CHECK(m.find_row("alpha.txt") != kNoRow);
    CHECK(m.find_row("gamma") != kNoRow);
    CHECK(m.find_row("beta.txt") == kNoRow);

    // Assigning "red" to beta.txt bumps TagStore::revision(); frame_start() refreshes filtered
    // rows.
    REQUIRE(store.assign(beta, "red").has_value());
    CHECK(m.frame_start());
    for (int spin = 0; spin < 200 && m.row_count() != 3; ++spin) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        (void)m.frame_start();
    }
    CHECK(m.row_count() == 3);
    CHECK(m.find_row("beta.txt") != kNoRow);

    // Escape clears selection first, then clears the active tag filter when nothing inner remains.
    m.clear_selection();
    m.escape();
    CHECK(m.tag_filter().empty());

    // CommandId::ClearTagFilter also clears the active tag filter.
    m.set_tag_filter("blue");
    for (int spin = 0; spin < 200 && m.row_count() != 1; ++spin) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        (void)m.frame_start();
    }
    CHECK(m.row_count() == 1);
    CHECK(m.execute(Command{CommandId::ClearTagFilter}));
    CHECK(m.tag_filter().empty());
    CHECK(m.row_count() == 3);
}

TEST_CASE("BrowserModel folder sizes: recursive bytes, hardlink dedup, symlink safety, and toggle",
          "[browser][folder_sizes][wave2]") {
    TempDir t;
    const Path sub_a = t.dir("sub_a");
    const Path f1 = t.file("sub_a/one.bin", std::string(1024, 'x'));
    (void)t.file("sub_a/nested/two.bin", std::string(512, 'y'));
    // Hardlink inside sub_a must be counted once, not twice.
    REQUIRE(::link(f1.c_str(), (sub_a / "one_hardlink.bin").c_str()) == 0);
    // Symlink pointing outside sub_a must not be followed into outside target bytes.
    const Path outside = t.file("outside.bin", std::string(4096, 'z'));
    (void)t.link("sub_a/ext_link", outside);
    (void)t.dir("empty_dir");

    BrowserModel m(BrowserModel::Options{});
    load_dir(m, t.path());
    CHECK_FALSE(m.show_folder_sizes());
    const std::size_t sub_row = m.find_row("sub_a");
    REQUIRE(sub_row != kNoRow);
    CHECK_FALSE(m.folder_size(sub_row).has_value());

    // Toggle on via CommandId::ToggleFolderSizes.
    CHECK(m.execute(Command{CommandId::ToggleFolderSizes}));
    CHECK(m.show_folder_sizes());
    REQUIRE(m.wait_folder_sizes(kWait));
    CHECK(m.frame_start());

    const std::optional<std::uint64_t> sub_bytes = m.folder_size(sub_row);
    REQUIRE(sub_bytes.has_value());
    CHECK(sub_bytes.value_or(0) == 1536);

    const std::size_t empty_row = m.find_row("empty_dir");
    REQUIRE(empty_row != kNoRow);
    CHECK(m.folder_size(empty_row).value_or(999) == 0);

    // Selecting a directory while show_folder_sizes is active includes its recursive bytes.
    m.click_row(sub_row, Modifiers::None);
    CHECK(m.selected_bytes() == 1536);

    // Suspending and toggling off cleanly clears cached sizes.
    m.suspend();
    m.resume();
    REQUIRE(m.wait_listing(kWait));
    REQUIRE(m.wait_folder_sizes(kWait));
    (void)m.frame_start();
    CHECK(m.folder_size_for_path(sub_a).value_or(0) == 1536);

    CHECK(m.execute(Command{CommandId::ToggleFolderSizes}));
    CHECK_FALSE(m.show_folder_sizes());
    CHECK_FALSE(m.folder_size(sub_row).has_value());
}

TEST_CASE("SidebarModel Tags section: default compatibility, EN/TR labels, counts, and highlight",
          "[sidebar][tags][wave2]") {
    TempDir t;
    t.dir("home/Downloads");
    PlacesModel::Options po;
    po.home = t.path() / "home";
    po.user_dirs.downloads = t.path() / "home/Downloads";
    po.probe_worker = true;
    PlacesModel pm(po);
    VolumeInfo root_v;
    root_v.mount_point = "/";
    root_v.kind = VolumeKind::Root;
    root_v.device = "/dev/sda1";
    root_v.root = "/";
    pm.set_volumes({root_v});
    (void)pm.frame_start();
    REQUIRE(pm.wait_probe(kWait));
    (void)pm.frame_start();

    layout::SidebarState state;
    // Without SidebarTags::store, no Tags header or rows are emitted (preserves Phase 4 contract).
    const std::vector<SidebarRow> base_rows =
        build_sidebar_rows(pm, state, t.path() / "home/Downloads");
    for (const SidebarRow& r : base_rows) {
        CHECK(r.kind != SidebarRowKind::Tag);
        CHECK_FALSE(r.is_tags_section);
    }

    tags::TagStore store;
    REQUIRE(store.create_tag("Urgent", appearance::Rgba8{255, 40, 80, 255}, "urgent").has_value());
    REQUIRE(store.assign(t.path() / "home/Downloads/a.pdf", "red").has_value());
    REQUIRE(store.assign(t.path() / "home/Downloads/b.pdf", "red").has_value());
    REQUIRE(store.assign(t.path() / "home/Downloads/b.pdf", "urgent").has_value());

    set_language(Language::Turkish);
    SidebarTags st;
    st.store = &store;
    st.active_tag_id = "red";
    const std::vector<SidebarRow> tr_rows =
        build_sidebar_rows(pm, state, t.path() / "home/Downloads", kMaxRecentRows, {}, st);

    const SidebarRow* tag_header = nullptr;
    const SidebarRow* red_row = nullptr;
    const SidebarRow* urgent_row = nullptr;
    std::size_t highlighted_count = 0;
    for (const SidebarRow& r : tr_rows) {
        if (r.highlighted) {
            ++highlighted_count;
        }
        if (r.kind == SidebarRowKind::Header && r.is_tags_section) {
            tag_header = &r;
        } else if (r.kind == SidebarRowKind::Tag && r.tag_id == "red") {
            red_row = &r;
        } else if (r.kind == SidebarRowKind::Tag && r.tag_id == "urgent") {
            urgent_row = &r;
        }
    }
    REQUIRE(tag_header != nullptr);
    CHECK(tag_header->label == "ETİKETLER");
    CHECK(tag_header->count == 8);

    REQUIRE(red_row != nullptr);
    CHECK(red_row->label == "Kırmızı");
    CHECK(red_row->count == 2);
    CHECK(red_row->highlighted);

    REQUIRE(urgent_row != nullptr);
    CHECK(urgent_row->label == "Urgent");
    CHECK(urgent_row->count == 1);
    CHECK_FALSE(urgent_row->highlighted);
    // Only the active tag row owns the highlight when filtering by tag.
    CHECK(highlighted_count == 1);

    // Collapsing the Tags section hides tag item rows while keeping the section header.
    st.collapsed = true;
    const std::vector<SidebarRow> collapsed_rows =
        build_sidebar_rows(pm, state, t.path() / "home/Downloads", kMaxRecentRows, {}, st);
    bool saw_tag_header = false;
    for (const SidebarRow& r : collapsed_rows) {
        CHECK(r.kind != SidebarRowKind::Tag);
        if (r.kind == SidebarRowKind::Header && r.is_tags_section) {
            saw_tag_header = true;
            CHECK(r.collapsed);
        }
    }
    CHECK(saw_tag_header);
    set_language(Language::English);
}

TEST_CASE("PathEntry @alias completion, @alias/subpath Tab & Enter, URIs, and address commands",
          "[path_entry][aliases][wave2]") {
    set_language(Language::English);
    TempDir t;
    const Path proj = t.dir("projects/navigator");
    const Path src_ui = t.dir("projects/navigator/src/ui");
    const Path readme = t.file("projects/navigator/README.md", "# Navigator");
    const Path local_sub = t.dir("cwd/git"); // Existing relative folder named "git" in cwd!
    const Path cwd = t.dir("cwd");
    const Path home = t.dir("home");

    aliases::AliasStore aliases;
    REQUIRE(aliases.set("proj", proj).has_value());
    REQUIRE(aliases.set("pics", t.dir("pictures")).has_value());

    PathEntry goto_entry(PathEntryMode::GoTo);
    goto_entry.set_aliases(&aliases);
    goto_entry.set_commands_enabled(true);

    // 1. Empty GoTo shows Section::Aliases when AliasStore is non-empty.
    goto_entry.open("", false, cwd, home, {}, 0.0);
    bool saw_alias_section = false;
    for (const PathItem& it : goto_entry.items()) {
        if (it.section == PathItem::Section::Aliases && it.label == "@proj") {
            saw_alias_section = true;
            CHECK(it.is_alias);
            CHECK(it.path == proj);
        }
    }
    CHECK(saw_alias_section);

    // 2. Typing "@pr" offers "@proj/" completion and highlights it; Tab accepts "@proj/".
    goto_entry.edit().set("@pr");
    goto_entry.changed(10.0);
    REQUIRE(goto_entry.items().size() >= 2);
    CHECK(goto_entry.items()[1].kind == PathItem::Kind::Completion);
    CHECK(goto_entry.items()[1].label == "@proj");
    CHECK(goto_entry.items()[1].completion_text == "@proj/");
    CHECK(goto_entry.highlight() == 1);
    CHECK(goto_entry.accept_completion(20.0));
    CHECK(goto_entry.edit().text() == "@proj/");

    // 3. After debounce, "@proj/" lists subdirectories and preserves "@proj/" on Tab!
    goto_entry.tick(100.0);
    bool found_src_completion = false;
    for (const PathItem& it : goto_entry.items()) {
        if (it.kind == PathItem::Kind::Completion && it.label == "src") {
            found_src_completion = true;
            CHECK(it.completion_text == "@proj/src/");
        }
    }
    CHECK(found_src_completion);

    // Typing "@proj/sr" + Tab completes "@proj/src/", and "@proj/src/ui" + Enter navigates to
    // src_ui!
    goto_entry.edit().set("@proj/sr");
    goto_entry.changed(120.0);
    CHECK(goto_entry.accept_completion(130.0));
    CHECK(goto_entry.edit().text() == "@proj/src/");

    goto_entry.edit().set("@proj/src/ui");
    goto_entry.changed(140.0);
    goto_entry.tick(220.0);
    goto_entry.submit(false);
    const std::optional<PathOutcome> nav_out = goto_entry.take_outcome();
    REQUIRE(nav_out.has_value());
    const PathOutcome nav = nav_out.value_or(PathOutcome{});
    CHECK(nav.kind == PathOutcome::Kind::Navigate);
    CHECK_FALSE(nav.is_command);
    CHECK_FALSE(nav.is_uri);
    CHECK(nav.path == src_ui);

    // 4. Submitting a file under @alias reveals the file in its parent directory.
    goto_entry.edit().set("@proj/README.md");
    goto_entry.changed(240.0);
    goto_entry.submit(false);
    const std::optional<PathOutcome> file_out = goto_entry.take_outcome();
    REQUIRE(file_out.has_value());
    const PathOutcome rev = file_out.value_or(PathOutcome{});
    CHECK(rev.kind == PathOutcome::Kind::RevealFile);
    CHECK(rev.path == readme.parent_path());
    CHECK(rev.cursor_name == "README.md");

    // 5. Unknown @alias sets a descriptive inline error rather than a command outcome.
    goto_entry.edit().set("@nope/sub");
    goto_entry.changed(260.0);
    goto_entry.submit(false);
    CHECK_FALSE(goto_entry.take_outcome().has_value());
    CHECK(goto_entry.error().find("@nope") != std::string::npos);

    // 6. URI input produces an is_uri PathOutcome without touching the filesystem.
    goto_entry.edit().set("smb://nas.local/media");
    goto_entry.changed(280.0);
    REQUIRE_FALSE(goto_entry.items().empty());
    CHECK(goto_entry.items()[0].is_uri);
    goto_entry.submit(false);
    const std::optional<PathOutcome> uri_out = goto_entry.take_outcome();
    REQUIRE(uri_out.has_value());
    const PathOutcome uo = uri_out.value_or(PathOutcome{});
    CHECK(uo.is_uri);
    CHECK(uo.uri == "smb://nas.local/media");

    // 7. Existing relative directory ("git") navigates to cwd/git even when commands_enabled is on!
    PathEntry addr(PathEntryMode::AddressBar);
    addr.set_aliases(&aliases);
    addr.set_commands_enabled(true);
    addr.open(cwd.string(), true, cwd, home, {}, 0.0);
    addr.edit().set("git");
    addr.changed(10.0);
    addr.submit(false);
    const std::optional<PathOutcome> rel_out = addr.take_outcome();
    REQUIRE(rel_out.has_value());
    const PathOutcome ro = rel_out.value_or(PathOutcome{});
    CHECK_FALSE(ro.is_command);
    CHECK(ro.kind == PathOutcome::Kind::Navigate);
    CHECK(ro.path == local_sub);

    // 8. Non-existent command text ("code .") produces an argv command outcome when enabled,
    //    and a not-found error when commands_enabled is false!
    addr.edit().set("code .");
    addr.changed(20.0);
    addr.submit(false);
    const std::optional<PathOutcome> cmd_out = addr.take_outcome();
    REQUIRE(cmd_out.has_value());
    const PathOutcome co = cmd_out.value_or(PathOutcome{});
    CHECK(co.is_command);
    CHECK(co.working_dir == cwd);
    REQUIRE(co.command_argv.size() == 2);
    CHECK(co.command_argv[0] == "code");
    CHECK(co.command_argv[1] == ".");

    addr.set_commands_enabled(false);
    addr.edit().set("code .");
    addr.changed(30.0);
    addr.submit(false);
    CHECK_FALSE(addr.take_outcome().has_value());
    CHECK_FALSE(addr.error().empty());
}

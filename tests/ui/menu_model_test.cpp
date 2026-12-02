// Tests for navigator/menu.hpp (builders, quick actions, Pins, JSON & file I/O, arrange M1-M3,
// filter M4-M5), src/ui/menu/context_menu_view.hpp, and src/ui/input/shortcut_text.hpp.
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include <navigator/commands.hpp>
#include <navigator/i18n.hpp>
#include <navigator/menu.hpp>

#include "input/shortcut_text.hpp"
#include "menu/context_menu_view.hpp"
#include "ui_fixture.hpp"

namespace navigator::menu {
namespace {

CommandRegistry builtins() {
    CommandRegistry reg;
    REQUIRE(register_builtin_commands(reg).has_value());
    return reg;
}

const Item* find_item(const std::vector<Item>& items, std::string_view id) {
    for (const Item& it : items) {
        if (it.id == id) {
            return &it;
        }
    }
    return nullptr;
}

TEST_CASE("menu::Pins pin, unpin, move, JSON and file I/O", "[ui][menu]") {
    Pins pins;
    REQUIRE(pins.pin("edit.copy_path").has_value());
    REQUIRE(pins.pin("edit.copy_path#1").has_value());
    CHECK(pins.contains("edit.copy_path"));
    CHECK(pins.pin("edit.copy_path").error().code == ErrorCode::AlreadyExists);

    // Non-pinnable ids rejected.
    CHECK(pins.pin("").error().code == ErrorCode::InvalidArgument);
    CHECK(pins.pin("submenu.open_with").error().code == ErrorCode::InvalidArgument);
    CHECK(pins.pin("open_with:gedit.desktop").error().code == ErrorCode::InvalidArgument);
    CHECK(pins.pin("tag:red").error().code == ErrorCode::InvalidArgument);
    CHECK(pins.pin("file.delete_permanently").error().code == ErrorCode::InvalidArgument);
    CHECK(pins.pin("trash.empty").error().code == ErrorCode::InvalidArgument);
    CHECK(pins.pin("layout.delete").error().code == ErrorCode::InvalidArgument);
    CHECK(pins.pin("keymap.reset_defaults").error().code == ErrorCode::InvalidArgument);

    CHECK(pins.move("edit.copy_path#1", 0));
    REQUIRE(pins.ids().size() == 2U);
    CHECK(pins.ids()[0] == "edit.copy_path#1");
    CHECK(pins.ids()[1] == "edit.copy_path");

    const std::string j1 = to_json(pins);
    CHECK(j1 == to_json(pins));
    const Result<Pins> parsed = pins_from_json(j1);
    REQUIRE(parsed.has_value());
    CHECK(*parsed == pins);

    // Lenient load drops non-pinnable and duplicate entries.
    const auto messy = pins_from_json(
        R"({"version":1,"pins":["file.delete_permanently","submenu.x","tag:blue","edit.copy","edit.copy",42]})");
    REQUIRE(messy.has_value());
    REQUIRE(messy->ids().size() == 1U);
    CHECK(messy->ids()[0] == "edit.copy");

    // Atomic file I/O and .bad move-aside.
    test::TempDir tmp;
    const Path file = pins_file(tmp.path() / "cfg");
    CHECK(load_pins(file).error().code == ErrorCode::NotFound);
    REQUIRE(save_pins(file, pins).has_value());
    const auto loaded = load_pins(file);
    REQUIRE(loaded.has_value());
    CHECK(*loaded == pins);

    {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out << "not json";
    }
    CHECK(load_pins(file).error().code == ErrorCode::InvalidArgument);
    CHECK(std::filesystem::exists(Path(file.native() + ".bad")));
}

TEST_CASE("menu::build, arrange (M1/M2) and filter (M4/M5)", "[ui][menu]") {
    const CommandRegistry reg = builtins();
    CommandContext ctx;
    ctx.flags =
        ContextFlags::HasSelection | ContextFlags::HasCursorRow | ContextFlags::CursorOnFolder;

    std::vector<Item> items = build(MenuKind::ListRow, reg, ctx);
    REQUIRE_FALSE(items.empty());

    // Populate labels and an Open With child.
    for (Item& item : items) {
        if (item.kind == Item::Kind::Submenu && item.id == "submenu.open_with") {
            item.label = "Open With";
            Item child;
            child.kind = Item::Kind::OpenWith;
            child.id = "open_with:gedit.desktop";
            child.label = "Gedit";
            child.handler_id = "gedit.desktop";
            child.pinnable = false;
            item.children.push_back(std::move(child));
        } else if (item.id == "file.trash") {
            item.label = "Move to Trash";
        } else if (item.id == "file.delete_permanently") {
            item.label = "Delete Permanently";
        } else if (item.id == "edit.copy_path") {
            item.label = "Copy as Path";
        } else if (item.id == "edit.copy") {
            item.label = "Copy";
        } else if (item.id == "file.rename") {
            item.label = "Rename";
        } else if (!item.label_key.empty()) {
            item.label = item.label_key;
        }
    }

    Pins pins;
    REQUIRE(pins.pin("edit.copy_path").has_value());
    const std::vector<Item> arranged = arrange(items, pins);

    // M1: pinned item first, moved not duplicated; separator after; destructive last.
    REQUIRE_FALSE(arranged.empty());
    CHECK(arranged.front().id == "edit.copy_path");
    CHECK(arranged.front().pinned);
    CHECK(arranged.back().id == "file.delete_permanently");
    CHECK(arranged.back().danger == Danger::Destructive);
    CHECK_FALSE(arranged.back().pinnable);

    // No adjacent separators.
    for (std::size_t i = 1; i < arranged.size(); ++i) {
        CHECK_FALSE((arranged[i - 1].kind == Item::Kind::Separator &&
                     arranged[i].kind == Item::Kind::Separator));
    }

    // M4: empty query returns active = false.
    CHECK_FALSE(filter(arranged, "   ").active);

    // Typing "Trash" finds "Move to Trash" as default_row 0.
    const FilterResult trash_res = filter(arranged, "Trash");
    CHECK(trash_res.active);
    REQUIRE_FALSE(trash_res.rows.empty());
    CHECK(trash_res.rows[0].item.id == "file.trash");
    CHECK(trash_res.default_row == std::optional<std::size_t>{0});

    // Flattening submenu: typing "gedit" finds the Open With child with parent breadcrumb.
    const FilterResult gedit_res = filter(arranged, "gedit");
    REQUIRE(gedit_res.rows.size() == 1U);
    CHECK(gedit_res.rows[0].item.kind == Item::Kind::OpenWith);
    CHECK(gedit_res.rows[0].parent_label == "Open With");
    CHECK(gedit_res.default_row == std::optional<std::size_t>{0});

    // M5: when only destructive matches exist, default_row is nullopt.
    const FilterResult del_res = filter(arranged, "Delete Permanently");
    REQUIRE(del_res.rows.size() == 1U);
    CHECK(del_res.rows[0].item.danger == Danger::Destructive);
    CHECK_FALSE(del_res.default_row.has_value());
}

TEST_CASE("menu::build_quick_actions and v0.2.0 cascading submenus across all MenuKinds",
          "[ui][menu]") {
    const CommandRegistry reg = builtins();

    SECTION("Quick actions strip for ListRow, ListBackground, TrashRow and compact menus") {
        CommandContext folder_ctx;
        folder_ctx.flags =
            ContextFlags::HasSelection | ContextFlags::HasCursorRow | ContextFlags::CursorOnFolder;
        const auto row_qa = build_quick_actions(MenuKind::ListRow, reg, folder_ctx);
        REQUIRE(row_qa.size() == 7U);
        CHECK(row_qa[0].command.id == CommandId::Cut);
        CHECK(row_qa[1].command.id == CommandId::Copy);
        CHECK(row_qa[2].command.id == CommandId::Paste);
        CHECK(row_qa[2].command.arg == PasteArg::IntoCursorFolder);
        CHECK(row_qa[3].command.id == CommandId::Rename);
        CHECK(row_qa[4].command.id == CommandId::Duplicate);
        CHECK(row_qa[5].command.id == CommandId::MoveToTrash);
        CHECK(row_qa[6].command.id == CommandId::ShowProperties);

        CommandContext file_ctx;
        file_ctx.flags = ContextFlags::HasSelection | ContextFlags::HasCursorRow;
        const auto file_qa = build_quick_actions(MenuKind::ListRow, reg, file_ctx);
        CHECK(file_qa.size() == 6U);

        const auto bg_qa = build_quick_actions(MenuKind::ListBackground, reg, {});
        CHECK(bg_qa.size() == 6U);
        CHECK(bg_qa.front().command.id == CommandId::NewFolder);

        const auto trash_qa = build_quick_actions(MenuKind::TrashRow, reg, {});
        REQUIRE(trash_qa.size() == 2U);
        CHECK(trash_qa[0].command.id == CommandId::RestoreFromTrash);
        CHECK(trash_qa[1].command.id == CommandId::DeletePermanently);
        CHECK(trash_qa[1].danger == Danger::Destructive);

        CHECK(build_quick_actions(MenuKind::Tab, reg, {}).empty());
        CHECK(build_quick_actions(MenuKind::Breadcrumb, reg, {}).empty());
    }

    SECTION("ListRow submenus (Open With, Tags, Compress) and icons") {
        CommandContext ctx;
        ctx.flags = ContextFlags::HasSelection | ContextFlags::HasCursorRow;
        const std::vector<Item> items = build(MenuKind::ListRow, reg, ctx);

        const Item* open_it = find_item(items, "list.activate");
        REQUIRE(open_it != nullptr);
        CHECK(open_it->icon == MenuIconId::Open);

        const Item* tags_sub = find_item(items, kSubmenuTags);
        REQUIRE(tags_sub != nullptr);
        CHECK(tags_sub->kind == Item::Kind::Submenu);
        CHECK_FALSE(tags_sub->pinnable);
        const Item* red_tag = find_item(tags_sub->children, "tag:red");
        REQUIRE(red_tag != nullptr);
        CHECK(red_tag->kind == Item::Kind::TagToggle);
        CHECK(red_tag->checkable);
        CHECK(red_tag->swatch.has_value());
        CHECK(red_tag->payload == "red");

        const Item* comp_sub = find_item(items, kSubmenuCompress);
        REQUIRE(comp_sub != nullptr);
        CHECK(find_item(comp_sub->children, "archive.create_zip") != nullptr);
        CHECK(find_item(comp_sub->children, "archive.create_tar_zst") != nullptr);
        CHECK(find_item(comp_sub->children, "archive.extract_smart") != nullptr);
    }

    SECTION("ListBackground submenus (New, View, Sort, Group) and checkable flags") {
        const std::vector<Item> items = build(MenuKind::ListBackground, reg, {});
        const Item* new_sub = find_item(items, kSubmenuNew);
        const Item* view_sub = find_item(items, kSubmenuView);
        const Item* sort_sub = find_item(items, kSubmenuSort);
        const Item* grp_sub = find_item(items, kSubmenuGroup);
        REQUIRE(new_sub != nullptr);
        REQUIRE(view_sub != nullptr);
        REQUIRE(sort_sub != nullptr);
        REQUIRE(grp_sub != nullptr);

        CHECK(find_item(new_sub->children, "file.new_markdown") != nullptr);
        const Item* details = find_item(view_sub->children, "view.mode_details");
        REQUIRE(details != nullptr);
        CHECK(details->checkable);
        const Item* sort_sz = find_item(sort_sub->children, "view.sort_size");
        REQUIRE(sort_sz != nullptr);
        CHECK(sort_sz->checkable);
        const Item* grp_dt = find_item(grp_sub->children, "view.group_date");
        REQUIRE(grp_dt != nullptr);
        CHECK(grp_dt->checkable);
    }

    SECTION("Every MenuKind builds valid non-empty items with no adjacent separators") {
        CommandContext ctx;
        ctx.flags = ContextFlags::ClosedTabsAvailable | ContextFlags::TrashView;
        Target tgt;
        tgt.tab = 7;
        tgt.bookmark = 3;
        tgt.tag_id = "blue";

        const MenuKind all_kinds[] = {
            MenuKind::ListRow,        MenuKind::ListBackground, MenuKind::Tab,
            MenuKind::TabBar,         MenuKind::SidebarPlace,   MenuKind::SidebarBookmark,
            MenuKind::SidebarRecents, MenuKind::TrashRow,       MenuKind::TrashBackground,
            MenuKind::Breadcrumb,     MenuKind::SidebarTag,     MenuKind::ShelfItem,
            MenuKind::Chrome,
        };
        for (const MenuKind k : all_kinds) {
            const std::vector<Item> arranged = arrange(build(k, reg, ctx, tgt), Pins{});
            REQUIRE_FALSE(arranged.empty());
            CHECK(arranged.front().kind != Item::Kind::Separator);
            CHECK(arranged.back().kind != Item::Kind::Separator);
            for (std::size_t i = 1; i < arranged.size(); ++i) {
                CHECK_FALSE((arranged[i - 1].kind == Item::Kind::Separator &&
                             arranged[i].kind == Item::Kind::Separator));
            }
        }
    }
}

TEST_CASE("ui::ContextMenuOverlay submenu keyboard navigation, state toggles and TagToggle",
          "[ui][menu]") {
    const CommandRegistry reg = builtins();
    Keymap km;
    REQUIRE(load_default_keymap(km).has_value());

    CommandContext ctx;
    ctx.flags = ContextFlags::HasSelection | ContextFlags::HasCursorRow;
    Pins pins;

    ui::ContextMenuOverlay overlay;
    overlay.open(MenuKind::ListRow, reg, km, ctx, {}, pins, 120.0F, 140.0F, true);
    REQUIRE(overlay.is_open());
    CHECK_FALSE(overlay.quick_actions().empty());

    // Replace tags with custom entries and verify TagToggle activation via submenu keyboard nav.
    overlay.set_tag_items({
        ui::TagMenuEntry{"urgent", "Urgent", appearance::Rgba8{0xFF, 0x33, 0x33, 0xFF}, true},
        ui::TagMenuEntry{"work", "Work", appearance::Rgba8{0x33, 0x88, 0xFF, 0xFF}, false},
    });

    // Filter flattens custom TagToggle items and dispatches MenuAction::Kind::ToggleTag on Enter.
    overlay.set_query("Urgent");
    REQUIRE(overlay.filter_result().active);
    REQUIRE_FALSE(overlay.filter_result().rows.empty());
    CHECK(overlay.filter_result().rows[0].item.kind == Item::Kind::TagToggle);
    CHECK(overlay.filter_result().rows[0].item.checked);

    const auto act = overlay.handle_key(KeyChord{Key::Enter, Modifiers::None});
    REQUIRE(act.has_value());
    const ui::MenuAction got = act.value_or(ui::MenuAction{});
    CHECK(got.kind == ui::MenuAction::Kind::ToggleTag);
    CHECK(got.tag_id == "urgent");
    CHECK_FALSE(overlay.is_open());

    // Open ListBackground and verify check state + remove_item helpers.
    overlay.open(MenuKind::ListBackground, reg, km, {}, {}, pins, 80.0F, 80.0F, false);
    overlay.set_item_checked("view.mode_icons", true);
    overlay.remove_item("tools.organizer");
    overlay.set_query("Icon grid");
    REQUIRE(overlay.filter_result().active);
    REQUIRE_FALSE(overlay.filter_result().rows.empty());
    CHECK(overlay.filter_result().rows[0].item.id == "view.mode_icons");
    CHECK(overlay.filter_result().rows[0].item.checked);
}

TEST_CASE("ui::shortcut_text formats single chords and sequences", "[ui][input]") {
    Keymap km;
    REQUIRE(load_default_keymap(km).has_value());
    CHECK(ui::primary_shortcut_text(km, "palette.open") == "Ctrl+Shift+P");
    CHECK(ui::primary_shortcut_text(km, "keymap.edit") == "Ctrl+K Ctrl+S");
    CHECK(ui::primary_shortcut_text(km, "open_with.show").empty());
}

} // namespace
} // namespace navigator::menu

// Wave 2 Cursor feature-view headless geometry / hit-test / state tests.
#include <optional>
#include <string>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <navigator/disk_usage.hpp>
#include <navigator/properties.hpp>

#include "diskusage/disk_usage_view.hpp"
#include "organizer/organizer_view.hpp"
#include "properties/hash_panel.hpp"
#include "properties/properties_view.hpp"
#include "shelf/shelf_view.hpp"
#include "tags/tags_popup.hpp"
#include "widgets/rect.hpp"

using namespace navigator;
using namespace navigator::ui;
using Catch::Approx;

TEST_CASE("Shelf layout expands with action hit regions", "[shelf][geometry]") {
    const RectF bounds{0.0F, 400.0F, 800.0F, 160.0F};
    const ShelfLayout collapsed = layout_shelf(bounds, 1.0F, false, 0);
    CHECK(collapsed.actions.empty());
    CHECK(collapsed.toggle.w > 0.0F);

    const ShelfLayout expanded = layout_shelf(bounds, 1.0F, true, 3);
    REQUIRE(expanded.actions.size() == static_cast<std::size_t>(ShelfActionId::Count));
    REQUIRE(expanded.rows.size() == 3);
    for (std::size_t i = 0; i < expanded.actions.size(); ++i) {
        CHECK(expanded.actions[i].w > 0.0F);
        CHECK(expanded.actions[i].h > 0.0F);
        for (std::size_t j = i + 1; j < expanded.actions.size(); ++j) {
            // Action buttons should not fully overlap.
            CHECK_FALSE(expanded.actions[i] == expanded.actions[j]);
        }
    }
    CHECK(contains(expanded.actions[0], expanded.actions[0].center_x(),
                   expanded.actions[0].center_y()));
    CHECK(shelf_action_command(ShelfActionId::CopyHere) == CommandId::ShelfCopyHere);
    CHECK(shelf_action_command(ShelfActionId::Remove) == CommandId::None);
}

TEST_CASE("Disk usage regions split treemap and list", "[diskusage][geometry]") {
    const RectF body{40.0F, 40.0F, 900.0F, 500.0F};
    const DiskUsageRegions r = layout_disk_usage(body, 1.0F, 3, 4, 5);
    CHECK(r.treemap.w > 0.0F);
    CHECK(r.list.w > 0.0F);
    CHECK(r.treemap.right() <= r.list.x + 0.5F);
    REQUIRE(r.crumbs.size() == 3);
    REQUIRE(r.list_rows.size() == 5);
    CHECK(contains(r.list_rows[0], r.list_rows[0].center_x(), r.list_rows[0].center_y()));

    std::vector<RectF> tiles{
        RectF{100.0F, 100.0F, 50.0F, 50.0F},
        RectF{160.0F, 100.0F, 80.0F, 40.0F},
    };
    CHECK(hit_treemap_tile(tiles, 110.0F, 110.0F) == 0);
    CHECK(hit_treemap_tile(tiles, 170.0F, 110.0F) == 1);
    CHECK_FALSE(hit_treemap_tile(tiles, 10.0F, 10.0F).has_value());
}

TEST_CASE("Hash compare state matches Wave 0 normalize helpers", "[properties][hash]") {
    CHECK(hash_compare_state("abc", "") == HashCompareState::Empty);
    CHECK(hash_compare_state("deadbeef", "DEADBEEF") == HashCompareState::Match);
    CHECK(hash_compare_state("deadbeef", "cafebabe") == HashCompareState::Mismatch);
    CHECK(hash_compare_state("deadbeef", "not-hex!") == HashCompareState::Invalid);

    const HashPanelLayout lay = layout_hash_panel(RectF{0, 0, 480, 360}, 1.0F);
    REQUIRE(lay.rows.size() == properties::kHashAlgorithmCount);
    CHECK(lay.start_btn.w > 0.0F);
    CHECK(lay.compare_field.h > 0.0F);
}

TEST_CASE("Properties tabs layout non-overlapping", "[properties][geometry]") {
    const PropertiesLayout gen =
        layout_properties(RectF{0, 0, 520, 480}, 1.0F, PropertiesTab::General);
    REQUIRE(gen.tabs.size() == static_cast<std::size_t>(PropertiesTab::Count));
    CHECK(gen.tabs[0].x < gen.tabs[1].x);
    CHECK(gen.body.h > 0.0F);

    const PropertiesLayout perm =
        layout_properties(RectF{0, 0, 520, 480}, 1.0F, PropertiesTab::Permissions);
    REQUIRE(perm.perm_checks.size() == 12);
    CHECK(perm.apply_btn.w > 0.0F);
    CHECK(perm.octal_field.w > 0.0F);
}

TEST_CASE("Organizer layout keeps preview table and toolbar", "[organizer][geometry]") {
    const OrganizerLayout lay = layout_organizer(RectF{0, 0, 800, 560}, 1.0F, 4, 6);
    REQUIRE(lay.rule_rows.size() == 4);
    REQUIRE(lay.preview_rows.size() == 6);
    REQUIRE(lay.buttons.size() == static_cast<std::size_t>(OrganizerButton::Count));
    CHECK(lay.rules_list.right() <= lay.preview_table.x + 0.5F);
    CHECK(lay.toolbar.y >= lay.preview_table.bottom() - 1.0F);
    CHECK(std::string_view{organizer_step_status_key(organizer::StepStatus::Collision)} ==
          "organizer.status.collision");
}

TEST_CASE("Tags popup packs RGBA and lays out swatches", "[tags][geometry]") {
    const appearance::Rgba8 c{0x58, 0xA6, 0xFF, 0xFF};
    CHECK(unpack_rgba8(pack_rgba8(c)) == c);

    const TagsPopupLayout lay = layout_tags_popup(RectF{100, 80, 360, 420}, 1.0F, 7, 12);
    REQUIRE(lay.rows.size() == 7);
    REQUIRE(lay.swatches.size() == 12);
    REQUIRE(lay.actions.size() == static_cast<std::size_t>(TagsPopupAction::Count));
    CHECK(lay.name_field.y >= lay.list.bottom() - 0.5F);
    CHECK(contains(lay.swatches[0], lay.swatches[0].center_x(), lay.swatches[0].center_y()));
}

TEST_CASE("Squarify integrates with disk usage tile hit testing", "[diskusage][treemap]") {
    disk_usage::DiskNode root;
    root.name = "root";
    root.is_directory = true;
    {
        disk_usage::DiskNode a;
        a.name = "a";
        a.disk_bytes = 60;
        a.is_directory = true;
        root.children.push_back(std::move(a));
        disk_usage::DiskNode b;
        b.name = "b";
        b.disk_bytes = 40;
        b.is_directory = false;
        root.children.push_back(std::move(b));
    }
    const disk_usage::TreemapBounds bounds{0, 0, 200, 100};
    const auto rects = disk_usage::squarify_children(root, bounds, true);
    REQUIRE(rects.size() == 2);
    std::vector<RectF> tiles(root.children.size());
    for (const auto& tr : rects) {
        tiles[tr.child_index] = RectF{tr.x, tr.y, tr.width, tr.height};
    }
    const auto hit = hit_treemap_tile(tiles, tiles[0].center_x(), tiles[0].center_y());
    CHECK(hit == std::optional<std::size_t>{0});
}

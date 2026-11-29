// src/ui/menu/context_menu_view.hpp
//
// Unified Fluent + Searchable Context Menu widget (Phase 8 + v0.2.0 Wave 1):
//   - opens from mouse right-click across all views OR menu.show_context (Menu, Shift+F10);
//   - top Quick Action icon strip (Cut, Copy, Paste, Rename, Duplicate, Trash, Properties) with
//     live hover tooltips;
//   - search field (type-ahead: printable characters filter live via menu::filter(), flattening
//     all cascading submenus);
//   - crisp vector row icons, checkmarks for toggle/radio state, and color swatches for tags;
//   - pin/unpin toggle on pinnable rows (updates menu::Pins and re-arranges live);
//   - right-aligned live shortcuts via shortcut_text;
//   - cascading submenus (Open With, New, View, Sort, Group, Tags, Compress);
//   - destructive items last & separated in danger colour, never default-highlighted (M2/M5).
// Thread-safety: UI thread only.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <navigator/appearance.hpp>
#include <navigator/commands.hpp>
#include <navigator/menu.hpp>
#include <navigator/openwith.hpp>

#include "shell/painter.hpp"
#include "theme/theme.hpp"
#include "widgets/rect.hpp"
#include "widgets/text_edit.hpp"
#include "widgets/ui_context.hpp"

namespace navigator::ui {

struct MenuAction {
    enum class Kind : std::uint8_t { Command, OpenWith, TogglePin, ToggleTag };
    Kind kind = Kind::Command;
    Command command;
    std::string handler_id; // OpenWith
    std::string pin_id;     // TogglePin
    std::string tag_id;     // ToggleTag
};

struct TagMenuEntry {
    std::string id;
    std::string label;
    appearance::Rgba8 color{};
    bool checked = false;
};

class ContextMenuOverlay {
public:
    [[nodiscard]] bool is_open() const noexcept { return open_; }
    [[nodiscard]] bool wants_text_input() const noexcept { return open_; }
    [[nodiscard]] TextEdit* active_field() noexcept { return open_ ? &query_ : nullptr; }

    void open(menu::MenuKind kind, const CommandRegistry& registry, const Keymap& keymap,
              const CommandContext& context, const menu::Target& target, const menu::Pins& pins,
              float anchor_x, float anchor_y, bool has_open_with_targets);

    void close() noexcept;

    // True when (x, y) lies inside the most recently drawn menu card or open submenu card.
    [[nodiscard]] bool hit_test(float x, float y) const noexcept;

    // Dynamic state population after open():
    void set_open_with_handlers(const std::vector<openwith::Handler>& handlers);
    void set_tag_items(const std::vector<TagMenuEntry>& tags);
    void set_item_enabled(std::string_view id, bool enabled);
    void set_item_checked(std::string_view id, bool checked);
    void set_item_label(std::string_view id, std::string_view label);
    void remove_item(std::string_view id);

    // Re-arranges the menu after a pin toggle without closing it.
    void reapply_pins(const menu::Pins& pins);

    void query_changed();
    void set_query(std::string_view text);

    std::optional<MenuAction> handle_key(KeyChord chord);

    std::optional<MenuAction> draw(const Painter& p, const Palette& pal, const RectF& viewport,
                                   const PointerInput& pointer);

    [[nodiscard]] menu::MenuKind kind() const noexcept { return kind_; }
    [[nodiscard]] const std::vector<menu::QuickAction>& quick_actions() const noexcept {
        return quick_actions_;
    }
    [[nodiscard]] const std::vector<menu::Item>& arranged_items() const noexcept {
        return arranged_;
    }
    [[nodiscard]] const menu::FilterResult& filter_result() const noexcept { return filtered_; }

private:
    void rebuild_arranged();
    void rebuild_filter();
    void move_highlight(int delta);
    std::optional<MenuAction> activate_highlighted();

    bool open_ = false;
    menu::MenuKind kind_ = menu::MenuKind::ListRow;
    float anchor_x_ = 0.0F;
    float anchor_y_ = 0.0F;
    menu::Pins pins_;
    std::vector<menu::QuickAction> quick_actions_;
    std::vector<menu::Item> raw_;
    std::vector<menu::Item> arranged_;
    menu::FilterResult filtered_;
    std::optional<std::size_t> highlighted_; // index into arranged_ (unfiltered) or filtered_.rows
    bool submenu_open_ = false;
    std::size_t submenu_index_ = 0;
    std::optional<std::size_t> sub_highlighted_;

    float scroll_y_ = 0.0F;
    float sub_scroll_y_ = 0.0F;
    RectF last_box_{};
    RectF last_sub_box_{};

    TextEdit query_;
    float field_scroll_ = 0.0F;
};

} // namespace navigator::ui

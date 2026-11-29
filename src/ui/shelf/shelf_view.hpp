// src/ui/shelf/shelf_view.hpp
//
// Collapsible Staging Shelf ("Raf") strip/panel: ordered item list, drag-drop add target,
// Copy Here / Move Here / Compress / Remove / Clear. Pure Frame + Intent/CommandQueue —
// never mutates program state or calls src/ops. Wave 3 wires draw into app.cpp
// (docs/integration/cursor-wave2.md). Thread-safety: UI thread only.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include <navigator/commands.hpp>
#include <navigator/shelf.hpp>

#include "shell/painter.hpp"
#include "theme/theme.hpp"
#include "widgets/icons.hpp"
#include "widgets/rect.hpp"
#include "widgets/ui_context.hpp"

namespace navigator::ui {

enum class ShelfActionId : std::uint8_t {
    CopyHere = 0,
    MoveHere = 1,
    Compress = 2,
    Remove = 3,
    Clear = 4,
    Count = 5,
};

struct ShelfLayout {
    RectF panel{};
    RectF toggle{};
    RectF drop_zone{};
    RectF list{};
    std::vector<RectF> rows;
    std::vector<RectF> actions; // size == ShelfActionId::Count when expanded
    float preferred_height = 0.0F;
};

// Pure layout (scale = dp→px). Collapsed: toggle strip only. Expanded: list + action row.
[[nodiscard]] ShelfLayout layout_shelf(RectF bounds, float scale, bool expanded,
                                       std::size_t item_count, float scroll_y = 0.0F) noexcept;

[[nodiscard]] CommandId shelf_action_command(ShelfActionId action) noexcept;
[[nodiscard]] LineIcon shelf_action_icon(ShelfActionId action) noexcept;
[[nodiscard]] const char* shelf_action_label_key(ShelfActionId action) noexcept;

struct ShelfFrame {
    const Painter& painter;
    const Palette& palette;
    const PointerInput& pointer;
    CommandQueue& queue;
    std::vector<Intent>& intents;
    RectF bounds; // reserved strip (full width); height may be 0 when hidden
    Span<const shelf::ShelfItem> items;
    bool visible = true;
    bool enabled = true;
    bool expanded = true;
    std::size_t selected_index = static_cast<std::size_t>(-1);
    const IconPack* icon_pack = nullptr;
    // When true and the pointer is dragging files over the drop zone, highlight it.
    bool drop_hover = false;
};

class ShelfView {
public:
    [[nodiscard]] float preferred_height(const Painter& p, bool expanded) const noexcept;

    void draw(const ShelfFrame& f);

    [[nodiscard]] bool hit(float x, float y) const noexcept;
    [[nodiscard]] bool expanded() const noexcept { return expanded_; }
    void set_expanded(bool on) noexcept { expanded_ = on; }
    [[nodiscard]] const ShelfLayout& layout() const noexcept { return layout_; }

private:
    bool expanded_ = true;
    float scroll_y_ = 0.0F;
    ShelfLayout layout_{};
};

} // namespace navigator::ui

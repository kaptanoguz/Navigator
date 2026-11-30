// src/ui/toolbar/command_bar_view.hpp
//
// Collapsible top Command Bar (v0.2.0 Fluent chrome): New, Cut, Copy, Paste, Rename, Delete,
// Sort, View, Shelf, Organizer. Emits CommandQueue enqueues and Intent only — never mutates
// program state. Wave 3 wires draw into app.cpp (see docs/integration/cursor-wave1.md).
// Thread-safety: UI thread only.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include <navigator/commands.hpp>

#include "shell/painter.hpp"
#include "theme/theme.hpp"
#include "widgets/icons.hpp"
#include "widgets/rect.hpp"
#include "widgets/ui_context.hpp"

namespace navigator::ui {

enum class CommandBarAction : std::uint8_t {
    NewFolder = 0,
    Cut,
    Copy,
    Paste,
    Rename,
    Delete,
    Sort,
    View,
    Shelf,
    Organizer,
    Count,
};

struct CommandBarFrame {
    const Painter& painter;
    const Palette& palette;
    const PointerInput& pointer;
    CommandQueue& queue;
    std::vector<Intent>& intents;
    RectF bounds; // full bar strip (px); height may be 0 when collapsed
    bool visible = true;
    bool enabled = true;
    const IconPack* icon_pack = nullptr;
};

class CommandBarView {
public:
    // Preferred height (px) when visible; 0 when collapsed/hidden.
    [[nodiscard]] float preferred_height(const Painter& p) const noexcept;

    // Draws the bar inside `f.bounds` and enqueues commands / intents on click.
    void draw(const CommandBarFrame& f);

    // Draws the overflow ("…") dropdown menu above panes/inspector when open.
    void draw_overlay(const CommandBarFrame& f, RectF viewport);

    [[nodiscard]] bool hit(float x, float y) const noexcept;
    [[nodiscard]] bool popup_open() const noexcept { return overflow_open_; }
    void close_popup() noexcept { overflow_open_ = false; }

private:
    RectF bar_{};
    std::vector<RectF> buttons_;
    RectF overflow_btn_{};
    std::size_t overflow_from_ = static_cast<std::size_t>(CommandBarAction::Count);
    bool overflow_open_ = false;
};

[[nodiscard]] CommandId command_bar_command(CommandBarAction action) noexcept;
[[nodiscard]] LineIcon command_bar_icon(CommandBarAction action) noexcept;
[[nodiscard]] const char* command_bar_label_key(CommandBarAction action) noexcept;

} // namespace navigator::ui

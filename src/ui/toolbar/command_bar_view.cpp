// src/ui/toolbar/command_bar_view.cpp — see command_bar_view.hpp.
#include "toolbar/command_bar_view.hpp"

#include <algorithm>
#include <cmath>
#include <string_view>

#include <navigator/i18n.hpp>

namespace navigator::ui {

CommandId command_bar_command(CommandBarAction action) noexcept {
    switch (action) {
    case CommandBarAction::NewFolder: return CommandId::NewFolder;
    case CommandBarAction::Cut: return CommandId::Cut;
    case CommandBarAction::Copy: return CommandId::Copy;
    case CommandBarAction::Paste: return CommandId::Paste;
    case CommandBarAction::Rename: return CommandId::Rename;
    case CommandBarAction::Delete: return CommandId::MoveToTrash;
    case CommandBarAction::Sort: return CommandId::SortByName;
    case CommandBarAction::View: return CommandId::ViewModeDetails;
    case CommandBarAction::Shelf: return CommandId::ToggleShelf;
    case CommandBarAction::Organizer: return CommandId::OpenOrganizer;
    case CommandBarAction::Count: break;
    }
    return CommandId::None;
}

LineIcon command_bar_icon(CommandBarAction action) noexcept {
    switch (action) {
    case CommandBarAction::NewFolder: return LineIcon::NewFolder;
    case CommandBarAction::Cut: return LineIcon::Cut;
    case CommandBarAction::Copy: return LineIcon::Copy;
    case CommandBarAction::Paste: return LineIcon::Paste;
    case CommandBarAction::Rename: return LineIcon::Rename;
    case CommandBarAction::Delete: return LineIcon::Trash;
    case CommandBarAction::Sort: return LineIcon::Sort;
    case CommandBarAction::View: return LineIcon::ViewDetails;
    case CommandBarAction::Shelf: return LineIcon::Shelf;
    case CommandBarAction::Organizer: return LineIcon::Organizer;
    case CommandBarAction::Count: break;
    }
    return LineIcon::Plus;
}

const char* command_bar_label_key(CommandBarAction action) noexcept {
    switch (action) {
    case CommandBarAction::NewFolder: return "command_bar.new";
    case CommandBarAction::Cut: return "command_bar.cut";
    case CommandBarAction::Copy: return "command_bar.copy";
    case CommandBarAction::Paste: return "command_bar.paste";
    case CommandBarAction::Rename: return "command_bar.rename";
    case CommandBarAction::Delete: return "command_bar.delete";
    case CommandBarAction::Sort: return "command_bar.sort";
    case CommandBarAction::View: return "command_bar.view";
    case CommandBarAction::Shelf: return "command_bar.shelf";
    case CommandBarAction::Organizer: return "command_bar.organizer";
    case CommandBarAction::Count: break;
    }
    return "command_bar.new";
}

float CommandBarView::preferred_height(const Painter& p) const noexcept { return p.px(36.0F); }

bool CommandBarView::hit(float x, float y) const noexcept { return contains(bar_, x, y); }

void CommandBarView::draw(const CommandBarFrame& f) {
    bar_ = {};
    buttons_.clear();
    if (!f.visible || f.bounds.h <= 1.0F || f.bounds.w <= 1.0F) {
        return;
    }
    const Painter& p = f.painter;
    Renderer& r = p.renderer();
    const Palette& pal = f.palette;
    bar_ = f.bounds;

    r.fill_rect(bar_, pal.toolbar_bg);
    const float border = std::max(1.0F, std::round(p.px(1.0F)));
    r.fill_rect(RectF{bar_.x, bar_.bottom() - border, bar_.w, border}, pal.divider);
    // Soft glass highlight along the top edge.
    r.fill_rect(RectF{bar_.x, bar_.y, bar_.w, border}, pal.glass_highlight);

    constexpr auto kCount = static_cast<std::size_t>(CommandBarAction::Count);
    buttons_.assign(kCount, RectF{});

    const float pad = p.px(8.0F);
    const float gap = p.px(4.0F);
    const float btn_h = std::max(p.px(28.0F), bar_.h - p.px(8.0F));
    const float icon_s = p.px(16.0F);
    const float t = std::max(1.0F, std::round(p.px(1.25F)));
    float x = bar_.x + pad;
    const float y = bar_.y + ((bar_.h - btn_h) * 0.5F);

    for (std::size_t i = 0; i < kCount; ++i) {
        const auto action = static_cast<CommandBarAction>(i);
        const std::string_view label = tr(command_bar_label_key(action));
        const ShapedText st = p.shape(type::caption, label);
        const float btn_w = std::max(p.px(64.0F), icon_s + p.px(10.0F) + st.width() + p.px(12.0F));
        if (x + btn_w > bar_.right() - pad) {
            break;
        }
        const RectF br{x, y, btn_w, btn_h};
        buttons_[i] = br;
        const bool hov = f.enabled && contains(br, f.pointer.x, f.pointer.y);
        const float rad = p.px(p.radii().sm);
        if (hov) {
            r.fill_rounded_rect(br, rad, pal.control_hover);
        }
        const Color ink =
            f.enabled ? (hov ? pal.text_primary : pal.text_secondary) : pal.text_muted;
        const float ix = br.x + p.px(8.0F);
        const float iy = br.y + ((br.h - icon_s) * 0.5F);
        draw_line_icon(r, command_bar_icon(action), ix, iy, icon_s, t, ink, pal.toolbar_bg, false,
                       f.icon_pack);
        p.draw(st, std::round(ix + icon_s + p.px(6.0F)),
               std::round(br.y + ((br.h + st.cap_height()) * 0.5F)), ink);

        if (f.enabled && f.pointer.pressed && hov) {
            // Pure command path; Wave 3 may additionally open Sort/View menus on these ids.
            f.queue.enqueue(command_bar_command(action));
            (void)f.intents;
            (void)i;
        }
        // Separator before Sort group.
        if (action == CommandBarAction::Delete) {
            x = br.right() + gap;
            const float sx = x + p.px(2.0F);
            r.fill_rect(RectF{sx, y + p.px(6.0F), border, btn_h - p.px(12.0F)}, pal.divider);
            x = sx + border + gap + p.px(2.0F);
            continue;
        }
        x = br.right() + gap;
    }
}

} // namespace navigator::ui

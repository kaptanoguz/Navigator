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
    overflow_btn_ = {};
    if (!f.visible || f.bounds.h <= 1.0F || f.bounds.w <= 1.0F) {
        overflow_open_ = false;
        return;
    }
    const Painter& p = f.painter;
    Renderer& r = p.renderer();
    const Palette& pal = f.palette;
    bar_ = f.bounds;

    r.fill_rect(bar_, pal.toolbar_bg);
    const float border = std::max(1.0F, std::round(p.px(1.0F)));
    r.fill_rect(RectF{bar_.x, bar_.bottom() - border, bar_.w, border}, pal.divider);

    constexpr auto kCount = static_cast<std::size_t>(CommandBarAction::Count);
    buttons_.assign(kCount, RectF{});

    const float pad = p.px(8.0F);
    const float gap = p.px(4.0F);
    const float btn_h = std::max(p.px(28.0F), bar_.h - p.px(8.0F));
    const float icon_s = p.px(16.0F);
    const float t = std::max(1.0F, std::round(p.px(1.25F)));
    const float sep_advance = (2.0F * gap) + p.px(4.0F) + border;
    const float y = bar_.y + ((bar_.h - btn_h) * 0.5F);
    const float rad = p.px(p.radii().sm);

    std::vector<ShapedText> shaped;
    shaped.reserve(kCount);
    std::vector<float> widths(kCount, 0.0F);
    float total_w = 0.0F;
    for (std::size_t i = 0; i < kCount; ++i) {
        const auto action = static_cast<CommandBarAction>(i);
        ShapedText st = p.shape(type::caption, tr(command_bar_label_key(action)));
        widths[i] = std::max(p.px(64.0F), icon_s + p.px(10.0F) + st.width() + p.px(12.0F));
        shaped.push_back(std::move(st));
        total_w += widths[i];
        if (i + 1 < kCount) {
            total_w += (action == CommandBarAction::Delete) ? sep_advance : gap;
        }
    }

    const float avail_w = std::max(bar_.w - (2.0F * pad), 0.0F);
    overflow_from_ = kCount;
    const float more_w = std::round(p.px(32.0F));
    if (total_w > avail_w) {
        const float limit = std::max(avail_w - more_w - gap, 0.0F);
        float used = 0.0F;
        overflow_from_ = 0;
        for (std::size_t i = 0; i < kCount; ++i) {
            const auto action = static_cast<CommandBarAction>(i);
            const float step =
                (i == 0 ? 0.0F
                        : (static_cast<CommandBarAction>(i - 1) == CommandBarAction::Delete
                               ? sep_advance
                               : gap)) +
                widths[i];
            (void)action;
            if (used + step > limit) {
                break;
            }
            used += step;
            overflow_from_ = i + 1;
        }
    } else {
        overflow_open_ = false;
    }

    float x = bar_.x + pad;
    for (std::size_t i = 0; i < overflow_from_; ++i) {
        const auto action = static_cast<CommandBarAction>(i);
        const ShapedText& st = shaped[i];
        const RectF br{x, y, widths[i], btn_h};
        buttons_[i] = br;
        const bool hov = (f.enabled && !overflow_open_) && contains(br, f.pointer.x, f.pointer.y);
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

        if (f.enabled && !overflow_open_ && f.pointer.pressed && hov) {
            f.queue.enqueue(command_bar_command(action));
            (void)f.intents;
        }
        if (action == CommandBarAction::Delete && i + 1 < overflow_from_) {
            x = br.right() + gap;
            const float sx = x + p.px(2.0F);
            r.fill_rect(RectF{sx, y + p.px(6.0F), border, btn_h - p.px(12.0F)}, pal.divider);
            x = sx + border + gap + p.px(2.0F);
            continue;
        }
        x = br.right() + gap;
    }

    if (overflow_from_ < kCount) {
        overflow_btn_ = RectF{bar_.right() - pad - more_w, y, more_w, btn_h};
        const bool hov = contains(overflow_btn_, f.pointer.x, f.pointer.y);
        if (overflow_open_ || (f.enabled && hov)) {
            r.fill_rounded_rect(overflow_btn_, rad,
                                overflow_open_ ? pal.control_pressed : pal.control_hover);
        }
        const Color ink = (overflow_open_ || hov) ? pal.text_primary : pal.text_secondary;
        const float dot_r = std::max(1.25F, p.px(1.5F));
        const float cx = overflow_btn_.center_x();
        const float cy = overflow_btn_.center_y();
        const float step = p.px(5.0F);
        r.fill_circle(cx - step, cy, dot_r, ink);
        r.fill_circle(cx, cy, dot_r, ink);
        r.fill_circle(cx + step, cy, dot_r, ink);
        if (f.pointer.pressed && hov && (f.enabled || overflow_open_)) {
            overflow_open_ = !overflow_open_;
        }
    }
}

void CommandBarView::draw_overlay(const CommandBarFrame& f, RectF viewport) {
    constexpr auto kCount = static_cast<std::size_t>(CommandBarAction::Count);
    if (!overflow_open_ || overflow_from_ >= kCount || overflow_btn_.w <= 0.0F) {
        overflow_open_ = false;
        return;
    }
    const Painter& p = f.painter;
    Renderer& r = p.renderer();
    const Palette& pal = f.palette;
    const float icon_s = p.px(16.0F);
    const float t = std::max(1.0F, std::round(p.px(1.25F)));
    const float row_h = std::round(p.px(32.0F));
    const float pad = std::round(p.px(6.0F));

    float max_label = p.px(96.0F);
    std::vector<ShapedText> labels;
    labels.reserve(kCount - overflow_from_);
    for (std::size_t i = overflow_from_; i < kCount; ++i) {
        const auto action = static_cast<CommandBarAction>(i);
        ShapedText st = p.shape(type::row, tr(command_bar_label_key(action)));
        max_label = std::max(max_label, st.width());
        labels.push_back(std::move(st));
    }

    const float menu_w = std::round((2.0F * pad) + icon_s + p.px(28.0F) + max_label);
    const float menu_h = (2.0F * pad) + (static_cast<float>(kCount - overflow_from_) * row_h);
    const float mx = std::clamp(overflow_btn_.right() - menu_w, viewport.x + p.px(8.0F),
                                std::max(viewport.right() - menu_w - p.px(8.0F), viewport.x));
    const float my = overflow_btn_.bottom() + p.px(4.0F);
    const RectF card = snap(RectF{mx, my, menu_w, menu_h});
    const float rad = p.px(p.radii().md);

    r.drop_shadow(card, rad, p.px(14.0F), p.px(4.0F), pal.shadow);
    r.fill_rounded_rect(card, rad, pal.surface_raised);
    r.stroke_rounded_rect(card, rad, std::max(1.0F, std::round(p.px(1.0F))), pal.border);

    for (std::size_t idx = 0; idx < labels.size(); ++idx) {
        const std::size_t i = overflow_from_ + idx;
        const auto action = static_cast<CommandBarAction>(i);
        const RectF rr = snap(RectF{card.x + pad, card.y + pad + (static_cast<float>(idx) * row_h),
                                    card.w - (2.0F * pad), row_h});
        const bool hov = contains(rr, f.pointer.x, f.pointer.y);
        if (hov) {
            r.fill_rounded_rect(rr, p.px(p.radii().sm), pal.control_hover);
        }
        const Color ink = hov ? pal.text_primary : pal.text_secondary;
        const float ix = rr.x + p.px(8.0F);
        const float iy = rr.y + ((rr.h - icon_s) * 0.5F);
        draw_line_icon(r, command_bar_icon(action), ix, iy, icon_s, t, ink, pal.surface_raised,
                       false, f.icon_pack);
        const ShapedText& st = labels[idx];
        p.draw(st, std::round(ix + icon_s + p.px(8.0F)),
               std::round(rr.center_y() + (0.5F * st.cap_height())), ink);
        if (f.pointer.pressed && hov) {
            f.queue.enqueue(command_bar_command(action));
            overflow_open_ = false;
            return;
        }
    }

    if ((f.pointer.pressed || f.pointer.right_pressed) &&
        !contains(card, f.pointer.x, f.pointer.y) &&
        !contains(overflow_btn_, f.pointer.x, f.pointer.y)) {
        overflow_open_ = false;
    }
}

} // namespace navigator::ui

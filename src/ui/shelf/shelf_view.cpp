// src/ui/shelf/shelf_view.cpp — see shelf_view.hpp.
#include "shelf/shelf_view.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>

#include <navigator/i18n.hpp>

#include "browser/format.hpp"
#include "i18n/catalog.hpp"

namespace navigator::ui {
namespace {

bool draw_action_btn(const Painter& p, const Palette& pal, const RectF& r, LineIcon icon,
                     std::string_view label, bool enabled, const PointerInput& pointer,
                     const IconPack* pack) {
    Renderer& ren = p.renderer();
    const bool hov = enabled && contains(r, pointer.x, pointer.y);
    const float rad = p.px(p.radii().sm);
    if (hov) {
        ren.fill_rounded_rect(r, rad, pal.control_hover);
    }
    const Color ink = enabled ? (hov ? pal.text_primary : pal.text_secondary) : pal.text_muted;
    const float icon_s = p.px(14.0F);
    const float t = std::max(1.0F, std::round(p.px(1.2F)));
    const float ix = r.x + p.px(8.0F);
    const float iy = r.y + ((r.h - icon_s) * 0.5F);
    draw_line_icon(ren, icon, ix, iy, icon_s, t, ink, pal.toolbar_bg, false, pack);
    const ShapedText st = p.shape(type::caption, label);
    p.draw(st, std::round(ix + icon_s + p.px(6.0F)),
           std::round(r.y + ((r.h + st.cap_height()) * 0.5F)), ink);
    return enabled && pointer.pressed && hov;
}

} // namespace

CommandId shelf_action_command(ShelfActionId action) noexcept {
    switch (action) {
    case ShelfActionId::CopyHere: return CommandId::ShelfCopyHere;
    case ShelfActionId::MoveHere: return CommandId::ShelfMoveHere;
    case ShelfActionId::Compress: return CommandId::ShelfCompressHere;
    case ShelfActionId::Clear: return CommandId::ShelfClear;
    case ShelfActionId::Remove:
    case ShelfActionId::Count: break;
    }
    return CommandId::None;
}

LineIcon shelf_action_icon(ShelfActionId action) noexcept {
    switch (action) {
    case ShelfActionId::CopyHere: return LineIcon::Copy;
    case ShelfActionId::MoveHere: return LineIcon::Cut;
    case ShelfActionId::Compress: return LineIcon::Archive;
    case ShelfActionId::Remove: return LineIcon::Close;
    case ShelfActionId::Clear: return LineIcon::Trash;
    case ShelfActionId::Count: break;
    }
    return LineIcon::Shelf;
}

const char* shelf_action_label_key(ShelfActionId action) noexcept {
    switch (action) {
    case ShelfActionId::CopyHere: return "shelf.action.copy_here";
    case ShelfActionId::MoveHere: return "shelf.action.move_here";
    case ShelfActionId::Compress: return "shelf.action.compress";
    case ShelfActionId::Remove: return "shelf.action.remove";
    case ShelfActionId::Clear: return "shelf.action.clear";
    case ShelfActionId::Count: break;
    }
    return "shelf.action.copy_here";
}

ShelfLayout layout_shelf(RectF bounds, float scale, bool expanded, std::size_t item_count,
                         float scroll_y) noexcept {
    ShelfLayout out;
    out.panel = bounds;
    const float toggle_h = 28.0F * scale;
    out.toggle = RectF{bounds.x + 8.0F * scale, bounds.y + 4.0F * scale, 120.0F * scale, toggle_h};
    if (!expanded || bounds.h < toggle_h + 8.0F * scale) {
        out.preferred_height = toggle_h + 8.0F * scale;
        out.drop_zone = bounds;
        return out;
    }

    const float action_h = 32.0F * scale;
    const float pad = 8.0F * scale;
    const float list_top = bounds.y + toggle_h + 8.0F * scale;
    const float list_h = std::max(0.0F, bounds.h - (list_top - bounds.y) - action_h - pad * 2.0F);
    out.list = RectF{bounds.x + pad, list_top, bounds.w - pad * 2.0F, list_h};
    out.drop_zone = out.list;

    const float row_h = 28.0F * scale;
    const float gap = 2.0F * scale;
    out.rows.clear();
    out.rows.reserve(item_count);
    float y = out.list.y - scroll_y;
    for (std::size_t i = 0; i < item_count; ++i) {
        const RectF row{out.list.x, y, out.list.w, row_h};
        if (row.bottom() > out.list.y && row.y < out.list.bottom()) {
            out.rows.push_back(row);
        } else {
            out.rows.push_back(RectF{});
        }
        y += row_h + gap;
    }

    constexpr auto kActions = static_cast<std::size_t>(ShelfActionId::Count);
    out.actions.assign(kActions, RectF{});
    const float btn_y = bounds.bottom() - pad - action_h;
    float bx = bounds.x + pad;
    const float btn_w =
        std::max(72.0F * scale, (bounds.w - pad * 2.0F - 4.0F * scale * 4.0F) / 5.0F);
    for (std::size_t i = 0; i < kActions; ++i) {
        out.actions[i] = RectF{bx, btn_y, btn_w, action_h};
        bx += btn_w + 4.0F * scale;
    }
    out.preferred_height = toggle_h + 8.0F * scale + std::min(list_h, row_h * 4.0F + gap * 3.0F) +
                           action_h + pad * 2.0F;
    return out;
}

float ShelfView::preferred_height(const Painter& p, bool expanded) const noexcept {
    return expanded ? p.px(148.0F) : p.px(36.0F);
}

bool ShelfView::hit(float x, float y) const noexcept { return contains(layout_.panel, x, y); }

void ShelfView::draw(const ShelfFrame& f) {
    layout_ = {};
    if (!f.visible || f.bounds.w <= 1.0F || f.bounds.h <= 1.0F) {
        return;
    }
    expanded_ = f.expanded;
    const Painter& p = f.painter;
    Renderer& r = p.renderer();
    const Palette& pal = f.palette;

    layout_ = layout_shelf(f.bounds, p.scale(), expanded_, f.items.size(), scroll_y_);
    layout_.panel = f.bounds;

    r.fill_rect(f.bounds, pal.toolbar_bg);
    const float border = std::max(1.0F, std::round(p.px(1.0F)));
    r.fill_rect(RectF{f.bounds.x, f.bounds.y, f.bounds.w, border}, pal.glass_highlight);
    r.fill_rect(RectF{f.bounds.x, f.bounds.bottom() - border, f.bounds.w, border}, pal.divider);

    // Toggle chip.
    {
        const RectF& trc = layout_.toggle;
        const bool hov = f.enabled && contains(trc, f.pointer.x, f.pointer.y);
        const float rad = p.px(p.radii().sm);
        r.fill_rounded_rect(trc, rad, hov ? pal.control_hover : pal.chip);
        r.stroke_rounded_rect(trc, rad, border, pal.tag_dot_border);
        const std::string title =
            tr_count("shelf.items", static_cast<std::uint64_t>(f.items.size()));
        const ShapedText st = p.shape(type::caption, title);
        p.draw(st, std::round(trc.x + p.px(10.0F)),
               std::round(trc.y + ((trc.h + st.cap_height()) * 0.5F)), pal.chip_text);
        if (f.enabled && f.pointer.pressed && hov) {
            // Wave 3 toggles expanded via CommandId::ToggleShelf; local flip for preferred_height.
            expanded_ = !expanded_;
            f.queue.enqueue(CommandId::ToggleShelf);
        }
    }

    if (!expanded_) {
        return;
    }

    if (f.drop_hover) {
        r.stroke_rounded_rect(layout_.drop_zone, p.px(p.radii().md), border * 2.0F, pal.accent);
    }

    // Wheel scroll.
    if (f.enabled && contains(layout_.list, f.pointer.x, f.pointer.y) &&
        f.pointer.wheel_y != 0.0F) {
        scroll_y_ = std::max(0.0F, scroll_y_ - f.pointer.wheel_y * p.px(28.0F));
    }

    // Drop add: pointer release over drop zone while drop_hover (Wave 3 sets drop_hover during
    // DnD).
    if (f.enabled && f.drop_hover && f.pointer.released &&
        contains(layout_.drop_zone, f.pointer.x, f.pointer.y)) {
        Intent intent;
        intent.kind = Intent::Kind::ShelfAddPaths;
        f.intents.push_back(std::move(intent));
    }

    const float row_h = p.px(28.0F);
    float y = layout_.list.y - scroll_y_;
    for (std::size_t i = 0; i < f.items.size(); ++i) {
        const shelf::ShelfItem& item = f.items[i];
        const RectF row{layout_.list.x, y, layout_.list.w, row_h};
        if (i < layout_.rows.size()) {
            layout_.rows[i] = row;
        }
        if (row.bottom() > layout_.list.y && row.y < layout_.list.bottom()) {
            const bool sel = i == f.selected_index;
            const bool hov = f.enabled && contains(row, f.pointer.x, f.pointer.y);
            if (sel) {
                r.fill_rounded_rect(row, p.px(p.radii().sm), pal.selection);
            } else if (hov) {
                r.fill_rounded_rect(row, p.px(p.radii().sm), pal.row_hover);
            }
            const LineIcon icon = item.is_directory ? LineIcon::Folder : LineIcon::NewFile;
            const float icon_s = p.px(14.0F);
            draw_line_icon(r, icon, row.x + p.px(6.0F), row.y + ((row.h - icon_s) * 0.5F), icon_s,
                           std::max(1.0F, std::round(p.px(1.2F))), pal.text_primary, pal.toolbar_bg,
                           false, f.icon_pack);
            const std::string name = item.display_name.empty()
                                         ? display_name(item.path.filename().string())
                                         : item.display_name;
            const ShapedText nt = p.shape(type::row, name);
            p.draw(nt, std::round(row.x + p.px(28.0F)),
                   std::round(row.y + ((row.h + nt.cap_height()) * 0.5F)), pal.text_primary);
            const ShapedText sz = p.shape(type::row_numeric, format_size(item.size));
            p.draw(sz, std::round(row.right() - sz.width() - p.px(8.0F)),
                   std::round(row.y + ((row.h + sz.cap_height()) * 0.5F)), pal.text_muted);

            if (f.enabled && f.pointer.pressed && hov) {
                Intent intent;
                intent.kind = Intent::Kind::ShelfOpenItem;
                intent.index = i;
                intent.additive = has(f.pointer.mods, Modifiers::Ctrl);
                f.intents.push_back(std::move(intent));
            }
            if (f.enabled && f.pointer.right_pressed && hov) {
                Intent intent;
                intent.kind = Intent::Kind::ShelfItemMenu;
                intent.index = i;
                intent.x = f.pointer.x;
                intent.y = f.pointer.y;
                f.intents.push_back(std::move(intent));
            }
        }
        y += row_h + p.px(2.0F);
    }

    if (f.items.empty()) {
        const ShapedText empty = p.shape(type::body, tr("shelf.empty"));
        p.draw(empty, std::round(layout_.list.x + p.px(8.0F)),
               std::round(layout_.list.y + p.px(24.0F)), pal.text_muted);
    }

    constexpr auto kActions = static_cast<std::size_t>(ShelfActionId::Count);
    for (std::size_t i = 0; i < kActions && i < layout_.actions.size(); ++i) {
        const auto action = static_cast<ShelfActionId>(i);
        const bool need_sel = action == ShelfActionId::Remove;
        const bool ok =
            f.enabled && (!need_sel || f.selected_index < f.items.size()) &&
            (action == ShelfActionId::Clear || action == ShelfActionId::Remove || !f.items.empty());
        if (draw_action_btn(p, pal, layout_.actions[i], shelf_action_icon(action),
                            tr(shelf_action_label_key(action)), ok, f.pointer, f.icon_pack)) {
            if (action == ShelfActionId::Remove) {
                Intent intent;
                intent.kind = Intent::Kind::ShelfRemoveAt;
                intent.index = f.selected_index;
                f.intents.push_back(std::move(intent));
            } else {
                const CommandId cmd = shelf_action_command(action);
                if (cmd != CommandId::None) {
                    f.queue.enqueue(cmd);
                }
            }
        }
    }
}

} // namespace navigator::ui

// src/ui/tags/tags_popup.cpp — see tags_popup.hpp.
#include "tags/tags_popup.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>

#include <navigator/i18n.hpp>

#include "widgets/icons.hpp"
#include "widgets/text_field.hpp"

namespace navigator::ui {
namespace {

Color to_color(appearance::Rgba8 c) noexcept {
    constexpr float inv = 1.0F / 255.0F;
    return Color{static_cast<float>(c.r) * inv, static_cast<float>(c.g) * inv,
                 static_cast<float>(c.b) * inv, 1.0F};
}

bool draw_btn(const Painter& p, const Palette& pal, const RectF& r, std::string_view label,
              bool enabled, bool danger, const PointerInput& pointer) {
    Renderer& ren = p.renderer();
    const bool hov = enabled && contains(r, pointer.x, pointer.y);
    const float rad = p.px(p.radii().sm);
    const float border = std::max(1.0F, std::round(p.px(1.0F)));
    Color bg =
        danger ? (hov ? pal.danger : pal.danger_surface) : (hov ? pal.control_hover : pal.surface);
    Color fg = pal.text_primary;
    if (!enabled) {
        bg = pal.surface;
        fg = pal.text_muted;
    }
    ren.fill_rounded_rect(r, rad, bg);
    ren.stroke_rounded_rect(r, rad, border, danger ? pal.danger_border : pal.border);
    const ShapedText st = p.shape(type::caption, label);
    p.draw(st, std::round(r.x + ((r.w - st.width()) * 0.5F)),
           std::round(r.y + ((r.h + st.cap_height()) * 0.5F)), fg);
    return enabled && pointer.pressed && hov;
}

// Built-in swatch palette (matches default tag colors + a few extras).
appearance::Rgba8 swatch_at(std::size_t i) noexcept {
    static constexpr appearance::Rgba8 kSwatches[] = {
        {0xE5, 0x53, 0x4B, 0xFF}, {0xF0, 0x88, 0x3E, 0xFF}, {0xD2, 0x99, 0x22, 0xFF},
        {0x3F, 0xB9, 0x50, 0xFF}, {0x58, 0xA6, 0xFF, 0xFF}, {0xBC, 0x8C, 0xFF, 0xFF},
        {0x8B, 0x94, 0x9E, 0xFF}, {0xFF, 0x7B, 0x72, 0xFF}, {0x79, 0xC0, 0xFF, 0xFF},
        {0x56, 0xD3, 0x64, 0xFF}, {0xE3, 0xB3, 0x41, 0xFF}, {0xD2, 0xA8, 0xFF, 0xFF},
    };
    return kSwatches[i % (sizeof(kSwatches) / sizeof(kSwatches[0]))];
}

constexpr std::size_t kSwatchCount = 12;

} // namespace

std::uint32_t pack_rgba8(appearance::Rgba8 c) noexcept {
    return (static_cast<std::uint32_t>(c.r) << 24U) | (static_cast<std::uint32_t>(c.g) << 16U) |
           (static_cast<std::uint32_t>(c.b) << 8U) | static_cast<std::uint32_t>(c.a);
}

appearance::Rgba8 unpack_rgba8(std::uint32_t packed) noexcept {
    return appearance::Rgba8{
        static_cast<std::uint8_t>((packed >> 24U) & 0xFFU),
        static_cast<std::uint8_t>((packed >> 16U) & 0xFFU),
        static_cast<std::uint8_t>((packed >> 8U) & 0xFFU),
        static_cast<std::uint8_t>(packed & 0xFFU),
    };
}

TagsPopupLayout layout_tags_popup(RectF bounds, float scale, std::size_t tag_count,
                                  std::size_t swatch_count) noexcept {
    TagsPopupLayout out;
    out.panel = bounds;
    const float pad = 12.0F * scale;
    const float list_h =
        std::min(bounds.h * 0.45F, 26.0F * scale * static_cast<float>(tag_count) + 8.0F * scale);
    out.list = RectF{bounds.x + pad, bounds.y + pad + 22.0F * scale, bounds.w - pad * 2.0F, list_h};
    out.rows.resize(tag_count);
    const float row_h = 26.0F * scale;
    for (std::size_t i = 0; i < tag_count; ++i) {
        out.rows[i] =
            RectF{out.list.x, out.list.y + static_cast<float>(i) * row_h, out.list.w, row_h};
    }
    out.name_field = RectF{bounds.x + pad, out.list.bottom() + 10.0F * scale, bounds.w - pad * 2.0F,
                           28.0F * scale};
    out.swatch_row = RectF{bounds.x + pad, out.name_field.bottom() + 8.0F * scale,
                           bounds.w - pad * 2.0F, 24.0F * scale};
    out.swatches.resize(swatch_count);
    const float sw = 20.0F * scale;
    for (std::size_t i = 0; i < swatch_count; ++i) {
        out.swatches[i] = RectF{out.swatch_row.x + static_cast<float>(i) * (sw + 6.0F * scale),
                                out.swatch_row.y, sw, sw};
    }
    constexpr auto kActions = static_cast<std::size_t>(TagsPopupAction::Count);
    out.actions.assign(kActions, RectF{});
    const float btn_h = 28.0F * scale;
    const float btn_w = 72.0F * scale;
    float bx = bounds.x + pad;
    const float by = bounds.bottom() - pad - btn_h;
    for (std::size_t i = 0; i < kActions; ++i) {
        out.actions[i] = RectF{bx, by, btn_w, btn_h};
        bx += btn_w + 8.0F * scale;
    }
    return out;
}

void TagsPopup::reset_editor() noexcept {
    name_.clear();
    selected_.reset();
    creating_ = true;
    draft_color_ = appearance::Rgba8{0x58, 0xA6, 0xFF, 0xFF};
    name_scroll_ = 0.0F;
}

bool TagsPopup::hit(float x, float y) const noexcept { return contains(layout_.panel, x, y); }

void TagsPopup::draw(const TagsPopupFrame& f) {
    layout_ = {};
    if (!f.visible || f.bounds.w <= 1.0F || f.bounds.h <= 1.0F) {
        return;
    }
    layout_ = layout_tags_popup(f.bounds, f.painter.scale(), f.tags.size(), kSwatchCount);
    const Painter& p = f.painter;
    Renderer& r = p.renderer();
    const Palette& pal = f.palette;

    p.draw_card_shadow(f.bounds, p.px(p.radii().md), pal.shadow);
    p.draw_card(f.bounds, p.px(p.radii().md), pal, true);
    p.draw(p.shape(type::popup_title, tr("tags.title")), f.bounds.x + p.px(12.0F),
           f.bounds.y + p.px(22.0F), pal.text_primary);

    for (std::size_t i = 0; i < f.tags.size() && i < layout_.rows.size(); ++i) {
        const tags::TagDef& tag = f.tags[i];
        const RectF& row = layout_.rows[i];
        const bool sel = selected_ && *selected_ == i;
        const bool hov = f.enabled && contains(row, f.pointer.x, f.pointer.y);
        if (sel) {
            r.fill_rounded_rect(row, p.px(p.radii().sm), pal.selection);
        } else if (hov) {
            r.fill_rounded_rect(row, p.px(p.radii().sm), pal.row_hover);
        }
        r.fill_rect(RectF{row.x + p.px(8.0F), row.y + p.px(7.0F), p.px(12.0F), p.px(12.0F)},
                    to_color(tag.color));
        r.stroke_rounded_rect(
            RectF{row.x + p.px(8.0F), row.y + p.px(7.0F), p.px(12.0F), p.px(12.0F)}, 0.0F, 1.0F,
            pal.tag_dot_border);
        p.draw(p.shape(type::body, tag.name), row.x + p.px(28.0F),
               row.y + ((row.h + p.px(10.0F)) * 0.5F), pal.text_primary);
        if (tag.builtin) {
            p.draw(p.shape(type::caption, tr("tags.builtin")), row.right() - p.px(56.0F),
                   row.y + ((row.h + p.px(10.0F)) * 0.5F), pal.text_muted);
        }
        if (f.enabled && f.pointer.pressed && hov) {
            selected_ = i;
            creating_ = false;
            name_.set(tag.name);
            draft_color_ = tag.color;
        }
    }

    // Name field.
    {
        const float rad = p.px(p.radii().sm);
        const float border = std::max(1.0F, std::round(p.px(1.0F)));
        r.fill_rounded_rect(layout_.name_field, rad, pal.surface);
        r.stroke_rounded_rect(layout_.name_field, rad, border, pal.border);
        (void)draw_text_field(p, pal, name_, layout_.name_field, tr("tags.name_ph"), name_scroll_);
    }

    // Swatches.
    for (std::size_t i = 0; i < layout_.swatches.size(); ++i) {
        const appearance::Rgba8 sw = swatch_at(i);
        const RectF& sr = layout_.swatches[i];
        r.fill_rounded_rect(sr, p.px(4.0F), to_color(sw));
        const bool active = sw == draft_color_;
        if (active) {
            r.stroke_rounded_rect(sr, p.px(4.0F), 2.0F, pal.focus_ring);
        }
        if (f.enabled && f.pointer.pressed && contains(sr, f.pointer.x, f.pointer.y)) {
            draft_color_ = sw;
        }
    }

    const bool has_name = !name_.text().empty();
    const bool has_sel = selected_.has_value() && *selected_ < f.tags.size();
    const bool can_delete = has_sel && !f.tags[*selected_].builtin;

    if (draw_btn(p, pal, layout_.actions[static_cast<std::size_t>(TagsPopupAction::Create)],
                 tr("tags.action.create"), f.enabled, false, f.pointer)) {
        creating_ = true;
        selected_.reset();
        name_.clear();
    }
    if (draw_btn(p, pal, layout_.actions[static_cast<std::size_t>(TagsPopupAction::Save)],
                 tr("tags.action.save"), f.enabled && has_name, false, f.pointer)) {
        Intent intent;
        if (creating_ || !has_sel) {
            intent.kind = Intent::Kind::CreateTag;
            intent.text = name_.text();
            intent.index = pack_rgba8(draft_color_);
        } else {
            intent.kind = Intent::Kind::UpdateTag;
            intent.text = f.tags[*selected_].id;
            intent.text2 = name_.text();
            intent.index = pack_rgba8(draft_color_);
        }
        f.intents.push_back(std::move(intent));
    }
    if (draw_btn(p, pal, layout_.actions[static_cast<std::size_t>(TagsPopupAction::Delete)],
                 tr("tags.action.delete"), f.enabled && can_delete, true, f.pointer)) {
        Intent intent;
        intent.kind = Intent::Kind::DeleteTag;
        intent.text = f.tags[*selected_].id;
        f.intents.push_back(std::move(intent));
        reset_editor();
    }
    if (draw_btn(p, pal, layout_.actions[static_cast<std::size_t>(TagsPopupAction::Close)],
                 tr("tags.action.close"), f.enabled, false, f.pointer)) {
        Intent intent;
        intent.kind = Intent::Kind::CloseTagsPopup;
        f.intents.push_back(std::move(intent));
    }
}

} // namespace navigator::ui

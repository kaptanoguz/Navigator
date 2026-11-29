// src/ui/properties/hash_panel.cpp — see hash_panel.hpp.
#include "properties/hash_panel.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>

#include <navigator/i18n.hpp>

#include "widgets/icons.hpp"
#include "widgets/text_field.hpp"

namespace navigator::ui {
namespace {

bool draw_btn(const Painter& p, const Palette& pal, const RectF& r, std::string_view label,
              bool enabled, const PointerInput& pointer) {
    Renderer& ren = p.renderer();
    const bool hov = enabled && contains(r, pointer.x, pointer.y);
    const float rad = p.px(p.radii().sm);
    const float border = std::max(1.0F, std::round(p.px(1.0F)));
    ren.fill_rounded_rect(r, rad, hov ? pal.control_hover : pal.surface);
    ren.stroke_rounded_rect(r, rad, border, pal.border);
    const ShapedText st = p.shape(type::caption, label);
    p.draw(st, std::round(r.x + ((r.w - st.width()) * 0.5F)),
           std::round(r.y + ((r.h + st.cap_height()) * 0.5F)),
           enabled ? pal.text_primary : pal.text_muted);
    return enabled && pointer.pressed && hov;
}

const char* algo_label_key(properties::HashAlgorithm algo) noexcept {
    switch (algo) {
    case properties::HashAlgorithm::Crc32: return "props.hash.crc32";
    case properties::HashAlgorithm::Md5: return "props.hash.md5";
    case properties::HashAlgorithm::Sha1: return "props.hash.sha1";
    case properties::HashAlgorithm::Sha256: return "props.hash.sha256";
    case properties::HashAlgorithm::Sha512: return "props.hash.sha512";
    }
    return "props.hash.sha256";
}

} // namespace

HashCompareState hash_compare_state(std::string_view digest, std::string_view pasted) noexcept {
    if (pasted.empty()) {
        return HashCompareState::Empty;
    }
    const std::string norm = properties::normalize_hash_hex(pasted);
    if (norm.empty()) {
        return HashCompareState::Invalid;
    }
    if (digest.empty()) {
        return HashCompareState::Empty;
    }
    return properties::hashes_match(digest, pasted) ? HashCompareState::Match
                                                    : HashCompareState::Mismatch;
}

HashPanelLayout layout_hash_panel(RectF body, float scale) noexcept {
    HashPanelLayout out;
    const float pad = 8.0F * scale;
    const float btn_h = 28.0F * scale;
    const float btn_w = 88.0F * scale;
    out.start_btn = RectF{body.x + pad, body.y + pad, btn_w, btn_h};
    out.cancel_btn = RectF{out.start_btn.right() + 6.0F * scale, body.y + pad, btn_w, btn_h};
    out.progress_bar = RectF{
        out.cancel_btn.right() + 10.0F * scale, body.y + pad + 6.0F * scale,
        std::max(40.0F * scale, body.right() - pad - (out.cancel_btn.right() + 10.0F * scale)),
        14.0F * scale};

    float y = body.y + pad + btn_h + 10.0F * scale;
    const float row_h = 26.0F * scale;
    out.rows.resize(properties::kHashAlgorithmCount);
    for (std::size_t i = 0; i < properties::kHashAlgorithmCount; ++i) {
        HashRowLayout& row = out.rows[i];
        row.row = RectF{body.x + pad, y, body.w - pad * 2.0F, row_h};
        row.copy_btn = RectF{row.row.right() - 64.0F * scale, y + 2.0F * scale, 60.0F * scale,
                             row_h - 4.0F * scale};
        row.value =
            RectF{row.row.x + 72.0F * scale, y, row.copy_btn.x - row.row.x - 80.0F * scale, row_h};
        y += row_h + 4.0F * scale;
    }
    out.compare_field = RectF{body.x + pad, y + 8.0F * scale, body.w - pad * 2.0F, 28.0F * scale};
    out.compare_status = RectF{body.x + pad, out.compare_field.bottom() + 6.0F * scale,
                               body.w - pad * 2.0F, 20.0F * scale};
    return out;
}

void HashPanel::draw(const HashPanelFrame& f) {
    layout_ = layout_hash_panel(f.body, f.painter.scale());
    const Painter& p = f.painter;
    Renderer& r = p.renderer();
    const Palette& pal = f.palette;

    TextEdit* edit = f.compare_edit != nullptr ? f.compare_edit : &compare_;
    float* scroll = f.compare_scroll != nullptr ? f.compare_scroll : &compare_scroll_;

    if (draw_btn(p, pal, layout_.start_btn, tr("props.hash.start"), f.enabled && !f.computing,
                 f.pointer)) {
        Intent intent;
        intent.kind = Intent::Kind::PropertiesStartHash;
        f.intents.push_back(std::move(intent));
    }
    if (draw_btn(p, pal, layout_.cancel_btn, tr("props.hash.cancel"), f.enabled && f.computing,
                 f.pointer)) {
        Intent intent;
        intent.kind = Intent::Kind::PropertiesCancelHash;
        f.intents.push_back(std::move(intent));
    }

    // Progress bar.
    {
        const auto frac = static_cast<float>(f.progress.fraction());
        r.fill_rounded_rect(layout_.progress_bar, p.px(4.0F), pal.surface);
        if (frac > 0.0F) {
            RectF fill = layout_.progress_bar;
            fill.w = std::max(2.0F, layout_.progress_bar.w * frac);
            r.fill_rounded_rect(fill, p.px(4.0F), pal.accent);
        }
    }

    static constexpr properties::HashAlgorithm kAlgos[] = {
        properties::HashAlgorithm::Crc32,  properties::HashAlgorithm::Md5,
        properties::HashAlgorithm::Sha1,   properties::HashAlgorithm::Sha256,
        properties::HashAlgorithm::Sha512,
    };

    std::string_view first_digest;
    for (std::size_t i = 0; i < properties::kHashAlgorithmCount && i < layout_.rows.size(); ++i) {
        const properties::HashAlgorithm algo = kAlgos[i];
        const HashRowLayout& row = layout_.rows[i];
        p.draw(p.shape(type::caption, tr(algo_label_key(algo))), row.row.x,
               row.row.y + ((row.row.h + p.px(10.0F)) * 0.5F), pal.text_secondary);

        std::string_view hex;
        if (f.result != nullptr) {
            if (auto found = f.result->find(algo)) {
                hex = *found;
            }
        }
        if (first_digest.empty() && !hex.empty()) {
            first_digest = hex;
        }
        const std::string shown =
            hex.empty() ? std::string(tr("props.hash.pending")) : std::string(hex);
        const ShapedText vt = p.shape(type::numeric, shown);
        p.draw(vt, std::round(row.value.x),
               std::round(row.row.y + ((row.row.h + vt.cap_height()) * 0.5F)),
               hex.empty() ? pal.text_muted : pal.text_primary);

        if (draw_btn(p, pal, row.copy_btn, tr("props.hash.copy"), f.enabled && !hex.empty(),
                     f.pointer)) {
            Intent intent;
            intent.kind = Intent::Kind::CopyText;
            intent.text = std::string(hex);
            f.intents.push_back(std::move(intent));
        }
    }

    // Compare field.
    {
        const float rad = p.px(p.radii().sm);
        const float border = std::max(1.0F, std::round(p.px(1.0F)));
        r.fill_rounded_rect(layout_.compare_field, rad, pal.surface);
        r.stroke_rounded_rect(layout_.compare_field, rad, border, pal.border);
        (void)draw_text_field(p, pal, *edit, layout_.compare_field, tr("props.hash.compare_ph"),
                              *scroll);
        if (f.enabled && f.pointer.pressed &&
            contains(layout_.compare_field, f.pointer.x, f.pointer.y)) {
            // Focus cue only; Wave 3 routes keyboard into compare_edit.
            (void)WidgetId::PropsCompareField;
        }
    }

    const HashCompareState st = hash_compare_state(first_digest, edit->text());
    std::string_view status_key = "props.hash.compare_empty";
    Color status_color = pal.text_muted;
    switch (st) {
    case HashCompareState::Empty: break;
    case HashCompareState::Match:
        status_key = "props.hash.compare_match";
        status_color = pal.success;
        break;
    case HashCompareState::Mismatch:
        status_key = "props.hash.compare_mismatch";
        status_color = pal.danger;
        break;
    case HashCompareState::Invalid:
        status_key = "props.hash.compare_invalid";
        status_color = pal.warning;
        break;
    }
    const ShapedText status = p.shape(type::body, tr(status_key));
    p.draw(status, layout_.compare_status.x, layout_.compare_status.y + status.cap_height(),
           status_color);
    if (st == HashCompareState::Match || st == HashCompareState::Mismatch) {
        const float mark = p.px(14.0F);
        const float mx = layout_.compare_status.right() - mark - p.px(4.0F);
        const float my = layout_.compare_status.y;
        draw_line_icon(r, st == HashCompareState::Match ? LineIcon::Check : LineIcon::Close, mx, my,
                       mark, std::max(1.0F, std::round(p.px(1.4F))), status_color, pal.card_bg,
                       false, nullptr);
    }
}

} // namespace navigator::ui

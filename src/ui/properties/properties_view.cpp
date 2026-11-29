// src/ui/properties/properties_view.cpp — see properties_view.hpp.
#include "properties/properties_view.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>

#include <navigator/i18n.hpp>

#include "browser/format.hpp"
#include "widgets/icons.hpp"

namespace navigator::ui {
namespace {

bool draw_tab(const Painter& p, const Palette& pal, const RectF& r, std::string_view label,
              bool active, bool enabled, const PointerInput& pointer) {
    Renderer& ren = p.renderer();
    const bool hov = enabled && contains(r, pointer.x, pointer.y);
    const float rad = p.px(p.radii().sm);
    if (active) {
        ren.fill_rounded_rect(r, rad, pal.chip);
    } else if (hov) {
        ren.fill_rounded_rect(r, rad, pal.control_hover);
    }
    const Color ink = active ? pal.chip_text : pal.text_secondary;
    const ShapedText st = p.shape(type::caption, label);
    p.draw(st, std::round(r.x + ((r.w - st.width()) * 0.5F)),
           std::round(r.y + ((r.h + st.cap_height()) * 0.5F)), ink);
    return enabled && pointer.pressed && hov;
}

bool draw_check(const Painter& p, const Palette& pal, const RectF& r, bool on, bool enabled,
                const PointerInput& pointer) {
    Renderer& ren = p.renderer();
    const bool hov = enabled && contains(r, pointer.x, pointer.y);
    const float rad = p.px(3.0F);
    const float border = std::max(1.0F, std::round(p.px(1.0F)));
    ren.fill_rounded_rect(r, rad, on ? pal.accent : (hov ? pal.control_hover : pal.surface));
    ren.stroke_rounded_rect(r, rad, border, on ? pal.accent : pal.border);
    if (on) {
        draw_line_icon(ren, LineIcon::Check, r.x + p.px(2.0F), r.y + p.px(2.0F), r.w - p.px(4.0F),
                       std::max(1.0F, std::round(p.px(1.2F))), pal.on_accent, pal.accent, false,
                       nullptr);
    }
    return enabled && pointer.pressed && hov;
}

Color tag_color(appearance::Rgba8 c) noexcept {
    constexpr float inv = 1.0F / 255.0F;
    return Color{static_cast<float>(c.r) * inv, static_cast<float>(c.g) * inv,
                 static_cast<float>(c.b) * inv, 1.0F};
}

const char* kind_label(fs::EntryKind kind) noexcept {
    switch (kind) {
    case fs::EntryKind::File: return "props.kind.file";
    case fs::EntryKind::Directory: return "props.kind.folder";
    case fs::EntryKind::Symlink: return "props.kind.symlink";
    case fs::EntryKind::Other: return "props.kind.other";
    case fs::EntryKind::Unknown: break;
    }
    return "props.kind.unknown";
}

} // namespace

PropertiesLayout layout_properties(RectF bounds, float scale, PropertiesTab tab) noexcept {
    PropertiesLayout out;
    out.panel = bounds;
    const float pad = 12.0F * scale;
    out.close_btn =
        RectF{bounds.right() - pad - 28.0F * scale, bounds.y + pad, 28.0F * scale, 28.0F * scale};
    out.tabs.resize(static_cast<std::size_t>(PropertiesTab::Count));
    const float tab_w = 100.0F * scale;
    const float tab_h = 28.0F * scale;
    float tx = bounds.x + pad;
    for (RectF& tab_r : out.tabs) {
        tab_r = RectF{tx, bounds.y + pad, tab_w, tab_h};
        tx += tab_w + 6.0F * scale;
    }
    out.body = RectF{bounds.x + pad, bounds.y + pad + tab_h + 10.0F * scale, bounds.w - pad * 2.0F,
                     bounds.h - pad * 2.0F - tab_h - 10.0F * scale};

    // Permission matrix: 3 groups × 3 bits + 3 special = 12 checks.
    out.perm_checks.assign(12, RectF{});
    if (tab == PropertiesTab::Permissions) {
        float y = out.body.y + 36.0F * scale;
        const float box = 18.0F * scale;
        const float col_w = 56.0F * scale;
        for (std::size_t group = 0; group < 3; ++group) {
            for (std::size_t bit = 0; bit < 3; ++bit) {
                const auto idx = group * 3U + bit;
                out.perm_checks[idx] =
                    RectF{out.body.x + 90.0F * scale + static_cast<float>(bit) * col_w,
                          y + static_cast<float>(group) * 28.0F * scale, box, box};
            }
        }
        y += 3.0F * 28.0F * scale + 12.0F * scale;
        for (std::size_t s = 0; s < 3; ++s) {
            out.perm_checks[9U + s] =
                RectF{out.body.x + 90.0F * scale + static_cast<float>(s) * col_w, y, box, box};
        }
        out.octal_field = RectF{out.body.x, y + 36.0F * scale, 80.0F * scale, 28.0F * scale};
        out.apply_btn = RectF{out.octal_field.right() + 10.0F * scale, out.octal_field.y,
                              88.0F * scale, 28.0F * scale};
        out.recursive_btn = RectF{out.apply_btn.right() + 8.0F * scale, out.octal_field.y,
                                  110.0F * scale, 28.0F * scale};
        out.refresh_lockers_btn =
            RectF{out.body.x, out.body.bottom() - 32.0F * scale, 120.0F * scale, 28.0F * scale};
    }
    return out;
}

bool PropertiesView::hit(float x, float y) const noexcept { return contains(layout_.panel, x, y); }

void PropertiesView::draw(const PropertiesFrame& f) {
    layout_ = layout_properties(f.bounds, f.painter.scale(), tab_);
    const Painter& p = f.painter;
    Renderer& r = p.renderer();
    const Palette& pal = f.palette;

    p.draw_card_shadow(f.bounds, p.px(p.radii().md), pal.shadow);
    p.draw_card(f.bounds, p.px(p.radii().md), pal, true);

    if (f.props != nullptr && f.props->path != last_path_) {
        last_path_ = f.props->path;
        draft_mode_ = f.props->mode;
    }

    static constexpr const char* kTabKeys[] = {"props.tab.general", "props.tab.permissions",
                                               "props.tab.hashes"};
    for (std::size_t i = 0; i < layout_.tabs.size(); ++i) {
        const bool active = static_cast<std::size_t>(tab_) == i;
        if (draw_tab(p, pal, layout_.tabs[i], tr(kTabKeys[i]), active, f.enabled, f.pointer)) {
            tab_ = static_cast<PropertiesTab>(i);
            Intent intent;
            intent.kind = Intent::Kind::PropertiesSelectTab;
            intent.index = i;
            f.intents.push_back(std::move(intent));
        }
    }

    // Close.
    {
        const bool hov = f.enabled && contains(layout_.close_btn, f.pointer.x, f.pointer.y);
        if (hov) {
            r.fill_rounded_rect(layout_.close_btn, p.px(p.radii().sm), pal.control_hover);
        }
        draw_line_icon(r, LineIcon::Close, layout_.close_btn.x + p.px(6.0F),
                       layout_.close_btn.y + p.px(6.0F), p.px(16.0F),
                       std::max(1.0F, std::round(p.px(1.3F))), pal.text_secondary, pal.card_bg,
                       false, nullptr);
        if (f.enabled && f.pointer.pressed && hov) {
            Intent intent;
            intent.kind = Intent::Kind::PropertiesClose;
            f.intents.push_back(std::move(intent));
        }
    }

    if (f.props == nullptr) {
        p.draw(p.shape(type::body, tr("props.empty")), layout_.body.x, layout_.body.y + p.px(20.0F),
               pal.text_muted);
        return;
    }
    const properties::FileProperties& props = *f.props;

    if (tab_ == PropertiesTab::General) {
        float y = layout_.body.y + p.px(8.0F);
        const auto row = [&](std::string_view key, std::string_view value) {
            p.draw(p.shape(type::caption, tr(key)), layout_.body.x, y + p.px(12.0F),
                   pal.text_secondary);
            p.draw(p.shape(type::body, value), layout_.body.x + p.px(120.0F), y + p.px(12.0F),
                   pal.text_primary);
            y += p.px(26.0F);
        };
        row("props.field.name", props.name);
        row("props.field.type", tr(kind_label(props.kind)));
        row("props.field.size", format_size(props.size));
        row("props.field.disk", format_size(props.disk_bytes));
        if (!props.mime_type.empty()) {
            row("props.field.mime", props.mime_type);
        }
        if (props.kind == fs::EntryKind::Symlink) {
            row("props.field.symlink", props.symlink_target.string());
            if (props.dangling_symlink) {
                p.draw(p.shape(type::caption, tr("props.field.dangling")),
                       layout_.body.x + p.px(120.0F), y, pal.danger);
                y += p.px(22.0F);
            }
        }
        if (props.mtime.time_since_epoch().count() != 0) {
            row("props.field.modified", format_date(props.mtime, f.now));
        }
        if (props.atime.time_since_epoch().count() != 0) {
            row("props.field.accessed", format_date(props.atime, f.now));
        }
        if (props.ctime.time_since_epoch().count() != 0) {
            row("props.field.changed", format_date(props.ctime, f.now));
        }

        p.draw(p.shape(type::section, tr("props.field.tags")), layout_.body.x, y + p.px(16.0F),
               pal.text_secondary);
        y += p.px(28.0F);
        layout_.tag_chips.clear();
        float cx = layout_.body.x;
        for (std::size_t i = 0; i < f.available_tags.size(); ++i) {
            const tags::TagDef& tag = f.available_tags[i];
            bool assigned = false;
            for (const std::string& id : f.assigned_tag_ids) {
                if (id == tag.id) {
                    assigned = true;
                    break;
                }
            }
            const ShapedText st = p.shape(type::caption, tag.name);
            const RectF chip{cx, y, st.width() + p.px(28.0F), p.px(24.0F)};
            if (chip.right() > layout_.body.right()) {
                cx = layout_.body.x;
                y += p.px(28.0F);
            }
            const RectF chip2{cx, y, st.width() + p.px(28.0F), p.px(24.0F)};
            layout_.tag_chips.push_back(chip2);
            const Color tc = tag_color(tag.color);
            r.fill_rounded_rect(chip2, p.px(p.radii().sm),
                                assigned ? tc.with_alpha(0.35F) : pal.surface);
            r.fill_rect(RectF{chip2.x + p.px(6.0F), chip2.y + p.px(7.0F), p.px(10.0F), p.px(10.0F)},
                        tc);
            p.draw(st, std::round(chip2.x + p.px(20.0F)),
                   std::round(chip2.y + ((chip2.h + st.cap_height()) * 0.5F)), pal.text_primary);
            if (f.enabled && f.pointer.pressed && contains(chip2, f.pointer.x, f.pointer.y)) {
                Intent intent;
                intent.kind = Intent::Kind::PropertiesToggleTag;
                intent.text = tag.id;
                f.intents.push_back(std::move(intent));
            }
            cx = chip2.right() + p.px(6.0F);
        }
    } else if (tab_ == PropertiesTab::Permissions) {
        float y = layout_.body.y;
        p.draw(p.shape(type::section, tr("props.perm.matrix")), layout_.body.x, y + p.px(12.0F),
               pal.text_secondary);
        static constexpr const char* kGroups[] = {"props.perm.owner", "props.perm.group",
                                                  "props.perm.other"};
        static constexpr const char* kBits[] = {"props.perm.r", "props.perm.w", "props.perm.x"};
        static constexpr std::uint32_t kMasks[] = {
            properties::PosixMode::kOwnerRead,  properties::PosixMode::kOwnerWrite,
            properties::PosixMode::kOwnerExec,  properties::PosixMode::kGroupRead,
            properties::PosixMode::kGroupWrite, properties::PosixMode::kGroupExec,
            properties::PosixMode::kOtherRead,  properties::PosixMode::kOtherWrite,
            properties::PosixMode::kOtherExec,  properties::PosixMode::kSetUid,
            properties::PosixMode::kSetGid,     properties::PosixMode::kSticky,
        };
        for (int g = 0; g < 3; ++g) {
            p.draw(p.shape(type::caption, tr(kGroups[g])), layout_.body.x,
                   layout_.body.y + p.px(48.0F) + static_cast<float>(g) * p.px(28.0F),
                   pal.text_secondary);
        }
        for (int b = 0; b < 3; ++b) {
            p.draw(p.shape(type::caption, tr(kBits[b])),
                   layout_.body.x + p.px(90.0F) + static_cast<float>(b) * p.px(56.0F),
                   layout_.body.y + p.px(28.0F), pal.text_muted);
        }
        const bool can = f.enabled && props.can_chmod;
        for (std::size_t i = 0; i < 12 && i < layout_.perm_checks.size(); ++i) {
            const bool on = (draft_mode_.bits & kMasks[i]) != 0U;
            if (draw_check(p, pal, layout_.perm_checks[i], on, can, f.pointer)) {
                draft_mode_.set_bit(kMasks[i], !on);
            }
        }
        static constexpr const char* kSpecial[] = {"props.perm.setuid", "props.perm.setgid",
                                                   "props.perm.sticky"};
        for (int s = 0; s < 3; ++s) {
            p.draw(p.shape(type::caption, tr(kSpecial[s])),
                   layout_.body.x + p.px(90.0F) + static_cast<float>(s) * p.px(56.0F),
                   layout_.perm_checks[9].y + p.px(28.0F), pal.text_muted);
        }

        const std::string oct = properties::format_octal_mode(draft_mode_);
        r.fill_rounded_rect(layout_.octal_field, p.px(p.radii().sm), pal.surface);
        p.draw(p.shape(type::numeric, oct), layout_.octal_field.x + p.px(10.0F),
               layout_.octal_field.y + p.px(18.0F), pal.text_primary);

        const bool hov_apply = can && contains(layout_.apply_btn, f.pointer.x, f.pointer.y);
        r.fill_rounded_rect(layout_.apply_btn, p.px(p.radii().sm),
                            hov_apply ? pal.accent : pal.chip);
        p.draw(p.shape(type::caption, tr("props.perm.apply")), layout_.apply_btn.x + p.px(16.0F),
               layout_.apply_btn.y + p.px(18.0F), hov_apply ? pal.on_accent : pal.chip_text);
        if (can && f.pointer.pressed && hov_apply) {
            Intent intent;
            intent.kind = Intent::Kind::PropertiesApplyMode;
            intent.index = draft_mode_.bits;
            intent.additive = recursive_;
            f.intents.push_back(std::move(intent));
        }

        const bool hov_rec = f.enabled && contains(layout_.recursive_btn, f.pointer.x, f.pointer.y);
        if (hov_rec && f.pointer.pressed) {
            recursive_ = !recursive_;
        }
        r.fill_rounded_rect(layout_.recursive_btn, p.px(p.radii().sm),
                            recursive_ ? pal.chip : pal.surface);
        p.draw(p.shape(type::caption, tr("props.perm.recursive")),
               layout_.recursive_btn.x + p.px(8.0F), layout_.recursive_btn.y + p.px(18.0F),
               pal.text_primary);

        p.draw(p.shape(type::caption, tr("props.perm.owner_name")), layout_.body.x,
               layout_.octal_field.bottom() + p.px(28.0F), pal.text_secondary);
        p.draw(p.shape(type::body,
                       props.owner_name.empty() ? std::to_string(props.uid) : props.owner_name),
               layout_.body.x + p.px(120.0F), layout_.octal_field.bottom() + p.px(28.0F),
               pal.text_primary);
        p.draw(p.shape(type::caption, tr("props.perm.group_name")), layout_.body.x,
               layout_.octal_field.bottom() + p.px(52.0F), pal.text_secondary);
        p.draw(p.shape(type::body,
                       props.group_name.empty() ? std::to_string(props.gid) : props.group_name),
               layout_.body.x + p.px(120.0F), layout_.octal_field.bottom() + p.px(52.0F),
               pal.text_primary);

        p.draw(p.shape(type::section, tr("props.lockers")), layout_.body.x,
               layout_.refresh_lockers_btn.y - p.px(48.0F), pal.text_secondary);
        layout_.locker_rows.clear();
        float ly = layout_.refresh_lockers_btn.y - p.px(28.0F);
        for (std::size_t i = 0; i < f.lockers.size(); ++i) {
            const properties::LockerProcess& lp = f.lockers[i];
            const RectF row{layout_.body.x, ly - static_cast<float>(i) * p.px(22.0F),
                            layout_.body.w, p.px(20.0F)};
            layout_.locker_rows.push_back(row);
            const std::string line = lp.name + " (pid " + std::to_string(lp.pid) + ")";
            p.draw(p.shape(type::caption, line), row.x, row.y + p.px(14.0F), pal.text_primary);
        }
        if (f.lockers.empty()) {
            p.draw(p.shape(type::caption, tr("props.lockers.empty")), layout_.body.x,
                   layout_.refresh_lockers_btn.y - p.px(28.0F), pal.text_muted);
        }
        const bool hov_ref =
            f.enabled && contains(layout_.refresh_lockers_btn, f.pointer.x, f.pointer.y);
        r.fill_rounded_rect(layout_.refresh_lockers_btn, p.px(p.radii().sm),
                            hov_ref ? pal.control_hover : pal.surface);
        p.draw(p.shape(type::caption, tr("props.lockers.refresh")),
               layout_.refresh_lockers_btn.x + p.px(10.0F),
               layout_.refresh_lockers_btn.y + p.px(18.0F), pal.text_primary);
        if (f.enabled && f.pointer.pressed && hov_ref) {
            Intent intent;
            intent.kind = Intent::Kind::PropertiesRefreshLockers;
            f.intents.push_back(std::move(intent));
        }
    } else {
        HashPanelFrame hf{
            .painter = p,
            .palette = pal,
            .pointer = f.pointer,
            .intents = f.intents,
            .body = layout_.body,
            .result = f.hash_result,
            .progress = f.hash_progress,
            .computing = f.hashing,
            .enabled = f.enabled,
            .compare_edit = &hash_panel_.compare_edit(),
            .compare_scroll = &hash_panel_.compare_scroll(),
        };
        hash_panel_.draw(hf);
    }
}

} // namespace navigator::ui

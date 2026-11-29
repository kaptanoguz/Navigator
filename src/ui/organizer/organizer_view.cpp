// src/ui/organizer/organizer_view.cpp — see organizer_view.hpp.
#include "organizer/organizer_view.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>

#include <navigator/i18n.hpp>

#include "i18n/catalog.hpp"

namespace navigator::ui {
namespace {

bool draw_btn(const Painter& p, const Palette& pal, const RectF& r, std::string_view label,
              bool enabled, bool primary, const PointerInput& pointer) {
    Renderer& ren = p.renderer();
    const bool hov = enabled && contains(r, pointer.x, pointer.y);
    const float rad = p.px(p.radii().sm);
    const float border = std::max(1.0F, std::round(p.px(1.0F)));
    Color bg = primary ? (hov ? pal.accent : pal.chip) : (hov ? pal.control_hover : pal.surface);
    Color fg = primary ? (hov ? pal.on_accent : pal.chip_text) : pal.text_primary;
    if (!enabled) {
        bg = pal.surface;
        fg = pal.text_muted;
    }
    ren.fill_rounded_rect(r, rad, bg);
    ren.stroke_rounded_rect(r, rad, border, primary ? pal.accent : pal.border);
    const ShapedText st = p.shape(type::caption, label);
    p.draw(st, std::round(r.x + ((r.w - st.width()) * 0.5F)),
           std::round(r.y + ((r.h + st.cap_height()) * 0.5F)), fg);
    return enabled && pointer.pressed && hov;
}

Color status_color(const Palette& pal, organizer::StepStatus st) noexcept {
    switch (st) {
    case organizer::StepStatus::Ready: return pal.success;
    case organizer::StepStatus::NoChange: return pal.text_muted;
    case organizer::StepStatus::Collision: return pal.warning;
    case organizer::StepStatus::InvalidTarget: return pal.danger;
    }
    return pal.text_muted;
}

} // namespace

const char* organizer_step_status_key(organizer::StepStatus status) noexcept {
    switch (status) {
    case organizer::StepStatus::Ready: return "organizer.status.ready";
    case organizer::StepStatus::NoChange: return "organizer.status.no_change";
    case organizer::StepStatus::Collision: return "organizer.status.collision";
    case organizer::StepStatus::InvalidTarget: return "organizer.status.invalid";
    }
    return "organizer.status.ready";
}

const char* organizer_button_label_key(OrganizerButton btn) noexcept {
    switch (btn) {
    case OrganizerButton::Preview: return "organizer.btn.preview";
    case OrganizerButton::Apply: return "organizer.btn.apply";
    case OrganizerButton::Undo: return "organizer.btn.undo";
    case OrganizerButton::Save: return "organizer.btn.save";
    case OrganizerButton::Close: return "organizer.btn.close";
    case OrganizerButton::AddRule: return "organizer.btn.add_rule";
    case OrganizerButton::Count: break;
    }
    return "organizer.btn.preview";
}

OrganizerLayout layout_organizer(RectF body, float scale, std::size_t rule_count,
                                 std::size_t preview_count) noexcept {
    OrganizerLayout out;
    out.panel = body;
    const float pad = 10.0F * scale;
    const float tool_h = 32.0F * scale;
    out.toolbar = RectF{body.x + pad, body.bottom() - pad - tool_h, body.w - pad * 2.0F, tool_h};
    constexpr auto kBtns = static_cast<std::size_t>(OrganizerButton::Count);
    out.buttons.assign(kBtns, RectF{});
    const float btn_w = std::max(64.0F * scale, (out.toolbar.w - 5.0F * 6.0F * scale) / 6.0F);
    float bx = out.toolbar.x;
    for (std::size_t i = 0; i < kBtns; ++i) {
        out.buttons[i] = RectF{bx, out.toolbar.y, btn_w, tool_h};
        bx += btn_w + 6.0F * scale;
    }

    const float content_h = std::max(0.0F, out.toolbar.y - body.y - pad * 2.0F - 24.0F * scale);
    const float rules_w = std::max(180.0F * scale, body.w * 0.36F);
    out.rules_list = RectF{body.x + pad, body.y + pad + 22.0F * scale, rules_w, content_h};
    out.preview_table =
        RectF{out.rules_list.right() + 8.0F * scale, out.rules_list.y,
              body.right() - pad - (out.rules_list.right() + 8.0F * scale), content_h};

    const float row_h = 26.0F * scale;
    out.rule_rows.resize(rule_count);
    for (std::size_t i = 0; i < rule_count; ++i) {
        out.rule_rows[i] = RectF{out.rules_list.x, out.rules_list.y + static_cast<float>(i) * row_h,
                                 out.rules_list.w, row_h};
    }
    out.preview_rows.resize(preview_count);
    for (std::size_t i = 0; i < preview_count; ++i) {
        out.preview_rows[i] =
            RectF{out.preview_table.x, out.preview_table.y + static_cast<float>(i) * row_h,
                  out.preview_table.w, row_h};
    }
    return out;
}

bool OrganizerView::hit(float x, float y) const noexcept { return contains(layout_.panel, x, y); }

void OrganizerView::draw(const OrganizerFrame& f) {
    const std::size_t preview_n = f.plan != nullptr ? f.plan->steps.size() : 0;
    layout_ = layout_organizer(f.body, f.painter.scale(), f.rules.size(), preview_n);
    if (f.selected_rule != static_cast<std::size_t>(-1)) {
        selected_rule_ = f.selected_rule;
    }

    const Painter& p = f.painter;
    Renderer& r = p.renderer();
    const Palette& pal = f.palette;

    p.draw_card_shadow(f.body, p.px(p.radii().md), pal.shadow);
    p.draw_card(f.body, p.px(p.radii().md), pal, true);

    p.draw(p.shape(type::section, tr("organizer.title")), f.body.x + p.px(12.0F),
           f.body.y + p.px(18.0F), pal.text_secondary);

    // Rules list.
    p.draw(p.shape(type::caption, tr("organizer.rules")), layout_.rules_list.x,
           layout_.rules_list.y - p.px(4.0F), pal.text_muted);
    if (f.enabled && contains(layout_.rules_list, f.pointer.x, f.pointer.y) &&
        f.pointer.wheel_y != 0.0F) {
        rules_scroll_ = std::max(0.0F, rules_scroll_ - f.pointer.wheel_y * p.px(26.0F));
    }
    for (std::size_t i = 0; i < f.rules.size() && i < layout_.rule_rows.size(); ++i) {
        RectF row = layout_.rule_rows[i];
        row.y -= rules_scroll_;
        if (row.bottom() < layout_.rules_list.y || row.y > layout_.rules_list.bottom()) {
            continue;
        }
        const organizer::OrganizerRule& rule = f.rules[i];
        const bool sel = i == selected_rule_;
        const bool hov = f.enabled && contains(row, f.pointer.x, f.pointer.y);
        if (sel) {
            r.fill_rounded_rect(row, p.px(p.radii().sm), pal.selection);
        } else if (hov) {
            r.fill_rounded_rect(row, p.px(p.radii().sm), pal.row_hover);
        }
        const std::string label =
            (rule.enabled ? "" : std::string("[ ] ")) + (rule.name.empty() ? rule.id : rule.name);
        p.draw(p.shape(type::body, label), row.x + p.px(8.0F),
               row.y + ((row.h + p.px(10.0F)) * 0.5F),
               rule.enabled ? pal.text_primary : pal.text_muted);
        if (f.enabled && f.pointer.pressed && hov) {
            selected_rule_ = i;
        }
    }
    if (f.rules.empty()) {
        p.draw(p.shape(type::body, tr("organizer.rules_empty")), layout_.rules_list.x + p.px(8.0F),
               layout_.rules_list.y + p.px(24.0F), pal.text_muted);
    }

    // Preview table header.
    p.draw(p.shape(type::caption, tr("organizer.preview")), layout_.preview_table.x,
           layout_.preview_table.y - p.px(4.0F), pal.text_muted);
    if (f.plan == nullptr) {
        p.draw(p.shape(type::body, tr("organizer.preview_needed")),
               layout_.preview_table.x + p.px(8.0F), layout_.preview_table.y + p.px(24.0F),
               pal.warning);
    } else {
        if (f.enabled && contains(layout_.preview_table, f.pointer.x, f.pointer.y) &&
            f.pointer.wheel_y != 0.0F) {
            preview_scroll_ = std::max(0.0F, preview_scroll_ - f.pointer.wheel_y * p.px(26.0F));
        }
        for (std::size_t i = 0; i < f.plan->steps.size() && i < layout_.preview_rows.size(); ++i) {
            RectF row = layout_.preview_rows[i];
            row.y -= preview_scroll_;
            if (row.bottom() < layout_.preview_table.y || row.y > layout_.preview_table.bottom()) {
                continue;
            }
            const organizer::PlanStep& step = f.plan->steps[i];
            const bool hov = f.enabled && contains(row, f.pointer.x, f.pointer.y);
            if (hov) {
                r.fill_rounded_rect(row, p.px(p.radii().sm), pal.row_hover);
            }
            std::string line = step.source.filename().string();
            line.append(" → ");
            if (step.destination.empty()) {
                line.append(tr("organizer.trash"));
            } else {
                line.append(step.destination.filename().string());
            }
            p.draw(p.shape(type::caption, line), row.x + p.px(4.0F),
                   row.y + ((row.h + p.px(10.0F)) * 0.5F), pal.text_primary);
            const ShapedText st =
                p.shape(type::caption, tr(organizer_step_status_key(step.status)));
            p.draw(st, std::round(row.right() - st.width() - p.px(6.0F)),
                   std::round(row.y + ((row.h + st.cap_height()) * 0.5F)),
                   status_color(pal, step.status));
        }
        std::string summary =
            tr_count("organizer.ready", static_cast<std::uint64_t>(f.plan->ready_count));
        summary.append(" · ");
        summary.append(
            tr_count("organizer.collisions", static_cast<std::uint64_t>(f.plan->collision_count)));
        p.draw(p.shape(type::caption, summary), layout_.preview_table.x,
               layout_.toolbar.y - p.px(8.0F), pal.text_secondary);
    }

    const bool can_apply = f.enabled && f.plan != nullptr && f.plan->can_apply();
    for (std::size_t i = 0; i < layout_.buttons.size(); ++i) {
        const auto btn = static_cast<OrganizerButton>(i);
        bool ok = f.enabled;
        bool primary = false;
        switch (btn) {
        case OrganizerButton::Preview: break;
        case OrganizerButton::Apply:
            ok = can_apply;
            primary = true;
            break;
        case OrganizerButton::Undo: ok = f.enabled && f.can_undo; break;
        case OrganizerButton::Save:
        case OrganizerButton::Close:
        case OrganizerButton::AddRule: break;
        case OrganizerButton::Count: ok = false; break;
        }
        if (draw_btn(p, pal, layout_.buttons[i], tr(organizer_button_label_key(btn)), ok, primary,
                     f.pointer)) {
            Intent intent;
            switch (btn) {
            case OrganizerButton::Preview: intent.kind = Intent::Kind::OrganizerPreview; break;
            case OrganizerButton::Apply: intent.kind = Intent::Kind::OrganizerApply; break;
            case OrganizerButton::Undo: intent.kind = Intent::Kind::OrganizerUndo; break;
            case OrganizerButton::Save: intent.kind = Intent::Kind::OrganizerSaveRules; break;
            case OrganizerButton::Close: intent.kind = Intent::Kind::OrganizerClose; break;
            case OrganizerButton::AddRule:
                // Wave 3 opens a rule editor; emit SaveRules as a no-op signal with index.
                intent.kind = Intent::Kind::OrganizerSaveRules;
                intent.index = static_cast<std::size_t>(-1);
                intent.additive = true;
                break;
            case OrganizerButton::Count: break;
            }
            f.intents.push_back(std::move(intent));
        }
    }
}

} // namespace navigator::ui

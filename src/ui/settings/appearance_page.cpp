// src/ui/settings/appearance_page.cpp — Phase 9B + v0.2.0 Settings "Appearance" page.
#include "settings/appearance_page.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>

#include <navigator/i18n.hpp>

namespace navigator::ui {
namespace {

bool draw_pill_btn(const Painter& p, const Palette& pal, const RectF& r, std::string_view label,
                   bool active, const PointerInput& pointer) {
    Renderer& ren = p.renderer();
    const bool hov = contains(r, pointer.x, pointer.y);
    const float rad = p.px(p.radii().sm);
    const float border_px = std::max(1.0F, std::round(p.px(1.0F)));
    Color bg = active ? pal.chip : (hov ? pal.control_hover : pal.surface);
    Color border = active ? pal.accent : pal.border;
    Color fg = active ? pal.chip_text : pal.text_primary;
    ren.fill_rounded_rect(r, rad, bg);
    ren.stroke_rounded_rect(r, rad, border_px, border);
    const ShapedText t = p.shape(type::caption, label);
    p.draw(t, std::round(r.x + ((r.w - t.width()) * 0.5F)),
           std::round(r.y + ((r.h + t.cap_height()) * 0.5F)), fg);
    return pointer.pressed && hov;
}

bool draw_stepper_row(const Painter& p, const Palette& pal, float x, float y, float w, float row_h,
                      std::string_view label, std::string_view value_text, bool can_dec,
                      bool can_inc, int& delta_out, const PointerInput& pointer) {
    delta_out = 0;
    const float base_y = y + (row_h * 0.65F);
    p.draw(p.shape(type::body, label), x, base_y, pal.text_primary);

    const float btn_w = p.px(28.0F);
    const float btn_h = p.px(26.0F);
    const float val_w = p.px(64.0F);
    const float by = y + ((row_h - btn_h) * 0.5F);
    const RectF inc_r{x + w - btn_w, by, btn_w, btn_h};
    const RectF val_r{inc_r.x - val_w - p.px(4.0F), by, val_w, btn_h};
    const RectF dec_r{val_r.x - btn_w - p.px(4.0F), by, btn_w, btn_h};

    if (can_dec && draw_pill_btn(p, pal, dec_r, "-", false, pointer)) {
        delta_out = -1;
        return true;
    }
    if (!can_dec) {
        (void)draw_pill_btn(p, pal, dec_r, "-", false, PointerInput{});
    }
    const ShapedText vt = p.shape(type::numeric, value_text);
    p.draw(vt, std::round(val_r.x + ((val_r.w - vt.width()) * 0.5F)),
           std::round(val_r.y + ((val_r.h + vt.cap_height()) * 0.5F)), pal.text_primary);
    if (can_inc && draw_pill_btn(p, pal, inc_r, "+", false, pointer)) {
        delta_out = +1;
        return true;
    }
    if (!can_inc) {
        (void)draw_pill_btn(p, pal, inc_r, "+", false, PointerInput{});
    }
    return false;
}

bool draw_toggle_row(const Painter& p, const Palette& pal, float x, float y, float w, float row_h,
                     std::string_view label, bool& value, const PointerInput& pointer) {
    const float base_y = y + (row_h * 0.65F);
    p.draw(p.shape(type::body, label), x, base_y, pal.text_primary);

    const float btn_w = p.px(74.0F);
    const float btn_h = p.px(26.0F);
    const RectF br{x + w - btn_w, y + ((row_h - btn_h) * 0.5F), btn_w, btn_h};
    const std::string_view state_label = value ? tr("settings.on") : tr("settings.off");
    if (draw_pill_btn(p, pal, br, state_label, value, pointer)) {
        value = !value;
        return true;
    }
    return false;
}

std::uint32_t pack_rgba(appearance::Rgba8 c) noexcept {
    return (static_cast<std::uint32_t>(c.r) << 24U) | (static_cast<std::uint32_t>(c.g) << 16U) |
           (static_cast<std::uint32_t>(c.b) << 8U) | static_cast<std::uint32_t>(c.a);
}

Color swatch_color(appearance::Rgba8 c) noexcept {
    constexpr float inv = 1.0F / 255.0F;
    return Color{static_cast<float>(c.r) * inv, static_cast<float>(c.g) * inv,
                 static_cast<float>(c.b) * inv, 1.0F};
}

} // namespace

bool draw_appearance_page(const AppearancePageFrame& f) {
    bool dirty = false;
    const Painter& p = f.painter;
    const Palette& pal = f.palette;
    appearance::AppearanceSettings& settings = f.settings;
    Renderer& ren = p.renderer();
    const float pad = p.px(18.0F);
    const float x = f.body.x + pad;
    const float w = f.body.w - (2.0F * pad);
    float y = f.body.y + p.px(14.0F);
    const float border_px = std::max(1.0F, std::round(p.px(1.0F)));

    // Section 1: Theme cards.
    p.draw(p.shape(type::section, tr("settings.appearance.theme")), x, y + p.px(12.0F),
           pal.text_secondary);
    y += p.px(22.0F);

    struct ThemeChoice {
        std::string id;
        std::string name;
        Palette preview;
    };
    std::vector<ThemeChoice> choices;
    choices.push_back(ThemeChoice{std::string(appearance::kBuiltinDarkId),
                                  std::string(tr("settings.appearance.theme_dark")),
                                  builtin_palette(appearance::kBuiltinDarkId)});
    choices.push_back(ThemeChoice{std::string(appearance::kBuiltinLightId),
                                  std::string(tr("settings.appearance.theme_light")),
                                  builtin_palette(appearance::kBuiltinLightId)});
    choices.push_back(ThemeChoice{std::string(appearance::kBuiltinBlackId),
                                  std::string(tr("settings.appearance.theme_oled")),
                                  builtin_palette(appearance::kBuiltinBlackId)});
    choices.push_back(ThemeChoice{std::string(appearance::kBuiltinNordId),
                                  std::string(tr("settings.appearance.theme_nord")),
                                  builtin_palette(appearance::kBuiltinNordId)});
    choices.push_back(ThemeChoice{std::string(appearance::kBuiltinCatppuccinId),
                                  std::string(tr("settings.appearance.theme_catppuccin")),
                                  builtin_palette(appearance::kBuiltinCatppuccinId)});
    choices.push_back(ThemeChoice{std::string(appearance::kBuiltinSlateId),
                                  std::string(tr("settings.appearance.theme_slate")),
                                  builtin_palette(appearance::kBuiltinSlateId)});
    for (const appearance::ThemeScheme& sc : f.custom_themes) {
        choices.push_back(
            ThemeChoice{sc.id, sc.name.empty() ? sc.id : sc.name, palette_from_scheme(sc)});
    }

    const float card_h = p.px(56.0F);
    const float gap = p.px(8.0F);
    const float card_w = std::max(p.px(140.0F), (w - (2.0F * gap)) / 3.0F);
    float cx = x;
    std::size_t card_index = 0;
    for (const ThemeChoice& ch : choices) {
        if (cx + card_w > x + w + 0.5F && cx > x) {
            cx = x;
            y += card_h + gap;
        }
        const RectF cr{cx, y, card_w, card_h};
        const bool active = settings.theme_id == ch.id;
        const bool hov = contains(cr, f.pointer.x, f.pointer.y);
        const float rad = p.px(p.radii().md);
        p.draw_card_shadow(cr, rad, pal.shadow);
        ren.fill_rounded_rect(cr, rad, active ? pal.chip : (hov ? pal.control_hover : pal.card_bg));
        ren.stroke_rounded_rect(cr, rad, active ? p.px(1.5F) : border_px,
                                active ? pal.accent : pal.border);
        if (active || hov) {
            p.draw_glass_highlight(cr, rad, pal.glass_highlight);
        }

        const float sw = p.px(14.0F);
        const float sy = cr.y + p.px(10.0F);
        ren.fill_rounded_rect(RectF{cr.x + p.px(10.0F), sy, sw, sw}, sw * 0.5F,
                              ch.preview.background);
        ren.stroke_rounded_rect(RectF{cr.x + p.px(10.0F), sy, sw, sw}, sw * 0.5F, border_px,
                                pal.border);
        ren.fill_rounded_rect(RectF{cr.x + p.px(28.0F), sy, sw, sw}, sw * 0.5F, ch.preview.accent);
        ren.fill_rounded_rect(RectF{cr.x + p.px(46.0F), sy, sw, sw}, sw * 0.5F, ch.preview.surface);

        const ShapedText nt = p.shape(type::caption, ch.name);
        p.draw(nt, cr.x + p.px(10.0F),
               std::round(cr.y + cr.h - p.px(10.0F) - (nt.cap_height() * 0.15F)),
               active ? pal.chip_text : pal.text_primary);

        if (f.pointer.pressed && hov && !active) {
            settings.theme_id = ch.id;
            Intent intent;
            intent.kind = Intent::Kind::SetThemeId;
            intent.text = ch.id;
            f.intents.push_back(std::move(intent));
            dirty = true;
        }
        (void)card_index;
        ++card_index;
        cx += card_w + gap;
    }
    y += card_h + p.px(14.0F);
    ren.fill_rect(RectF{x, y, w, border_px}, pal.border);
    y += p.px(10.0F);

    // Section 2: Accent + backdrop + icon pack + command bar.
    const float row_h = p.px(36.0F);
    p.draw(p.shape(type::section, tr("settings.appearance.accent")), x, y + p.px(12.0F),
           pal.text_secondary);
    y += p.px(22.0F);

    static constexpr appearance::Rgba8 kAccents[] = {
        {0x8E, 0xA6, 0xFF, 0xFF}, {0x3F, 0x63, 0xDB, 0xFF}, {0x88, 0xC0, 0xD0, 0xFF},
        {0xCB, 0xA6, 0xF7, 0xFF}, {0xE0, 0xA4, 0x5A, 0xFF}, {0x52, 0xD6, 0x81, 0xFF},
        {0xEF, 0x6B, 0x62, 0xFF}, {0xE5, 0x7B, 0xB8, 0xFF},
    };
    float ax = x;
    const float swatch = p.px(22.0F);
    for (const appearance::Rgba8& accent : kAccents) {
        const RectF sr{ax, y, swatch, swatch};
        const bool active = settings.accent_override && settings.accent_override->r == accent.r &&
                            settings.accent_override->g == accent.g &&
                            settings.accent_override->b == accent.b;
        const bool hov = contains(sr, f.pointer.x, f.pointer.y);
        ren.fill_rounded_rect(sr, swatch * 0.5F, swatch_color(accent));
        ren.stroke_rounded_rect(sr, swatch * 0.5F, active ? p.px(2.0F) : border_px,
                                active ? pal.text_primary : pal.border);
        if (f.pointer.pressed && hov) {
            settings.accent_override = accent;
            settings.follow_system_accent = false;
            Intent intent;
            intent.kind = Intent::Kind::SetAccentColor;
            intent.index = pack_rgba(accent);
            intent.additive = true;
            f.intents.push_back(std::move(intent));
            dirty = true;
        }
        ax += swatch + p.px(6.0F);
    }
    // Clear override swatch.
    {
        const RectF sr{ax, y, swatch, swatch};
        const bool active = !settings.accent_override;
        const bool hov = contains(sr, f.pointer.x, f.pointer.y);
        ren.fill_rounded_rect(sr, swatch * 0.5F, pal.surface);
        ren.stroke_rounded_rect(sr, swatch * 0.5F, border_px, active ? pal.accent : pal.border);
        if (f.pointer.pressed && hov) {
            settings.accent_override.reset();
            Intent intent;
            intent.kind = Intent::Kind::SetAccentColor;
            intent.additive = false;
            f.intents.push_back(std::move(intent));
            dirty = true;
        }
    }
    y += swatch + p.px(8.0F);

    if (draw_toggle_row(p, pal, x, y, w, row_h, tr("settings.appearance.follow_system_accent"),
                        settings.follow_system_accent, f.pointer)) {
        Intent intent;
        intent.kind = Intent::Kind::SetFollowSystemAccent;
        intent.additive = settings.follow_system_accent;
        f.intents.push_back(std::move(intent));
        if (settings.follow_system_accent) {
            settings.accent_override.reset();
            (void)f.detected_system_accent; // Wave 3 applies live preview from this probe.
        }
        dirty = true;
    }
    y += row_h;

    // Backdrop style.
    p.draw(p.shape(type::body, tr("settings.appearance.backdrop")), x, y + (row_h * 0.65F),
           pal.text_primary);
    {
        const float bw = p.px(88.0F);
        const float bh = p.px(26.0F);
        const float by = y + ((row_h - bh) * 0.5F);
        struct Opt {
            appearance::BackdropStyle style;
            const char* key;
        };
        const Opt opts[] = {
            {appearance::BackdropStyle::Solid, "settings.appearance.backdrop_solid"},
            {appearance::BackdropStyle::SoftTint, "settings.appearance.backdrop_soft"},
            {appearance::BackdropStyle::GlassWash, "settings.appearance.backdrop_glass"}};
        float bx = x + w - ((bw + p.px(6.0F)) * 3.0F) + p.px(6.0F);
        for (const Opt& opt : opts) {
            const RectF br{bx, by, bw, bh};
            if (draw_pill_btn(p, pal, br, tr(opt.key), settings.backdrop == opt.style, f.pointer)) {
                if (settings.backdrop != opt.style) {
                    settings.backdrop = opt.style;
                    Intent intent;
                    intent.kind = Intent::Kind::SetBackdropStyle;
                    intent.index = static_cast<std::size_t>(opt.style);
                    f.intents.push_back(std::move(intent));
                    dirty = true;
                }
            }
            bx += bw + p.px(6.0F);
        }
    }
    y += row_h;

    // Icon pack (display + clear-to-builtin).
    {
        p.draw(p.shape(type::body, tr("settings.appearance.icon_pack")), x, y + (row_h * 0.65F),
               pal.text_primary);
        const std::string pack_label =
            settings.icon_pack.empty() ? std::string(tr("settings.appearance.icon_pack_builtin"))
                                       : settings.icon_pack;
        const ShapedText pt = p.shape(type::caption, pack_label);
        p.draw(pt, x + w - pt.width() - p.px(80.0F), y + (row_h * 0.65F), pal.text_secondary);
        const RectF clear_r{x + w - p.px(74.0F), y + ((row_h - p.px(26.0F)) * 0.5F), p.px(74.0F),
                            p.px(26.0F)};
        if (!settings.icon_pack.empty() &&
            draw_pill_btn(p, pal, clear_r, tr("settings.appearance.icon_pack_clear"), false,
                          f.pointer)) {
            settings.icon_pack.clear();
            Intent intent;
            intent.kind = Intent::Kind::SetIconPack;
            intent.text.clear();
            f.intents.push_back(std::move(intent));
            dirty = true;
        }
        y += row_h;
    }

    if (draw_toggle_row(p, pal, x, y, w, row_h, tr("settings.appearance.show_command_bar"),
                        settings.show_command_bar, f.pointer)) {
        Intent intent;
        intent.kind = Intent::Kind::SetShowCommandBar;
        intent.additive = settings.show_command_bar;
        f.intents.push_back(std::move(intent));
        dirty = true;
    }
    y += row_h;

    if (draw_toggle_row(p, pal, x, y, w, row_h, tr("settings.appearance.address_bar_commands"),
                        settings.address_bar_commands, f.pointer)) {
        Intent intent;
        intent.kind = Intent::Kind::SetAddressBarCommands;
        intent.additive = settings.address_bar_commands;
        f.intents.push_back(std::move(intent));
        dirty = true;
    }
    y += row_h + p.px(6.0F);
    ren.fill_rect(RectF{x, y, w, border_px}, pal.border);
    y += p.px(10.0F);

    // Section 3: Layout & Typography controls.
    {
        p.draw(p.shape(type::body, tr("settings.appearance.density")), x, y + (row_h * 0.65F),
               pal.text_primary);
        const float bw = p.px(94.0F);
        const float bh = p.px(26.0F);
        const float by = y + ((row_h - bh) * 0.5F);
        const RectF comf_r{x + w - bw, by, bw, bh};
        const RectF comp_r{comf_r.x - bw - p.px(6.0F), by, bw, bh};
        if (draw_pill_btn(p, pal, comp_r, tr("settings.appearance.compact"),
                          settings.density == appearance::UiDensity::Compact, f.pointer)) {
            if (settings.density != appearance::UiDensity::Compact) {
                settings.density = appearance::UiDensity::Compact;
                dirty = true;
            }
        }
        if (draw_pill_btn(p, pal, comf_r, tr("settings.appearance.comfortable"),
                          settings.density == appearance::UiDensity::Comfortable, f.pointer)) {
            if (settings.density != appearance::UiDensity::Comfortable) {
                settings.density = appearance::UiDensity::Comfortable;
                dirty = true;
            }
        }
        y += row_h;
    }

    {
        int delta = 0;
        const std::string val = std::to_string(settings.font_scale_percent) + "%";
        if (draw_stepper_row(p, pal, x, y, w, row_h, tr("settings.appearance.font_size"), val,
                             settings.font_scale_percent > appearance::kMinFontScalePercent,
                             settings.font_scale_percent < appearance::kMaxFontScalePercent, delta,
                             f.pointer)) {
            settings.font_scale_percent = appearance::clamp_font_scale(
                settings.font_scale_percent + (delta * appearance::kFontScaleStepPercent));
            dirty = true;
        }
        y += row_h;
    }

    {
        int delta = 0;
        const std::string val = std::to_string(settings.spacing_scale_percent) + "%";
        if (draw_stepper_row(p, pal, x, y, w, row_h, tr("settings.appearance.spacing"), val,
                             settings.spacing_scale_percent > appearance::kMinSpacingScalePercent,
                             settings.spacing_scale_percent < appearance::kMaxSpacingScalePercent,
                             delta, f.pointer)) {
            settings.spacing_scale_percent = appearance::clamp_spacing_scale(
                settings.spacing_scale_percent + (delta * appearance::kSpacingScaleStepPercent));
            dirty = true;
        }
        y += row_h;
    }

    {
        int delta = 0;
        const std::string val = std::to_string(settings.corner_radius_dp) + " dp";
        if (draw_stepper_row(p, pal, x, y, w, row_h, tr("settings.appearance.corner_radius"), val,
                             settings.corner_radius_dp > appearance::kMinCornerRadiusDp,
                             settings.corner_radius_dp < appearance::kMaxCornerRadiusDp, delta,
                             f.pointer)) {
            settings.corner_radius_dp =
                appearance::clamp_corner_radius(settings.corner_radius_dp + delta);
            dirty = true;
        }
        y += row_h;
    }

    y += p.px(6.0F);
    ren.fill_rect(RectF{x, y, w, border_px}, pal.border);
    y += p.px(6.0F);

    if (draw_toggle_row(p, pal, x, y, w, row_h, tr("settings.appearance.animations"),
                        settings.animations, f.pointer)) {
        dirty = true;
    }
    y += row_h;

    if (draw_toggle_row(p, pal, x, y, w, row_h, tr("settings.appearance.alternating_rows"),
                        settings.alternating_rows, f.pointer)) {
        dirty = true;
    }
    y += row_h + p.px(10.0F);

    const float rst_w = p.px(148.0F);
    const float rst_h = p.px(28.0F);
    const RectF rst_r{x, y, rst_w, rst_h};
    if (draw_pill_btn(p, pal, rst_r, tr("settings.appearance.reset"), false, f.pointer)) {
        const appearance::AppearanceSettings def;
        if (settings != def) {
            settings = def;
            dirty = true;
        }
    }
    y += rst_h + p.px(16.0F);

    // Speed Test section (optional).
    if (f.speed_test != nullptr) {
        ren.fill_rect(RectF{x, y, w, border_px}, pal.border);
        y += p.px(8.0F);
        SpeedTestFrame stf{.painter = p,
                           .palette = pal,
                           .pointer = f.pointer,
                           .intents = f.intents,
                           .body =
                               RectF{f.body.x, y, f.body.w, std::max(0.0F, f.body.bottom() - y)},
                           .default_dir = f.speed_test_dir};
        f.speed_test->draw(stf);
    }

    return dirty;
}

bool draw_appearance_page(const Painter& p, const Palette& pal, const RectF& body,
                          const PointerInput& pointer, appearance::AppearanceSettings& settings,
                          const std::vector<appearance::ThemeScheme>& custom_themes) {
    // Legacy path used by current app.cpp: no intents / speed test until Wave 3 migrates.
    static thread_local std::vector<Intent> sink;
    sink.clear();
    AppearancePageFrame frame{.painter = p,
                              .palette = pal,
                              .pointer = pointer,
                              .settings = settings,
                              .custom_themes = custom_themes,
                              .intents = sink,
                              .body = body,
                              .speed_test_dir = {},
                              .speed_test = nullptr,
                              .detected_system_accent = std::nullopt};
    return draw_appearance_page(frame);
}

} // namespace navigator::ui

// Theme tokens: WCAG contrast of text tokens against every background they sit on.
#include <array>
#include <cmath>
#include <string_view>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <navigator/appearance.hpp>
#include <navigator/ui.hpp>

#include "shell/background.hpp"
#include "theme/theme.hpp"
#include "widgets/icons.hpp"

using navigator::Theme;
using namespace navigator::ui;
using Catch::Matchers::WithinAbs;

namespace {
constexpr std::array kBuiltinIds{
    navigator::appearance::kBuiltinDarkId,       navigator::appearance::kBuiltinLightId,
    navigator::appearance::kBuiltinBlackId,      navigator::appearance::kBuiltinNordId,
    navigator::appearance::kBuiltinCatppuccinId, navigator::appearance::kBuiltinSlateId,
};
} // namespace

TEST_CASE("Contrast ratio matches WCAG reference values", "[theme]") {
    CHECK_THAT(contrast_ratio(rgb(0x000000), rgb(0xFFFFFF)), WithinAbs(21.0, 0.01));
    CHECK_THAT(contrast_ratio(rgb(0xFFFFFF), rgb(0xFFFFFF)), WithinAbs(1.0, 0.001));
    // #767676 on white is the classic 4.54:1 AA boundary.
    CHECK_THAT(contrast_ratio(rgb(0x767676), rgb(0xFFFFFF)), WithinAbs(4.54, 0.01));
}

TEST_CASE("Every text token meets its contrast target on every surface", "[theme]") {
    struct Target {
        const char* name;
        Color Palette::*token;
        float min;
    };
    constexpr std::array targets{
        Target{"text_primary", &Palette::text_primary, 7.0F},     // AAA
        Target{"text_secondary", &Palette::text_secondary, 4.5F}, // AA body text
        Target{"text_muted", &Palette::text_muted, 4.5F},         // AA body text (P2-1)
        Target{"keycap_text", &Palette::keycap_text, 4.5F},
        Target{"accent", &Palette::accent, 4.5F}, // accent used as text
    };
    struct Surface {
        const char* name;
        Color Palette::*token;
    };
    constexpr std::array surfaces{
        Surface{"background", &Palette::background},
        Surface{"background_alt", &Palette::background_alt},
        Surface{"surface", &Palette::surface},
        Surface{"surface_raised", &Palette::surface_raised},
    };
    for (const Theme t : {Theme::Dark, Theme::Light}) {
        const Palette& p = palette(t);
        for (const Target& text : targets) {
            for (const Surface& bg : surfaces) {
                const float ratio = contrast_ratio(p.*text.token, p.*bg.token);
                INFO((t == Theme::Dark ? "dark " : "light ")
                     << text.name << " on " << bg.name << " = " << ratio);
                CHECK(ratio >= text.min);
            }
        }
    }
}

TEST_CASE("Text tiers keep their hierarchy", "[theme]") {
    for (const Theme t : {Theme::Dark, Theme::Light}) {
        const Palette& p = palette(t);
        INFO((t == Theme::Dark ? "dark" : "light"));
        for (const Color& bg : {p.background, p.surface_raised}) {
            const float primary = contrast_ratio(p.text_primary, bg);
            const float secondary = contrast_ratio(p.text_secondary, bg);
            const float legend = contrast_ratio(p.keycap_text, bg);
            const float muted = contrast_ratio(p.text_muted, bg);
            CHECK(primary > secondary + 3.0F);
            // Legends read one step quieter than action labels, still above muted.
            CHECK(secondary > legend + 0.4F);
            CHECK(legend > muted + 0.4F);
            CHECK(secondary > muted + 1.2F); // muted stays visibly lighter than secondary
        }
    }
}

TEST_CASE("Keycaps separate from the background without getting heavy", "[theme]") {
    const Palette& d = palette(Theme::Dark);
    CHECK(contrast_ratio(d.keycap_border, d.background) >= 2.0F);
    CHECK(contrast_ratio(d.keycap_border, d.background) < 3.0F);
    CHECK(contrast_ratio(d.keycap_border, d.surface_raised) >= 1.6F);
    const Palette& l = palette(Theme::Light);
    CHECK(contrast_ratio(l.keycap_border, l.background) >= 1.6F);
    CHECK(contrast_ratio(l.keycap_border, l.background) < 3.0F);
}

TEST_CASE("Neutrals step up from background to raised surface", "[theme]") {
    const Palette& d = palette(Theme::Dark);
    CHECK(relative_luminance(d.background) < relative_luminance(d.surface));
    CHECK(relative_luminance(d.surface) < relative_luminance(d.surface_raised));
    CHECK(contrast_ratio(d.border, d.background) < 2.0F); // hairlines stay quiet
    const Palette& l = palette(Theme::Light);
    CHECK(contrast_ratio(l.border, l.background) < 2.0F);
    for (const Palette* p : {&d, &l}) {
        CHECK(contrast_ratio(p->accent, p->background) >= 3.0F); // non-text UI component
    }
}

TEST_CASE("Palette mix interpolates endpoints exactly", "[theme]") {
    const Palette& a = palette(Theme::Dark);
    const Palette& b = palette(Theme::Light);
    CHECK_THAT(mix(a, b, 0.0F).background.r, WithinAbs(a.background.r, 1e-4));
    CHECK_THAT(mix(a, b, 1.0F).text_primary.g, WithinAbs(b.text_primary.g, 1e-4));
    CHECK(toggled(Theme::Dark) == Theme::Light);
    CHECK(toggled(Theme::Light) == Theme::Dark);
}

TEST_CASE("Backdrop stays within one step of its palette and is opaque", "[theme]") {
    const Palette& p = palette(Theme::Dark);
    const auto px = render_backdrop(p, 64, 40);
    REQUIRE(px.size() == std::size_t{64} * 40U * 4U);
    const auto lo = static_cast<int>(p.background.r * 255.0F) - 2;
    const auto hi = static_cast<int>(p.background_alt.r * 255.0F) + 2;
    for (std::size_t i = 0; i < px.size(); i += 4) {
        CHECK(px[i + 3] == 255);
        const int r = px[i];
        if (r < lo || r > hi) {
            FAIL("backdrop red channel out of range: " << r);
        }
    }
}

TEST_CASE("Browser tokens keep text readable on banners and selection", "[theme]") {
    const auto over = [](const Color& base, const Color& overlay) {
        const float a = overlay.a;
        return Color{(base.r * (1.0F - a)) + (overlay.r * a),
                     (base.g * (1.0F - a)) + (overlay.g * a),
                     (base.b * (1.0F - a)) + (overlay.b * a), 1.0F};
    };
    for (const Theme t : {Theme::Dark, Theme::Light}) {
        const Palette& p = palette(t);
        INFO((t == Theme::Dark ? "dark" : "light"));
        // Notice banner: title, detail and the alert glyph.
        CHECK(contrast_ratio(p.text_primary, p.danger_surface) >= 7.0F);
        CHECK(contrast_ratio(p.text_secondary, p.danger_surface) >= 4.5F);
        CHECK(contrast_ratio(p.danger, p.danger_surface) >= 3.0F);
        CHECK(contrast_ratio(p.danger, p.surface) >= 4.5F);
        // Rows: secondary columns on stripes, hover and selection stay AA.
        for (const Color& overlay : {p.row_alt, p.row_hover, p.selection, p.selection_inactive}) {
            const Color bg = over(p.surface, overlay);
            CHECK(contrast_ratio(p.text_primary, bg) >= 7.0F);
            CHECK(contrast_ratio(p.text_secondary, bg) >= 4.5F);
        }
        // Alternating rows are perceptible but stay quiet.
        const float stripe = contrast_ratio(over(p.surface, p.row_alt), p.surface);
        CHECK(stripe >= 1.05F);
        CHECK(stripe <= 1.15F);
        // The selection marker and focus ring are visible UI components (>= 3:1).
        CHECK(contrast_ratio(p.selection_marker, over(p.surface, p.selection)) >= 3.0F);
        CHECK(contrast_ratio(over(p.surface, p.focus_ring), p.surface) >= 3.0F);
    }
}

TEST_CASE("Inactive-pane dimming keeps every text tier at WCAG AA", "[theme]") {
    for (const Theme t : {Theme::Dark, Theme::Light}) {
        const Palette& p = palette(t);
        const Palette d = dimmed(p, t);
        for (const Color& bg : {d.surface, d.background, d.surface_raised}) {
            INFO((t == Theme::Dark ? "dark" : "light"));
            CHECK(contrast_ratio(d.text_primary, bg) >= 4.5F);
            CHECK(contrast_ratio(d.text_secondary, bg) >= 4.5F);
            CHECK(contrast_ratio(d.text_muted, bg) >= 4.5F);
        }
        // It is a visible step down from the active pane, and keeps the hierarchy.
        CHECK(contrast_ratio(d.text_primary, d.surface) <
              contrast_ratio(p.text_primary, p.surface));
        CHECK(contrast_ratio(d.text_primary, d.surface) >
              contrast_ratio(d.text_secondary, d.surface));
        // Text on an accent fill (primary buttons, drop labels).
        CHECK(contrast_ratio(p.on_accent, p.accent) >= 4.5F);
    }
}

TEST_CASE("Inactive panes differ visibly from the active one in both themes", "[theme]") {
    // CIE L* (0..100) from WCAG relative luminance.
    const auto lightness = [](const Color& c) {
        const double y = relative_luminance(c);
        return y > 0.008856 ? (116.0 * std::cbrt(y)) - 16.0 : 903.3 * y;
    };
    for (const Theme t : {Theme::Dark, Theme::Light}) {
        const Palette& p = palette(t);
        const Palette d = dimmed(p, t);
        INFO((t == Theme::Dark ? "dark" : "light"));
        // Design review B1: the light list surface moved only ~1.03:1 before.
        CHECK(std::abs(lightness(p.surface) - lightness(d.surface)) >= 3.5);
        // The inactive list sits at or below the window background, never above it.
        CHECK(lightness(d.surface) <= lightness(p.background) + 0.01);
        // Text tiers also step down.
        CHECK(std::abs(lightness(p.text_primary) - lightness(d.text_primary)) >= 3.0);
    }
}

TEST_CASE("Unchecked checkboxes read as controls (3:1)", "[theme]") {
    for (const Theme t : {Theme::Dark, Theme::Light}) {
        const Palette& p = palette(t);
        INFO((t == Theme::Dark ? "dark" : "light"));
        CHECK(contrast_ratio(p.control_border, p.surface_raised) >= 3.0F); // the types popup
        CHECK(contrast_ratio(p.control_border, p.surface) >= 3.0F);
        CHECK(contrast_ratio(p.control_border, p.background) >= 3.0F);
    }
}

TEST_CASE("Phase 5 match highlight and filter chip stay AA everywhere they are drawn", "[theme]") {
    const auto over = [](const Color& base, const Color& overlay) {
        const float a = overlay.a;
        return Color{(base.r * (1.0F - a)) + (overlay.r * a),
                     (base.g * (1.0F - a)) + (overlay.g * a),
                     (base.b * (1.0F - a)) + (overlay.b * a), 1.0F};
    };
    for (const Theme t : {Theme::Dark, Theme::Light}) {
        const Palette& p = palette(t);
        const Palette d = dimmed(p, t);
        INFO((t == Theme::Dark ? "dark" : "light"));
        // Matched characters on the list surface, its stripes, hover and both selection fills
        // (the selection fill already uses the accent: design review Phase 4 notes).
        for (const Palette* pal : {&p, &d}) {
            CHECK(contrast_ratio(pal->match, pal->surface) >= 4.5F);
            for (const Color& o :
                 {pal->row_alt, pal->row_hover, pal->selection, pal->selection_inactive}) {
                CHECK(contrast_ratio(pal->match, over(pal->surface, o)) >= 4.5F);
            }
        }
        // The match reads differently from plain names (it is not just primary text).
        CHECK(contrast_ratio(p.match, p.text_primary) >= 1.3F);
        // The count chip on the chrome background (active and dimmed panes).
        CHECK(contrast_ratio(p.chip_text, over(p.background, p.chip)) >= 4.5F);
        CHECK(contrast_ratio(d.chip_text, over(d.background, d.chip)) >= 4.5F);
        CHECK(contrast_ratio(p.chip_text, over(p.surface, p.chip)) >= 4.5F);
    }
}

TEST_CASE("Phase 9B custom ThemeScheme resolution, radius tokens and spacing scale", "[theme]") {
    navigator::appearance::ThemeScheme nord;
    nord.id = "nord";
    nord.name = "Nord";
    nord.base = Theme::Dark;
    nord.colors.background = navigator::appearance::Rgba8{0x2E, 0x34, 0x40, 0xFF};
    nord.colors.accent = navigator::appearance::Rgba8{0x88, 0xC0, 0xD0, 0xFF};

    const Palette p = palette_from_scheme(nord);
    const Palette& base = palette(Theme::Dark);
    CHECK_THAT(p.background.r, WithinAbs(0x2E / 255.0F, 0.002));
    CHECK_THAT(p.accent.g, WithinAbs(0xC0 / 255.0F, 0.002));
    // Derived accent tokens update automatically when accent is overridden.
    CHECK_THAT(p.selection_marker.g, WithinAbs(p.accent.g, 0.001));
    CHECK_THAT(p.match.g, WithinAbs(p.accent.g, 0.001));
    // Omitted fields fall back to base palette.
    CHECK_THAT(p.text_primary.r, WithinAbs(base.text_primary.r, 0.001));

    // Corner radius tokens: 0 = sharp, default = 6 dp, 12 = doubled.
    const RadiusTokens sharp = radius_tokens(0);
    CHECK(sharp.sm == 0.0F);
    CHECK(sharp.md == 0.0F);
    CHECK(sharp.lg == 0.0F);
    const RadiusTokens def = radius_tokens(6);
    CHECK_THAT(def.sm, WithinAbs(radius::sm, 0.01));
    CHECK_THAT(def.md, WithinAbs(radius::md, 0.01));
    CHECK_THAT(def.lg, WithinAbs(radius::lg, 0.01));

    // Density + spacing scale.
    const DensityMetrics c100 = density_metrics(Density::Compact, 100);
    const DensityMetrics c125 = density_metrics(Density::Compact, 125);
    CHECK_THAT(c125.row_height, WithinAbs(c100.row_height * 1.25F, 0.01));
}

TEST_CASE("Every built-in theme and dimmed variant meets WCAG AA text contrast", "[theme]") {
    for (const std::string_view id : kBuiltinIds) {
        const Palette& p = builtin_palette(id);
        const Theme base = builtin_theme_base(id);
        const Palette d = dimmed(p, base);
        INFO("theme_id=" << id);
        for (const Palette* pal : {&p, &d}) {
            for (const Color& bg : {pal->background, pal->background_alt, pal->surface,
                                    pal->surface_raised, pal->card_bg, pal->toolbar_bg}) {
                CHECK(contrast_ratio(pal->text_primary, bg) >= 4.5F);
                CHECK(contrast_ratio(pal->text_secondary, bg) >= 4.5F);
                CHECK(contrast_ratio(pal->text_muted, bg) >= 4.5F);
            }
            CHECK(contrast_ratio(pal->on_accent, pal->accent) >= 4.5F);
        }
        // Dimmed surfaces remain a visible lightness step from the active pane.
        const auto lightness = [](const Color& c) {
            const double y = relative_luminance(c);
            return y > 0.008856 ? (116.0 * std::cbrt(y)) - 16.0 : 903.3 * y;
        };
        CHECK(std::abs(lightness(p.surface) - lightness(d.surface)) >= 2.5);
    }
}

TEST_CASE("builtin_palette resolves all v0.2 theme ids", "[theme]") {
    CHECK(&builtin_palette(navigator::appearance::kBuiltinDarkId) == &palette(Theme::Dark));
    CHECK(&builtin_palette(navigator::appearance::kBuiltinLightId) == &palette(Theme::Light));
    CHECK(builtin_theme_base(navigator::appearance::kBuiltinLightId) == Theme::Light);
    CHECK(builtin_theme_base(navigator::appearance::kBuiltinNordId) == Theme::Dark);
    CHECK(relative_luminance(builtin_palette(navigator::appearance::kBuiltinBlackId).background) <
          0.02F);
}

TEST_CASE("apply_accent and resolve_appearance_palette honour overrides", "[theme]") {
    navigator::appearance::AppearanceSettings s;
    s.theme_id = std::string(navigator::appearance::kBuiltinNordId);
    s.accent_override = navigator::appearance::Rgba8{0x00, 0xC8, 0x80, 0xFF};
    const Palette p = resolve_appearance_palette(s);
    CHECK_THAT(p.accent.g, WithinAbs(200.0F / 255.0F, 0.01));
    CHECK_THAT(p.selection_marker.g, WithinAbs(p.accent.g, 0.001));
    CHECK(contrast_ratio(p.on_accent, p.accent) >= 4.5F);
    // Vivid mid-luminance magenta: on_accent must still pick a readable ink.
    const Palette magenta =
        apply_accent(builtin_palette(navigator::appearance::kBuiltinDarkId),
                     navigator::appearance::Rgba8{0xFF, 0x00, 0x80, 0xFF}, Theme::Dark);
    CHECK(contrast_ratio(magenta.on_accent, magenta.accent) >= 4.5F);

    const Palette tinted =
        apply_accent(builtin_palette(navigator::appearance::kBuiltinDarkId),
                     navigator::appearance::Rgba8{0x00, 0xC8, 0x80, 0xFF}, Theme::Dark);
    CHECK_THAT(tinted.accent.g, WithinAbs(200.0F / 255.0F, 0.01));
}

TEST_CASE("Backdrop styles stay opaque and Solid is flat", "[theme]") {
    const Palette& p = palette(Theme::Dark);
    const auto solid = render_backdrop(p, 32, 20, navigator::appearance::BackdropStyle::Solid);
    REQUIRE(solid.size() == std::size_t{32} * 20U * 4U);
    const auto expect_r = static_cast<int>(std::lround(p.background.r * 255.0F));
    for (std::size_t i = 0; i < solid.size(); i += 4) {
        CHECK(solid[i + 3] == 255);
        CHECK(std::abs(static_cast<int>(solid[i]) - expect_r) <= 2);
    }
    const auto glass = render_backdrop(p, 32, 20, navigator::appearance::BackdropStyle::GlassWash);
    CHECK(glass.size() == solid.size());
    CHECK(glass[3] == 255);
}

TEST_CASE("LineIcon names are stable stems for icon packs", "[theme]") {
    CHECK(line_icon_name(LineIcon::Cut) == "cut");
    CHECK(line_icon_name(LineIcon::NewFolder) == "new-folder");
    CHECK(line_icon_name(LineIcon::ViewColumns) == "view-columns");
    IconPack pack;
    CHECK(pack.empty());
    pack.load_from_dir(navigator::Path{"/tmp/navigator-missing-icon-pack"});
    CHECK(pack.empty());
}

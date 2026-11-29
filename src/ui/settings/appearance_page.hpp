// src/ui/settings/appearance_page.hpp
//
// Phase 9B + v0.2.0 Settings "Appearance" page:
//   - Theme cards (Dark, Light, OLED Black, Nord, Catppuccin Mocha, Warm Slate + custom schemes);
//   - Accent picker + follow-system-accent;
//   - Backdrop style (Solid / Soft Tint / Glass Wash);
//   - Icon pack name field (empty = built-in);
//   - Command Bar / Address-bar-commands toggles;
//   - Density, font/spacing/corner steppers, animations & alternating rows;
//   - Speed Test section (embedded SpeedTestView);
//   - Reset to defaults.
// Thread-safety: UI thread only.
#pragma once

#include <optional>
#include <vector>

#include <navigator/appearance.hpp>
#include <navigator/types.hpp>

#include "settings/speed_test_view.hpp"
#include "shell/painter.hpp"
#include "theme/theme.hpp"
#include "widgets/rect.hpp"
#include "widgets/ui_context.hpp"

namespace navigator::ui {

struct AppearancePageFrame {
    const Painter& painter;
    const Palette& palette;
    const PointerInput& pointer;
    appearance::AppearanceSettings& settings;
    const std::vector<appearance::ThemeScheme>& custom_themes;
    std::vector<Intent>& intents;
    RectF body;
    Path speed_test_dir;                 // directory used by the Speed Test section
    SpeedTestView* speed_test = nullptr; // optional; when null the section is omitted
    std::optional<appearance::Rgba8> detected_system_accent; // pre-probed by integrator
};

// Draws the Appearance settings page. Mutates `settings` / emits intents; returns true if
// `settings` changed (caller applies live and persists).
bool draw_appearance_page(const AppearancePageFrame& f);

// Back-compat wrapper used by current app.cpp (Wave 3 will migrate to AppearancePageFrame).
bool draw_appearance_page(const Painter& p, const Palette& pal, const RectF& body,
                          const PointerInput& pointer, appearance::AppearanceSettings& settings,
                          const std::vector<appearance::ThemeScheme>& custom_themes);

} // namespace navigator::ui

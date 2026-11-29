# Cursor Wave 1 — Visual Theme Integration Notes

Branch: `feat/cursor-visual-theme`  
Owner: Cursor (Wave 1 Agent 3)  
Consumers: Wave 3 / Antigravity final integrator (`integrate/v0.2-release`)

This PR **does not** edit `src/ui/shell/app.cpp`, `src/app/main.cpp`, or root/UI CMake lists.
Wire the pieces below during Wave 3.

---

## What landed

| Area | Files |
|------|-------|
| Built-in themes | `src/ui/theme/theme.hpp`, `theme.cpp` — Dark/Light refined; **OLED Black** (`oled_black`), **Nord** (`nord`), **Catppuccin Mocha** (`catppuccin_mocha`), **Warm Slate** (`warm_slate`). Helpers: `builtin_palette`, `builtin_theme_base`, `apply_accent`, `detect_desktop_accent`, `resolve_appearance_palette`. |
| Backdrop | `src/ui/shell/background.*` — `appearance::BackdropStyle` (`Solid` / `SoftTint` / `GlassWash`) on `render_backdrop` / `make_backdrop_texture`. |
| Painter Soft-Glass | `src/ui/shell/painter.*` — `draw_card`, `draw_card_shadow`, `draw_glass_highlight`. |
| Icons | `src/ui/widgets/icons.*` — Lucide-inspired `LineIcon` set, dual-tone folder/file glyphs, `IconPack` loading from `~/.config/navigator/themes/<name>/icons/` (`<stem>.png` via libpng; `.svg` noted, vector fallback). |
| Command Bar | `src/ui/toolbar/command_bar_view.*` — collapsible strip; enqueues `CommandId` only. |
| Appearance + Speed Test | `src/ui/settings/appearance_page.*`, `speed_test_view.*` — theme cards, accent, backdrop, icon pack, command-bar / address-bar-commands toggles; non-blocking listing + small-file copy worker. |
| Slots | `src/ui/cmake/sources_theme.cmake`, `src/ui/i18n/strings_theme.inc`, `tests/ui/theme_test.cpp`, `tests/ui/cmake/tests_theme.cmake`. |

---

## 1. Resolve palettes from `AppearanceSettings`

Replace `App::Impl::resolve_palette` so built-ins use `ui::builtin_palette(theme_id)` and apply accent:

```cpp
#include "theme/theme.hpp"

ui::Palette App::Impl::resolve_palette(const std::string& theme_id, Theme& out_base) const noexcept {
    out_base = ui::builtin_theme_base(theme_id);
    if (appearance::is_builtin_theme_id(theme_id)) {
        ui::Palette p = ui::builtin_palette(theme_id);
        if (appearance_settings.accent_override) {
            return ui::apply_accent(p, *appearance_settings.accent_override, out_base);
        }
        if (appearance_settings.follow_system_accent) {
            if (auto sys = ui::detect_desktop_accent()) {
                return ui::apply_accent(p, *sys, out_base);
            }
        }
        return p;
    }
    // …existing custom ThemeScheme path via ui::palette_from_scheme…
}

// Or one-liner when customs are available:
// return ui::resolve_appearance_palette(appearance_settings, custom_themes);
```

Handle new `CommandId::SetThemeOledBlack` / `Nord` / `Catppuccin` / `WarmSlate` by setting `appearance_settings.theme_id` to the matching `appearance::kBuiltin*Id` and calling `apply_appearance_settings()`.

---

## 2. Backdrop style

When rebuilding the window backdrop texture, pass the setting:

```cpp
make_backdrop_texture(sdl_renderer, palette, pixel_w, pixel_h, appearance_settings.backdrop);
```

Rebuild when `theme_id`, accent, **or** `backdrop` changes. Intent `SetBackdropStyle` sets `appearance_settings.backdrop = static_cast<BackdropStyle>(intent.index)`.

---

## 3. CommandBarView

```cpp
#include "toolbar/command_bar_view.hpp"

// Member: ui::CommandBarView command_bar_;
// Member: ui::IconPack icon_pack_;  // reload when icon_pack setting changes

// Layout: reserve command_bar_.preferred_height(painter) below the title/tab chrome when
// appearance_settings.show_command_bar is true (ToggleCommandBar / SetShowCommandBar).

ui::CommandBarFrame cbf{
    .painter = painter,
    .palette = active_palette,
    .pointer = pointer,
    .queue = queue,
    .intents = intents,
    .bounds = command_bar_rect, // full width strip
    .visible = appearance_settings.show_command_bar,
    .enabled = !modal_overlay,
    .icon_pack = icon_pack_.empty() ? nullptr : &icon_pack_,
};
command_bar_.draw(cbf);
```

Buttons enqueue: `NewFolder`, `Cut`, `Copy`, `Paste`, `Rename`, `MoveToTrash`, `SortByName`, `ViewModeDetails`, `ToggleShelf`, `OpenOrganizer`. Optionally open Sort/View menus instead of the default sort/view commands.

Load icon packs:

```cpp
const Path icons = appearance::theme_icons_dir(config_root, appearance_settings.icon_pack);
icon_pack_.load_from_dir(icons); // empty pack name → clear()
```

---

## 4. Appearance page + Speed Test

Migrate the settings draw site from the legacy overload to `AppearancePageFrame`:

```cpp
#include "settings/appearance_page.hpp"
#include "settings/speed_test_view.hpp"

// Member: ui::SpeedTestView speed_test_;

std::vector<ui::Intent> appearance_intents;
ui::AppearancePageFrame apf{
    .painter = painter,
    .palette = pal,
    .pointer = pointer,
    .settings = appearance_settings,
    .custom_themes = custom_themes,
    .intents = appearance_intents,
    .body = settings_body,
    .speed_test_dir = workspace->active_model().current_dir(),
    .speed_test = &speed_test_,
    .detected_system_accent = ui::detect_desktop_accent(),
};
if (ui::draw_appearance_page(apf)) {
    apply_appearance_settings();
    persist_appearance();
}
// Drain appearance_intents: SetThemeId, SetAccentColor, SetFollowSystemAccent,
// SetBackdropStyle, SetIconPack, SetShowCommandBar, SetAddressBarCommands,
// SpeedTestStart / Cancel / Close.
```

Speed Test intents:

| Intent | Action |
|--------|--------|
| `SpeedTestStart` | `speed_test_.start(intent.path)` (fallback: active folder) |
| `SpeedTestCancel` | `speed_test_.cancel()` |
| `SpeedTestClose` | hide overlay / `speed_test_.reset()` |

Call `speed_test_.poll()` each frame while the settings page (or dedicated Speed Test view from `CommandId::OpenSpeedTest`) is visible so progress updates without blocking.

---

## 5. i18n

Theme/command-bar/speed-test strings live in `src/ui/i18n/strings_theme.inc` (already `#include`d from `i18n.cpp`). No edits to `i18n.cpp` required.

---

## 6. Verification already done on this branch

- `bash scripts/check-format.sh`
- `cmake --preset dev && cmake --build --preset dev && ctest --preset dev`
- `clang-18` configure/build + `bash scripts/run-tidy.sh build/clang`
- `SDL_VIDEODRIVER=x11 xvfb-run -a ./build/dev/src/app/navigator --frames 120`

(Run the same gates after Wave 3 wiring.)

---

## Deferred to Wave 3

- Actual `app.cpp` layout reservation for the Command Bar and theme command handlers.
- Opening Sort/View **menus** from the Command Bar (currently enqueues default sort/view commands).
- SVG icon-pack rasterization (PNG works; SVG paths are discovered but draw with vectors).
- Surfacing Speed Test as a standalone tools page beyond the Appearance section.

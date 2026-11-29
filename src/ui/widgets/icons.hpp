// src/ui/widgets/icons.hpp
//
// Small glyphs drawn with renderer primitives (no icon theme yet): entry glyphs for the Name
// column (folder, file with a type badge, link badge), toolbar glyphs (chevrons, up arrow, theme
// switch) and notice glyphs. All sizes are in physical pixels; callers pass painter.px(...).
// Thread-safety: UI thread only.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <navigator/fs.hpp>
#include <navigator/types.hpp>
#include <navigator/ui.hpp>

#include "render/renderer.hpp"
#include "theme/theme.hpp"

namespace navigator::ui {

enum class Direction : std::uint8_t { Left, Right, Up, Down };

// Entry glyph in a `size` x `size` box with its top-left at (x, y). `dim` < 1 fades it
// (unreadable folders, hidden entries).
void draw_entry_glyph(Renderer& r, const Palette& pal, const fs::DirEntry& entry, float x, float y,
                      float size, float dim, float scale);

// Open chevron centred at (cx, cy); `size` is the arm length.
void draw_chevron(Renderer& r, float cx, float cy, float size, Direction dir, float thickness,
                  const Color& color);

// Half-moon/sun theme glyph of radius `radius`: shows the theme a click switches to.
void draw_theme_glyph(Renderer& r, float cx, float cy, float radius, Theme current,
                      const Color& color, const Color& background);

// Filled circle with an exclamation mark.
void draw_alert_glyph(Renderer& r, float cx, float cy, float radius, const Color& color,
                      const Color& mark, float scale);

// Phase 3 glyphs.
// Folder glyph alone (tab labels, Search Tabs rows) in a `size` box at (x, y).
void draw_folder_glyph(Renderer& r, const Palette& pal, float x, float y, float size, float dim);
// "+" of half-width `size`.
void draw_plus(Renderer& r, float cx, float cy, float size, float thickness, const Color& color);
// Magnifier of radius `radius` (lens) with a handle; `background` paints the lens hole.
void draw_search_glyph(Renderer& r, float cx, float cy, float radius, float thickness,
                       const Color& color, const Color& background);
// Split-layout glyph (a frame with one vertical and one half horizontal divider), `size` box.
void draw_layout_glyph(Renderer& r, float x, float y, float size, float thickness,
                       const Color& color);

// Phase 4: monochrome line icons (sidebar rows, address bar buttons, GoTo rows), drawn on a
// 16-unit grid in a `size` x `size` box at (x, y) with strokes of `t` px. `background` paints
// cut-outs (lock body over its shackle); `filled` draws the solid variant (Star: bookmarked).
enum class LineIcon : std::uint8_t {
    Folder,
    Clock,
    Home,
    Desktop,
    Documents,
    Downloads,
    Music,
    Pictures,
    Videos,
    Drive,
    Removable,
    Network,
    Star,
    Lock,
    Sidebar,
    Unplugged, // offline volume (bookmark / recent badge)
    // Phase 5.
    Funnel,  // types popup button
    Flatten, // flatten (search.flatten) toggle
    Stop,    // stop a running search
    // Phase 7.
    Trash, // sidebar Trash row
    // Phase 12 (v0.2.0): Fluent menus, Command Bar, and feature views.
    Cut,
    Copy,
    Paste,
    Rename,
    Duplicate,
    NewFolder,
    NewFile,
    Symlink,
    Properties,
    Terminal,
    Refresh,
    SelectAll,
    Eye,
    ViewGrid,
    ViewList,
    ViewDetails,
    ViewTree,
    ViewColumns,
    Sort,
    Group,
    Tag,
    Shelf,
    Archive,
    Extract,
    DiskUsage,
    Organizer,
    RotateCw,
    RotateCcw,
    Wallpaper,
    Pin,
    Check,
    Search,
    Close,
    OpenExternal,
    Hash,
    Shield,
    Speed,
    Palette,
    Settings,
    Plus,
    ChevronRight,
    Unmount,
};

// Stable filename stem for a LineIcon (e.g. LineIcon::Cut -> "cut"), used by icon packs.
[[nodiscard]] std::string_view line_icon_name(LineIcon icon) noexcept;

// Custom icon pack loaded from ~/.config/navigator/themes/<name>/icons/.
// Discovers PNG (and notes SVG presence) by LineIcon stem name. Raster glyphs are decoded with
// libpng into RGBA8 pixel buffers; draw_line_icon uploads them lazily via Renderer.
class IconPack {
public:
    IconPack() = default;
    ~IconPack();

    IconPack(const IconPack&) = delete;
    IconPack& operator=(const IconPack&) = delete;
    IconPack(IconPack&&) noexcept;
    IconPack& operator=(IconPack&&) noexcept;

    // Scans `dir` for `<stem>.png` / `<stem>.svg`. Missing directory clears the pack.
    void load_from_dir(const Path& dir);
    void clear() noexcept;

    [[nodiscard]] bool empty() const noexcept { return entries_.empty(); }
    [[nodiscard]] const Path& root() const noexcept { return root_; }
    [[nodiscard]] bool has(LineIcon icon) const noexcept;
    [[nodiscard]] std::optional<Path> path_for(LineIcon icon) const;

    // Draws a pack glyph when a PNG was loaded; returns false to fall back to vectors.
    bool try_draw(Renderer& r, LineIcon icon, float x, float y, float size, float alpha) const;

private:
    struct Entry {
        Path path;
        bool is_png = false;
        int width = 0;
        int height = 0;
        std::vector<std::uint8_t> rgba; // empty until decode
        mutable SDL_Texture* texture = nullptr;
    };

    void destroy_textures() noexcept;
    bool ensure_texture(Renderer& r, Entry& e) const;

    Path root_;
    std::unordered_map<std::uint8_t, Entry> entries_;
};

void draw_line_icon(Renderer& r, LineIcon icon, float x, float y, float size, float t,
                    const Color& color, const Color& background, bool filled = false,
                    const IconPack* pack = nullptr);

// A cross ("x") of half-width `size`.
void draw_cross(Renderer& r, float cx, float cy, float size, float thickness, const Color& color);

} // namespace navigator::ui

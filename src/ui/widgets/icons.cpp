// src/ui/widgets/icons.cpp — see icons.hpp. Geometry is designed on a 16-unit grid.
#include "widgets/icons.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <initializer_list>
#include <utility>
#include <vector>

#include <png.h>

#include "browser/format.hpp"

namespace navigator::ui {
namespace {

namespace fs_std = std::filesystem;

Color faded(const Color& c, float dim) { return c.with_alpha(c.a * dim); }

Color tint_color(const Palette& pal, FileTint tint) {
    switch (tint) {
    case FileTint::Image: return pal.tint_image;
    case FileTint::Audio: return pal.tint_audio;
    case FileTint::Video: return pal.tint_video;
    case FileTint::Archive: return pal.tint_archive;
    case FileTint::Code: return pal.tint_code;
    case FileTint::Document: return pal.tint_document;
    case FileTint::Pdf: return pal.tint_pdf;
    case FileTint::Sheet: return pal.tint_sheet;
    case FileTint::Slides: return pal.tint_slides;
    case FileTint::Program: return pal.tint_program;
    case FileTint::None: break;
    }
    return pal.icon_page_border;
}

struct Grid {
    float x;
    float y;
    float u; // px per unit

    [[nodiscard]] RectF rect(float gx, float gy, float gw, float gh) const {
        return RectF{x + (gx * u), y + (gy * u), gw * u, gh * u};
    }
    [[nodiscard]] float px(float g) const { return g * u; }
    [[nodiscard]] float at_x(float g) const { return x + (g * u); }
    [[nodiscard]] float at_y(float g) const { return y + (g * u); }
};

void draw_folder(Renderer& r, const Palette& pal, const Grid& g, float dim) {
    const Color back = faded(pal.icon_folder_back, dim);
    const Color front = faded(pal.icon_folder_front, dim);
    // Dual-tone Lucide-inspired folder: darker tab/back plate, lighter front face, soft lip.
    r.fill_rounded_rect(g.rect(1.0F, 2.0F, 6.5F, 3.5F), g.px(1.2F), back);
    r.fill_rounded_rect(g.rect(1.0F, 3.5F, 14.0F, 10.5F), g.px(1.8F), back);
    r.fill_rounded_rect(g.rect(1.0F, 5.5F, 14.0F, 8.5F), g.px(1.8F), front);
    const Color lip = faded(mix(front, rgb(0xFFFFFF), 0.22F), dim * 0.55F);
    r.fill_rect(g.rect(1.4F, 5.5F, 13.2F, 1.1F), lip);
}

void draw_file(Renderer& r, const Palette& pal, const Grid& g, FileTint tint, float dim,
               float scale) {
    const float hair = std::max(1.0F, std::round(scale));
    const RectF page = snap(g.rect(3.0F, 1.0F, 10.0F, 14.0F));
    const float rad = g.px(1.8F);
    // Dual-tone page: fill + folded corner cue.
    r.fill_rounded_rect(page, rad, faded(pal.icon_page, dim));
    const RectF fold = snap(g.rect(9.2F, 1.0F, 3.8F, 3.8F));
    r.fill_rounded_rect(fold, g.px(0.6F),
                        faded(mix(pal.icon_page, pal.icon_page_border, 0.35F), dim));
    const Color line = faded(pal.icon_page_border, 0.9F * dim);
    const float lx0 = page.x + g.px(2.2F);
    const float lx1 = page.right() - g.px(2.2F);
    const float t = hair;
    const auto text_line = [&](float gy, float frac) {
        const float yy = std::round(g.at_y(gy)) + (0.5F * t);
        r.stroke_line(lx0, yy, lx0 + ((lx1 - lx0) * frac), yy, t, line);
    };
    if (tint == FileTint::None) {
        text_line(5.2F, 1.0F);
        text_line(7.6F, 1.0F);
        text_line(10.0F, 0.6F);
    } else {
        text_line(5.0F, 1.0F);
        text_line(7.2F, 0.65F);
        // The lower part of the page carries the type colour.
        const RectF band = snap(RectF{page.x, std::round(g.at_y(9.5F)), page.w,
                                      page.bottom() - std::round(g.at_y(9.5F))});
        r.fill_rounded_rect(band, rad, faded(tint_color(pal, tint), dim));
        r.fill_rect(RectF{band.x, band.y, band.w, std::min(rad, band.h * 0.5F)},
                    faded(tint_color(pal, tint), dim));
    }
    r.stroke_rounded_rect(page, rad, hair, faded(pal.icon_page_border, dim));
}

bool decode_png_file(const Path& path, int& width, int& height, std::vector<std::uint8_t>& rgba) {
    FILE* fp = std::fopen(path.c_str(), "rb");
    if (fp == nullptr) {
        return false;
    }
    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    if (png == nullptr) {
        std::fclose(fp);
        return false;
    }
    png_infop info = png_create_info_struct(png);
    if (info == nullptr) {
        png_destroy_read_struct(&png, nullptr, nullptr);
        std::fclose(fp);
        return false;
    }
    if (setjmp(png_jmpbuf(png)) != 0) {
        png_destroy_read_struct(&png, &info, nullptr);
        std::fclose(fp);
        return false;
    }
    png_init_io(png, fp);
    png_read_info(png, info);
    width = static_cast<int>(png_get_image_width(png, info));
    height = static_cast<int>(png_get_image_height(png, info));
    const png_byte color_type = png_get_color_type(png, info);
    const png_byte bit_depth = png_get_bit_depth(png, info);
    if (bit_depth == 16) {
        png_set_strip_16(png);
    }
    if (color_type == PNG_COLOR_TYPE_PALETTE) {
        png_set_palette_to_rgb(png);
    }
    if (color_type == PNG_COLOR_TYPE_GRAY && bit_depth < 8) {
        png_set_expand_gray_1_2_4_to_8(png);
    }
    if (png_get_valid(png, info, PNG_INFO_tRNS) != 0) {
        png_set_tRNS_to_alpha(png);
    }
    if (color_type == PNG_COLOR_TYPE_RGB || color_type == PNG_COLOR_TYPE_GRAY ||
        color_type == PNG_COLOR_TYPE_PALETTE) {
        png_set_filler(png, 0xFF, PNG_FILLER_AFTER);
    }
    if (color_type == PNG_COLOR_TYPE_GRAY || color_type == PNG_COLOR_TYPE_GRAY_ALPHA) {
        png_set_gray_to_rgb(png);
    }
    png_read_update_info(png, info);
    if (width <= 0 || height <= 0 || width > 512 || height > 512) {
        png_destroy_read_struct(&png, &info, nullptr);
        std::fclose(fp);
        return false;
    }
    rgba.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4U, 0);
    std::vector<png_bytep> rows(static_cast<std::size_t>(height));
    for (int y = 0; y < height; ++y) {
        rows[static_cast<std::size_t>(y)] =
            rgba.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) * 4U);
    }
    png_read_image(png, rows.data());
    png_destroy_read_struct(&png, &info, nullptr);
    std::fclose(fp);
    return true;
}

void draw_link_badge(Renderer& r, const Palette& pal, const Grid& g, bool broken, float dim,
                     float scale) {
    const float cx = g.at_x(4.5F);
    const float cy = g.at_y(11.5F);
    const float rad = g.px(4.5F);
    const float hair = std::max(1.0F, std::round(scale));
    r.fill_circle(cx, cy, rad + hair, faded(pal.surface, dim)); // separation ring
    r.fill_circle(cx, cy, rad, faded(pal.surface_raised, dim));
    const Color ink = faded(broken ? pal.danger : pal.text_secondary, dim);
    r.stroke_rounded_rect(RectF{cx - rad, cy - rad, 2.0F * rad, 2.0F * rad}, rad, hair,
                          faded(broken ? pal.danger : pal.icon_page_border, dim));
    // Arrow pointing up-right.
    const float a = g.px(1.7F);
    const float t = std::max(1.0F, scale * 1.2F);
    r.stroke_line(cx - a, cy + a, cx + a, cy - a, t, ink);
    r.stroke_line(cx + a, cy - a, cx - (0.1F * a), cy - a, t, ink);
    r.stroke_line(cx + a, cy - a, cx + a, cy + (0.1F * a), t, ink);
}

} // namespace

void draw_entry_glyph(Renderer& r, const Palette& pal, const fs::DirEntry& entry, float x, float y,
                      float size, float dim, float scale) {
    const Grid g{x, y, size / 16.0F};
    const bool link = entry.kind == fs::EntryKind::Symlink;
    if (fs::is_directory_like(entry)) {
        draw_folder(r, pal, g, entry.readable || link ? dim : dim * 0.5F);
    } else {
        draw_file(r, pal, g, file_tint(entry), dim, scale);
    }
    if (link) {
        draw_link_badge(r, pal, g, entry.dangling, dim, scale);
    }
}

void draw_chevron(Renderer& r, float cx, float cy, float size, Direction dir, float thickness,
                  const Color& color) {
    const float h = 0.5F * size;
    switch (dir) {
    case Direction::Left:
        r.stroke_line(cx + (0.5F * h), cy - h, cx - (0.5F * h), cy, thickness, color);
        r.stroke_line(cx - (0.5F * h), cy, cx + (0.5F * h), cy + h, thickness, color);
        break;
    case Direction::Right:
        r.stroke_line(cx - (0.5F * h), cy - h, cx + (0.5F * h), cy, thickness, color);
        r.stroke_line(cx + (0.5F * h), cy, cx - (0.5F * h), cy + h, thickness, color);
        break;
    case Direction::Up:
        r.stroke_line(cx - h, cy + (0.5F * h), cx, cy - (0.5F * h), thickness, color);
        r.stroke_line(cx, cy - (0.5F * h), cx + h, cy + (0.5F * h), thickness, color);
        break;
    case Direction::Down:
        r.stroke_line(cx - h, cy - (0.5F * h), cx, cy + (0.5F * h), thickness, color);
        r.stroke_line(cx, cy + (0.5F * h), cx + h, cy - (0.5F * h), thickness, color);
        break;
    }
}

void draw_theme_glyph(Renderer& r, float cx, float cy, float radius, Theme current,
                      const Color& color, const Color& background) {
    if (current == Theme::Dark) {
        // Sun: disc + eight short rays.
        r.fill_circle(cx, cy, radius * 0.48F, color);
        const float t = std::max(1.0F, radius * 0.16F);
        for (int i = 0; i < 8; ++i) {
            const float a = static_cast<float>(i) * 0.785398F;
            const float c = std::cos(a);
            const float s = std::sin(a);
            r.stroke_line(cx + (c * radius * 0.75F), cy + (s * radius * 0.75F),
                          cx + (c * radius * 1.0F), cy + (s * radius * 1.0F), t, color);
        }
    } else {
        // Moon: disc with a background-coloured disc biting into it.
        r.fill_circle(cx, cy, radius * 0.85F, color);
        r.fill_circle(cx + (radius * 0.42F), cy - (radius * 0.32F), radius * 0.68F, background);
    }
}

void draw_alert_glyph(Renderer& r, float cx, float cy, float radius, const Color& color,
                      const Color& mark, float scale) {
    r.fill_circle(cx, cy, radius, color);
    const float t = std::max(1.5F, 1.6F * scale);
    r.stroke_line(cx, cy - (radius * 0.48F), cx, cy + (radius * 0.08F), t, mark);
    r.fill_circle(cx, cy + (radius * 0.45F), 0.5F * t + 0.25F, mark);
}

void draw_cross(Renderer& r, float cx, float cy, float size, float thickness, const Color& color) {
    r.stroke_line(cx - size, cy - size, cx + size, cy + size, thickness, color);
    r.stroke_line(cx - size, cy + size, cx + size, cy - size, thickness, color);
}

void draw_folder_glyph(Renderer& r, const Palette& pal, float x, float y, float size, float dim) {
    draw_folder(r, pal, Grid{x, y, size / 16.0F}, dim);
}

void draw_plus(Renderer& r, float cx, float cy, float size, float thickness, const Color& color) {
    r.stroke_line(cx - size, cy, cx + size, cy, thickness, color);
    r.stroke_line(cx, cy - size, cx, cy + size, thickness, color);
}

void draw_search_glyph(Renderer& r, float cx, float cy, float radius, float thickness,
                       const Color& color, const Color& background) {
    const float lx = cx - (0.18F * radius);
    const float ly = cy - (0.18F * radius);
    r.fill_circle(lx, ly, radius, color);
    r.fill_circle(lx, ly, std::max(radius - thickness, 0.5F), background);
    const float d = radius * 0.7071F;
    r.stroke_line(lx + d, ly + d, lx + (1.75F * d), ly + (1.75F * d), thickness, color);
}

void draw_layout_glyph(Renderer& r, float x, float y, float size, float thickness,
                       const Color& color) {
    const RectF box =
        snap(RectF{x + (0.06F * size), y + (0.14F * size), 0.88F * size, 0.72F * size});
    r.stroke_rounded_rect(box, 0.14F * size, thickness, color);
    const float mx = std::round(box.x + (0.45F * box.w));
    r.fill_rect(RectF{mx, box.y, thickness, box.h}, color);
    const float my = std::round(box.y + (0.5F * box.h));
    r.fill_rect(RectF{mx, my, box.right() - mx, thickness}, color);
}

std::string_view line_icon_name(LineIcon icon) noexcept {
    switch (icon) {
    case LineIcon::Folder: return "folder";
    case LineIcon::Clock: return "clock";
    case LineIcon::Home: return "home";
    case LineIcon::Desktop: return "desktop";
    case LineIcon::Documents: return "documents";
    case LineIcon::Downloads: return "downloads";
    case LineIcon::Music: return "music";
    case LineIcon::Pictures: return "pictures";
    case LineIcon::Videos: return "videos";
    case LineIcon::Drive: return "drive";
    case LineIcon::Removable: return "removable";
    case LineIcon::Network: return "network";
    case LineIcon::Star: return "star";
    case LineIcon::Lock: return "lock";
    case LineIcon::Sidebar: return "sidebar";
    case LineIcon::Unplugged: return "unplugged";
    case LineIcon::Funnel: return "funnel";
    case LineIcon::Flatten: return "flatten";
    case LineIcon::Stop: return "stop";
    case LineIcon::Trash: return "trash";
    case LineIcon::Cut: return "cut";
    case LineIcon::Copy: return "copy";
    case LineIcon::Paste: return "paste";
    case LineIcon::Rename: return "rename";
    case LineIcon::Duplicate: return "duplicate";
    case LineIcon::NewFolder: return "new-folder";
    case LineIcon::NewFile: return "new-file";
    case LineIcon::Symlink: return "symlink";
    case LineIcon::Properties: return "properties";
    case LineIcon::Terminal: return "terminal";
    case LineIcon::Refresh: return "refresh";
    case LineIcon::SelectAll: return "select-all";
    case LineIcon::Eye: return "eye";
    case LineIcon::ViewGrid: return "view-grid";
    case LineIcon::ViewList: return "view-list";
    case LineIcon::ViewDetails: return "view-details";
    case LineIcon::ViewTree: return "view-tree";
    case LineIcon::ViewColumns: return "view-columns";
    case LineIcon::Sort: return "sort";
    case LineIcon::Group: return "group";
    case LineIcon::Tag: return "tag";
    case LineIcon::Shelf: return "shelf";
    case LineIcon::Archive: return "archive";
    case LineIcon::Extract: return "extract";
    case LineIcon::DiskUsage: return "disk-usage";
    case LineIcon::Organizer: return "organizer";
    case LineIcon::RotateCw: return "rotate-cw";
    case LineIcon::RotateCcw: return "rotate-ccw";
    case LineIcon::Wallpaper: return "wallpaper";
    case LineIcon::Pin: return "pin";
    case LineIcon::Check: return "check";
    case LineIcon::Search: return "search";
    case LineIcon::Close: return "close";
    case LineIcon::OpenExternal: return "open-external";
    case LineIcon::Hash: return "hash";
    case LineIcon::Shield: return "shield";
    case LineIcon::Speed: return "speed";
    case LineIcon::Palette: return "palette";
    case LineIcon::Settings: return "settings";
    case LineIcon::Plus: return "plus";
    case LineIcon::ChevronRight: return "chevron-right";
    case LineIcon::Unmount: return "unmount";
    }
    return "folder";
}

IconPack::~IconPack() { destroy_textures(); }

IconPack::IconPack(IconPack&& other) noexcept
    : root_(std::move(other.root_)), entries_(std::move(other.entries_)) {
    other.entries_.clear();
}

IconPack& IconPack::operator=(IconPack&& other) noexcept {
    if (this != &other) {
        destroy_textures();
        root_ = std::move(other.root_);
        entries_ = std::move(other.entries_);
        other.entries_.clear();
    }
    return *this;
}

void IconPack::destroy_textures() noexcept {
    for (auto& [_, e] : entries_) {
        if (e.texture != nullptr) {
            Renderer::destroy_texture(e.texture);
            e.texture = nullptr;
        }
    }
}

void IconPack::clear() noexcept {
    destroy_textures();
    entries_.clear();
    root_.clear();
}

void IconPack::load_from_dir(const Path& dir) {
    clear();
    root_ = dir;
    std::error_code ec;
    if (!fs_std::is_directory(dir.native(), ec)) {
        return;
    }
    constexpr LineIcon kAll[] = {
        LineIcon::Folder,       LineIcon::Clock,        LineIcon::Home,      LineIcon::Desktop,
        LineIcon::Documents,    LineIcon::Downloads,    LineIcon::Music,     LineIcon::Pictures,
        LineIcon::Videos,       LineIcon::Drive,        LineIcon::Removable, LineIcon::Network,
        LineIcon::Star,         LineIcon::Lock,         LineIcon::Sidebar,   LineIcon::Unplugged,
        LineIcon::Funnel,       LineIcon::Flatten,      LineIcon::Stop,      LineIcon::Trash,
        LineIcon::Cut,          LineIcon::Copy,         LineIcon::Paste,     LineIcon::Rename,
        LineIcon::Duplicate,    LineIcon::NewFolder,    LineIcon::NewFile,   LineIcon::Symlink,
        LineIcon::Properties,   LineIcon::Terminal,     LineIcon::Refresh,   LineIcon::SelectAll,
        LineIcon::Eye,          LineIcon::ViewGrid,     LineIcon::ViewList,  LineIcon::ViewDetails,
        LineIcon::ViewTree,     LineIcon::ViewColumns,  LineIcon::Sort,      LineIcon::Group,
        LineIcon::Tag,          LineIcon::Shelf,        LineIcon::Archive,   LineIcon::Extract,
        LineIcon::DiskUsage,    LineIcon::Organizer,    LineIcon::RotateCw,  LineIcon::RotateCcw,
        LineIcon::Wallpaper,    LineIcon::Pin,          LineIcon::Check,     LineIcon::Search,
        LineIcon::Close,        LineIcon::OpenExternal, LineIcon::Hash,      LineIcon::Shield,
        LineIcon::Speed,        LineIcon::Palette,      LineIcon::Settings,  LineIcon::Plus,
        LineIcon::ChevronRight, LineIcon::Unmount,
    };
    for (const LineIcon icon : kAll) {
        const std::string_view stem = line_icon_name(icon);
        const Path png = dir / (std::string(stem) + ".png");
        const Path svg = dir / (std::string(stem) + ".svg");
        Entry e;
        if (fs_std::is_regular_file(png.native(), ec)) {
            e.path = png;
            e.is_png = true;
            entries_.emplace(static_cast<std::uint8_t>(icon), std::move(e));
        } else if (fs_std::is_regular_file(svg.native(), ec)) {
            // SVG noted for Wave 3 texture pipeline; vector fallback until decoded.
            e.path = svg;
            e.is_png = false;
            entries_.emplace(static_cast<std::uint8_t>(icon), std::move(e));
        }
    }
}

bool IconPack::has(LineIcon icon) const noexcept {
    return entries_.find(static_cast<std::uint8_t>(icon)) != entries_.end();
}

std::optional<Path> IconPack::path_for(LineIcon icon) const {
    const auto it = entries_.find(static_cast<std::uint8_t>(icon));
    if (it == entries_.end()) {
        return std::nullopt;
    }
    return it->second.path;
}

bool IconPack::ensure_texture(Renderer& r, Entry& e) const {
    if (e.texture != nullptr) {
        return true;
    }
    if (!e.is_png) {
        return false;
    }
    if (e.rgba.empty()) {
        if (!decode_png_file(e.path, e.width, e.height, e.rgba)) {
            return false;
        }
    }
    e.texture = r.create_image_texture(e.width, e.height);
    if (e.texture == nullptr) {
        return false;
    }
    if (!r.update_image_texture(e.texture, 0, e.height, e.rgba.data(), e.width * 4)) {
        Renderer::destroy_texture(e.texture);
        e.texture = nullptr;
        return false;
    }
    return true;
}

bool IconPack::try_draw(Renderer& r, LineIcon icon, float x, float y, float size,
                        float alpha) const {
    const auto it = entries_.find(static_cast<std::uint8_t>(icon));
    if (it == entries_.end()) {
        return false;
    }
    auto& e = const_cast<Entry&>(it->second);
    if (!ensure_texture(r, e) || e.texture == nullptr) {
        return false;
    }
    r.draw_image(e.texture, RectF{x, y, size, size}, alpha, true);
    return true;
}

void draw_line_icon(Renderer& r, LineIcon icon, float x, float y, float size, float t,
                    const Color& color, const Color& background, bool filled,
                    const IconPack* pack) {
    if (pack != nullptr && pack->try_draw(r, icon, x, y, size, color.a)) {
        return;
    }
    const Grid g{x, y, size / 16.0F};
    const auto line = [&](float x0, float y0, float x1, float y1) {
        r.stroke_line(g.at_x(x0), g.at_y(y0), g.at_x(x1), g.at_y(y1), t, color);
    };
    const auto box = [&](float gx, float gy, float gw, float gh, float rad) {
        r.stroke_rounded_rect(g.rect(gx, gy, gw, gh), g.px(rad), t, color);
    };
    const auto dot = [&](float gx, float gy, float rad) {
        r.fill_circle(g.at_x(gx), g.at_y(gy), g.px(rad), color);
    };
    const auto poly = [&](std::initializer_list<std::pair<float, float>> pts) {
        std::vector<SDL_FPoint> v;
        v.reserve(pts.size());
        for (const auto& [px, py] : pts) {
            v.push_back(SDL_FPoint{g.at_x(px), g.at_y(py)});
        }
        r.fill_polygon(v, color);
    };
    switch (icon) {
    case LineIcon::Folder:
        r.fill_rounded_rect(g.rect(1.6F, 2.6F, 5.6F, 3.0F), g.px(1.0F), color);
        box(1.6F, 4.2F, 12.8F, 9.4F, 1.7F);
        break;
    case LineIcon::Clock:
        box(1.6F, 1.6F, 12.8F, 12.8F, 6.4F);
        line(8.0F, 8.0F, 8.0F, 4.6F);
        line(8.0F, 8.0F, 10.6F, 9.6F);
        break;
    case LineIcon::Home:
        line(1.9F, 7.7F, 8.0F, 2.3F);
        line(8.0F, 2.3F, 14.1F, 7.7F);
        line(3.6F, 6.3F, 3.6F, 13.7F);
        line(3.6F, 13.7F, 12.4F, 13.7F);
        line(12.4F, 13.7F, 12.4F, 6.3F);
        line(6.7F, 13.7F, 6.7F, 9.8F);
        line(6.7F, 9.8F, 9.3F, 9.8F);
        line(9.3F, 9.8F, 9.3F, 13.7F);
        break;
    case LineIcon::Desktop:
        box(1.5F, 2.4F, 13.0F, 9.0F, 1.6F);
        line(8.0F, 11.6F, 8.0F, 13.7F);
        line(5.2F, 13.7F, 10.8F, 13.7F);
        break;
    case LineIcon::Documents:
        box(3.0F, 1.5F, 10.0F, 13.0F, 1.6F);
        line(5.6F, 5.4F, 10.4F, 5.4F);
        line(5.6F, 8.0F, 10.4F, 8.0F);
        line(5.6F, 10.6F, 8.6F, 10.6F);
        break;
    case LineIcon::Downloads:
        line(8.0F, 1.9F, 8.0F, 9.8F);
        line(4.9F, 6.8F, 8.0F, 9.8F);
        line(8.0F, 9.8F, 11.1F, 6.8F);
        line(2.0F, 10.6F, 2.0F, 13.6F);
        line(2.0F, 13.6F, 14.0F, 13.6F);
        line(14.0F, 13.6F, 14.0F, 10.6F);
        break;
    case LineIcon::Music:
        dot(4.6F, 12.2F, 2.1F);
        dot(11.6F, 10.6F, 2.1F);
        line(6.5F, 12.0F, 6.5F, 3.4F);
        line(13.5F, 10.4F, 13.5F, 1.9F);
        line(6.5F, 3.4F, 13.5F, 1.9F);
        line(6.5F, 5.9F, 13.5F, 4.4F);
        break;
    case LineIcon::Pictures:
        box(1.5F, 2.5F, 13.0F, 11.0F, 1.6F);
        line(2.6F, 11.6F, 6.4F, 7.6F);
        line(6.4F, 7.6F, 9.6F, 10.8F);
        line(9.6F, 10.8F, 11.0F, 9.4F);
        line(11.0F, 9.4F, 13.4F, 11.6F);
        dot(10.6F, 5.8F, 1.3F);
        break;
    case LineIcon::Videos:
        box(1.5F, 3.0F, 13.0F, 10.0F, 2.0F);
        poly({{6.6F, 5.7F}, {10.9F, 8.0F}, {6.6F, 10.3F}});
        break;
    case LineIcon::Drive:
        box(1.5F, 4.2F, 13.0F, 7.6F, 2.0F);
        line(4.2F, 9.2F, 8.2F, 9.2F);
        dot(11.4F, 9.2F, 1.0F);
        break;
    case LineIcon::Removable:
        box(4.4F, 6.0F, 7.2F, 8.6F, 1.7F);
        box(6.0F, 1.6F, 4.0F, 4.6F, 0.7F);
        dot(7.2F, 3.6F, 0.6F);
        dot(8.8F, 3.6F, 0.6F);
        break;
    case LineIcon::Network:
        box(1.6F, 1.6F, 12.8F, 12.8F, 6.4F);
        box(5.0F, 1.6F, 6.0F, 12.8F, 3.0F);
        line(1.9F, 8.0F, 14.1F, 8.0F);
        break;
    case LineIcon::Star: {
        constexpr float cx = 8.0F;
        constexpr float cy = 8.4F;
        std::vector<SDL_FPoint> pts;
        for (int i = 0; i < 10; ++i) {
            const float a = (-1.5707963F) + (static_cast<float>(i) * 0.6283185F);
            const float rad = (i % 2 == 0) ? 7.0F : 2.9F;
            pts.push_back(
                SDL_FPoint{g.at_x(cx + (std::cos(a) * rad)), g.at_y(cy + (std::sin(a) * rad))});
        }
        if (filled) {
            r.fill_polygon(pts, color);
        } else {
            for (std::size_t i = 0; i < pts.size(); ++i) {
                const SDL_FPoint& a = pts[i];
                const SDL_FPoint& b = pts[(i + 1) % pts.size()];
                r.stroke_line(a.x, a.y, b.x, b.y, t, color);
            }
        }
        break;
    }
    case LineIcon::Lock:
        box(4.6F, 1.8F, 6.8F, 9.0F, 3.4F);
        r.fill_rounded_rect(g.rect(3.0F, 7.0F, 10.0F, 7.6F), g.px(1.6F), background);
        box(3.0F, 7.0F, 10.0F, 7.6F, 1.6F);
        dot(8.0F, 10.8F, 0.9F);
        break;
    case LineIcon::Sidebar:
        box(1.5F, 2.5F, 13.0F, 11.0F, 2.0F);
        r.fill_rect(snap(RectF{g.at_x(5.8F), g.at_y(2.9F), std::max(t, 1.0F), g.px(10.2F)}), color);
        line(3.4F, 5.4F, 4.2F, 5.4F);
        line(3.4F, 7.6F, 4.2F, 7.6F);
        break;
    case LineIcon::Unplugged:
        line(3.0F, 13.0F, 13.0F, 3.0F);
        box(2.4F, 5.4F, 8.0F, 6.0F, 1.6F);
        break;
    case LineIcon::Funnel:
        // Phase 5 types popup: a filter funnel.
        line(1.8F, 3.0F, 14.2F, 3.0F);
        line(1.8F, 3.0F, 6.6F, 8.6F);
        line(14.2F, 3.0F, 9.4F, 8.6F);
        line(6.6F, 8.6F, 6.6F, 13.4F);
        line(9.4F, 8.6F, 9.4F, 12.0F);
        line(6.6F, 13.4F, 9.4F, 12.0F);
        break;
    case LineIcon::Flatten:
        // Phase 5 flatten: a folder tree whose branches line up into one list.
        r.fill_rounded_rect(g.rect(1.6F, 1.8F, 4.0F, 3.4F), g.px(0.9F), color);
        line(3.6F, 5.2F, 3.6F, 12.6F);
        line(3.6F, 8.4F, 6.6F, 8.4F);
        line(3.6F, 12.6F, 6.6F, 12.6F);
        line(8.4F, 3.5F, 14.4F, 3.5F);
        line(8.4F, 8.4F, 14.4F, 8.4F);
        line(8.4F, 12.6F, 14.4F, 12.6F);
        break;
    case LineIcon::Stop:
        r.fill_rounded_rect(g.rect(4.0F, 4.0F, 8.0F, 8.0F), g.px(1.4F), color);
        break;
    case LineIcon::Trash:
        // Phase 7: a bin with a lid and a handle.
        line(2.6F, 4.2F, 13.4F, 4.2F);
        line(6.0F, 2.2F, 10.0F, 2.2F);
        line(6.0F, 2.2F, 6.0F, 4.2F);
        line(10.0F, 2.2F, 10.0F, 4.2F);
        box(3.8F, 4.2F, 8.4F, 9.4F, 1.6F);
        line(6.6F, 6.8F, 6.6F, 11.2F);
        line(9.4F, 6.8F, 9.4F, 11.2F);
        break;
    case LineIcon::Cut:
        box(2.2F, 9.2F, 4.2F, 4.2F, 2.1F);
        box(9.6F, 9.2F, 4.2F, 4.2F, 2.1F);
        line(5.4F, 9.8F, 12.2F, 2.4F);
        line(10.6F, 9.8F, 3.8F, 2.4F);
        break;
    case LineIcon::Copy:
    case LineIcon::Duplicate:
        box(2.2F, 4.8F, 8.2F, 9.2F, 1.4F);
        line(5.4F, 4.8F, 5.4F, 2.2F);
        line(5.4F, 2.2F, 13.8F, 2.2F);
        line(13.8F, 2.2F, 13.8F, 11.4F);
        line(13.8F, 11.4F, 10.4F, 11.4F);
        break;
    case LineIcon::Paste:
        box(3.0F, 3.2F, 10.0F, 11.2F, 1.5F);
        box(5.6F, 1.6F, 4.8F, 2.6F, 0.8F);
        line(5.5F, 7.6F, 10.5F, 7.6F);
        line(5.5F, 10.6F, 9.2F, 10.6F);
        break;
    case LineIcon::Rename:
        line(3.0F, 13.0F, 11.6F, 4.4F);
        line(10.0F, 2.8F, 13.2F, 6.0F);
        line(2.2F, 13.8F, 6.2F, 13.8F);
        break;
    case LineIcon::NewFolder:
        r.fill_rounded_rect(g.rect(1.6F, 2.6F, 5.6F, 3.0F), g.px(1.0F), color);
        box(1.6F, 4.2F, 12.8F, 9.4F, 1.7F);
        line(8.0F, 6.8F, 8.0F, 11.2F);
        line(5.8F, 9.0F, 10.2F, 9.0F);
        break;
    case LineIcon::NewFile:
        box(3.0F, 1.5F, 10.0F, 13.0F, 1.5F);
        line(8.0F, 5.8F, 8.0F, 10.6F);
        line(5.6F, 8.2F, 10.4F, 8.2F);
        break;
    case LineIcon::Symlink:
        box(2.0F, 5.2F, 6.4F, 5.6F, 2.8F);
        box(7.6F, 5.2F, 6.4F, 5.6F, 2.8F);
        line(5.8F, 8.0F, 10.2F, 8.0F);
        break;
    case LineIcon::Properties:
        box(1.8F, 1.8F, 12.4F, 12.4F, 6.2F);
        dot(8.0F, 4.8F, 0.9F);
        line(8.0F, 7.2F, 8.0F, 11.4F);
        break;
    case LineIcon::Terminal:
        box(1.6F, 2.6F, 12.8F, 10.8F, 1.6F);
        line(4.4F, 6.0F, 7.0F, 8.0F);
        line(7.0F, 8.0F, 4.4F, 10.0F);
        line(8.2F, 10.4F, 11.6F, 10.4F);
        break;
    case LineIcon::Refresh:
        box(2.4F, 2.4F, 11.2F, 11.2F, 5.6F);
        line(10.6F, 2.2F, 13.8F, 4.4F);
        line(13.8F, 4.4F, 11.2F, 6.2F);
        break;
    case LineIcon::SelectAll:
        box(2.2F, 2.2F, 11.6F, 11.6F, 1.6F);
        line(5.2F, 8.2F, 7.2F, 10.2F);
        line(7.2F, 10.2F, 11.0F, 5.8F);
        break;
    case LineIcon::Eye:
        line(1.8F, 8.0F, 8.0F, 4.2F);
        line(8.0F, 4.2F, 14.2F, 8.0F);
        line(1.8F, 8.0F, 8.0F, 11.8F);
        line(8.0F, 11.8F, 14.2F, 8.0F);
        dot(8.0F, 8.0F, 1.7F);
        break;
    case LineIcon::ViewGrid:
        box(2.0F, 2.0F, 5.0F, 5.0F, 1.0F);
        box(9.0F, 2.0F, 5.0F, 5.0F, 1.0F);
        box(2.0F, 9.0F, 5.0F, 5.0F, 1.0F);
        box(9.0F, 9.0F, 5.0F, 5.0F, 1.0F);
        break;
    case LineIcon::ViewList:
    case LineIcon::ViewDetails:
        line(2.4F, 4.0F, 13.6F, 4.0F);
        line(2.4F, 8.0F, 13.6F, 8.0F);
        line(2.4F, 12.0F, 13.6F, 12.0F);
        break;
    case LineIcon::ViewTree:
        line(3.2F, 2.4F, 3.2F, 12.4F);
        line(3.2F, 5.2F, 13.2F, 5.2F);
        line(3.2F, 9.0F, 13.2F, 9.0F);
        line(3.2F, 12.4F, 10.6F, 12.4F);
        break;
    case LineIcon::ViewColumns:
        box(1.8F, 2.4F, 12.4F, 11.2F, 1.4F);
        line(6.0F, 2.6F, 6.0F, 13.4F);
        line(10.0F, 2.6F, 10.0F, 13.4F);
        break;
    case LineIcon::Sort:
        line(4.8F, 2.8F, 4.8F, 13.2F);
        line(2.6F, 5.2F, 4.8F, 2.8F);
        line(4.8F, 2.8F, 7.0F, 5.2F);
        line(11.2F, 2.8F, 11.2F, 13.2F);
        line(9.0F, 10.8F, 11.2F, 13.2F);
        line(11.2F, 13.2F, 13.4F, 10.8F);
        break;
    case LineIcon::Group:
        box(2.0F, 2.4F, 12.0F, 4.4F, 1.0F);
        box(2.0F, 9.2F, 12.0F, 4.4F, 1.0F);
        break;
    case LineIcon::Tag:
        poly({{2.4F, 2.4F}, {8.2F, 2.4F}, {13.6F, 7.8F}, {7.8F, 13.6F}, {2.4F, 8.2F}});
        r.fill_circle(g.at_x(5.4F), g.at_y(5.4F), g.px(1.1F), background);
        break;
    case LineIcon::Shelf:
        box(2.0F, 3.0F, 12.0F, 10.0F, 1.5F);
        line(2.0F, 9.2F, 14.0F, 9.2F);
        line(5.6F, 11.2F, 10.4F, 11.2F);
        break;
    case LineIcon::Archive:
    case LineIcon::Extract:
        box(2.2F, 2.6F, 11.6F, 10.8F, 1.5F);
        line(8.0F, 2.8F, 8.0F, 13.2F);
        line(6.2F, 5.4F, 9.8F, 5.4F);
        line(6.2F, 8.4F, 9.8F, 8.4F);
        break;
    case LineIcon::DiskUsage:
        box(2.0F, 2.0F, 12.0F, 12.0F, 6.0F);
        line(8.0F, 8.0F, 8.0F, 2.2F);
        line(8.0F, 8.0F, 13.0F, 10.6F);
        break;
    case LineIcon::Organizer:
        box(2.0F, 2.4F, 12.0F, 11.2F, 1.4F);
        line(2.2F, 6.4F, 13.8F, 6.4F);
        line(6.4F, 6.4F, 6.4F, 13.4F);
        break;
    case LineIcon::RotateCw:
    case LineIcon::RotateCcw:
        box(2.8F, 2.8F, 10.4F, 10.4F, 5.2F);
        line(11.0F, 2.4F, 13.6F, 5.2F);
        break;
    case LineIcon::Wallpaper:
        box(1.6F, 2.6F, 12.8F, 10.8F, 1.4F);
        line(2.6F, 11.6F, 6.4F, 7.6F);
        line(6.4F, 7.6F, 9.6F, 10.4F);
        line(9.6F, 10.4F, 13.4F, 11.6F);
        break;
    case LineIcon::Pin:
        line(5.2F, 2.4F, 10.8F, 2.4F);
        line(6.0F, 2.4F, 5.2F, 8.2F);
        line(10.0F, 2.4F, 10.8F, 8.2F);
        line(3.8F, 8.2F, 12.2F, 8.2F);
        line(8.0F, 8.2F, 8.0F, 13.8F);
        break;
    case LineIcon::Check:
        line(2.8F, 8.4F, 6.4F, 12.0F);
        line(6.4F, 12.0F, 13.2F, 4.4F);
        break;
    case LineIcon::Search:
        box(2.0F, 2.0F, 9.2F, 9.2F, 4.6F);
        line(9.8F, 9.8F, 13.8F, 13.8F);
        break;
    case LineIcon::Close:
        line(3.2F, 3.2F, 12.8F, 12.8F);
        line(3.2F, 12.8F, 12.8F, 3.2F);
        break;
    case LineIcon::OpenExternal:
        box(2.2F, 4.4F, 9.4F, 9.4F, 1.2F);
        line(7.4F, 8.6F, 13.6F, 2.4F);
        line(9.4F, 2.4F, 13.6F, 2.4F);
        line(13.6F, 2.4F, 13.6F, 6.6F);
        break;
    case LineIcon::Hash:
        line(5.6F, 2.2F, 4.4F, 13.8F);
        line(11.6F, 2.2F, 10.4F, 13.8F);
        line(2.4F, 5.8F, 13.8F, 5.8F);
        line(2.0F, 10.2F, 13.4F, 10.2F);
        break;
    case LineIcon::Shield:
        line(8.0F, 2.0F, 13.2F, 4.2F);
        line(13.2F, 4.2F, 12.4F, 10.4F);
        line(12.4F, 10.4F, 8.0F, 13.8F);
        line(8.0F, 13.8F, 3.6F, 10.4F);
        line(3.6F, 10.4F, 2.8F, 4.2F);
        line(2.8F, 4.2F, 8.0F, 2.0F);
        break;
    case LineIcon::Speed:
        box(1.8F, 3.0F, 12.4F, 10.4F, 5.2F);
        line(8.0F, 9.6F, 11.4F, 6.2F);
        dot(8.0F, 9.6F, 1.0F);
        break;
    case LineIcon::Palette:
        box(1.8F, 2.2F, 12.4F, 11.6F, 5.8F);
        dot(5.4F, 6.4F, 1.0F);
        dot(8.2F, 5.0F, 1.0F);
        dot(10.8F, 6.6F, 1.0F);
        break;
    case LineIcon::Settings:
        box(2.4F, 2.4F, 11.2F, 11.2F, 5.6F);
        box(5.6F, 5.6F, 4.8F, 4.8F, 2.4F);
        break;
    case LineIcon::Plus:
        line(3.0F, 8.0F, 13.0F, 8.0F);
        line(8.0F, 3.0F, 8.0F, 13.0F);
        break;
    case LineIcon::ChevronRight:
        line(5.8F, 3.4F, 10.4F, 8.0F);
        line(10.4F, 8.0F, 5.8F, 12.6F);
        break;
    case LineIcon::Unmount:
        poly({{8.0F, 3.2F}, {3.4F, 9.2F}, {12.6F, 9.2F}});
        line(3.2F, 12.2F, 12.8F, 12.2F);
        break;
    }
}

} // namespace navigator::ui

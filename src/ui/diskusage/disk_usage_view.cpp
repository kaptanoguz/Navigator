// src/ui/diskusage/disk_usage_view.cpp — see disk_usage_view.hpp.
#include "diskusage/disk_usage_view.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>

#include <navigator/i18n.hpp>

#include "browser/format.hpp"
#include "i18n/catalog.hpp"
#include "widgets/icons.hpp"

namespace navigator::ui {
namespace {

Color bucket_color(const Palette& pal, std::uint8_t bucket) noexcept {
    switch (bucket % 6U) {
    case 0: return pal.accent;
    case 1: return pal.success;
    case 2: return pal.warning;
    case 3: return pal.danger;
    case 4: return pal.chip;
    default: return pal.focus_ring;
    }
}

bool draw_tool_btn(const Painter& p, const Palette& pal, const RectF& r, std::string_view label,
                   bool enabled, const PointerInput& pointer) {
    Renderer& ren = p.renderer();
    const bool hov = enabled && contains(r, pointer.x, pointer.y);
    const float rad = p.px(p.radii().sm);
    const float border = std::max(1.0F, std::round(p.px(1.0F)));
    ren.fill_rounded_rect(r, rad, hov ? pal.control_hover : pal.surface);
    ren.stroke_rounded_rect(r, rad, border, pal.border);
    const ShapedText st = p.shape(type::caption, label);
    const Color ink = enabled ? pal.text_primary : pal.text_muted;
    p.draw(st, std::round(r.x + ((r.w - st.width()) * 0.5F)),
           std::round(r.y + ((r.h + st.cap_height()) * 0.5F)), ink);
    return enabled && pointer.pressed && hov;
}

} // namespace

DiskUsageRegions layout_disk_usage(RectF body, float scale, std::size_t crumb_count,
                                   std::size_t tile_count, std::size_t list_count) noexcept {
    DiskUsageRegions out;
    out.panel = body;
    const float pad = 10.0F * scale;
    const float tool_h = 28.0F * scale;
    out.toolbar = RectF{body.x + pad, body.y + pad, body.w - pad * 2.0F, tool_h};
    const float btn_w = 72.0F * scale;
    float bx = out.toolbar.right() - btn_w;
    out.close_btn = RectF{bx, out.toolbar.y, btn_w, tool_h};
    bx -= btn_w + 6.0F * scale;
    out.cancel_btn = RectF{bx, out.toolbar.y, btn_w, tool_h};
    bx -= btn_w + 6.0F * scale;
    out.rescan_btn = RectF{bx, out.toolbar.y, btn_w, tool_h};
    out.up_btn = RectF{out.toolbar.x, out.toolbar.y, 56.0F * scale, tool_h};

    const float crumb_y = out.toolbar.bottom() + 6.0F * scale;
    out.breadcrumb = RectF{body.x + pad, crumb_y, body.w - pad * 2.0F, 22.0F * scale};
    out.crumbs.assign(crumb_count, RectF{});
    float cx = out.breadcrumb.x;
    const float crumb_w =
        crumb_count == 0
            ? 0.0F
            : std::max(48.0F * scale, out.breadcrumb.w / static_cast<float>(crumb_count));
    for (std::size_t i = 0; i < crumb_count; ++i) {
        out.crumbs[i] = RectF{cx, out.breadcrumb.y, crumb_w - 4.0F * scale, out.breadcrumb.h};
        cx += crumb_w;
    }

    const float content_y = out.breadcrumb.bottom() + 8.0F * scale;
    const float content_h = std::max(0.0F, body.bottom() - pad - content_y);
    const float list_w = std::max(160.0F * scale, body.w * 0.34F);
    const float gap = 8.0F * scale;
    out.treemap = RectF{body.x + pad, content_y, std::max(0.0F, body.w - pad * 2.0F - list_w - gap),
                        content_h};
    out.list = RectF{out.treemap.right() + gap, content_y, list_w, content_h};
    out.tiles.assign(tile_count, RectF{});
    out.list_rows.assign(list_count, RectF{});
    const float row_h = 24.0F * scale;
    for (std::size_t i = 0; i < list_count; ++i) {
        out.list_rows[i] =
            RectF{out.list.x, out.list.y + static_cast<float>(i) * row_h, out.list.w, row_h};
    }
    return out;
}

std::optional<std::size_t> hit_treemap_tile(Span<const RectF> tiles, float x, float y) noexcept {
    for (std::size_t i = 0; i < tiles.size(); ++i) {
        if (contains(tiles[i], x, y)) {
            return i;
        }
    }
    return std::nullopt;
}

bool DiskUsageView::hit(float x, float y) const noexcept { return contains(regions_.panel, x, y); }

void DiskUsageView::draw(const DiskUsageFrame& f) {
    regions_ = {};
    layout_rects_.clear();
    hover_tile_.reset();
    if (f.body.w <= 1.0F || f.body.h <= 1.0F) {
        return;
    }
    const Painter& p = f.painter;
    Renderer& r = p.renderer();
    const Palette& pal = f.palette;

    const std::size_t child_n = f.node ? f.node->children.size() : 0;
    regions_ =
        layout_disk_usage(f.body, p.scale(), f.breadcrumbs.size(), child_n, f.largest.size());

    p.draw_card_shadow(f.body, p.px(p.radii().md), pal.shadow);
    p.draw_card(f.body, p.px(p.radii().md), pal, true);

    p.draw(p.shape(type::section, tr("disk_usage.title")), regions_.toolbar.x + p.px(64.0F),
           regions_.toolbar.y + p.px(18.0F), pal.text_secondary);

    if (draw_tool_btn(p, pal, regions_.up_btn, tr("disk_usage.up"), f.enabled, f.pointer)) {
        Intent intent;
        intent.kind = Intent::Kind::DiskUsageUp;
        f.intents.push_back(std::move(intent));
    }
    if (draw_tool_btn(p, pal, regions_.rescan_btn, tr("disk_usage.rescan"),
                      f.enabled && !f.scanning, f.pointer)) {
        Intent intent;
        intent.kind = Intent::Kind::DiskUsageRescan;
        f.intents.push_back(std::move(intent));
    }
    if (draw_tool_btn(p, pal, regions_.cancel_btn, tr("disk_usage.cancel"), f.enabled && f.scanning,
                      f.pointer)) {
        Intent intent;
        intent.kind = Intent::Kind::DiskUsageCancel;
        f.intents.push_back(std::move(intent));
    }
    if (draw_tool_btn(p, pal, regions_.close_btn, tr("disk_usage.close"), f.enabled, f.pointer)) {
        Intent intent;
        intent.kind = Intent::Kind::DiskUsageClose;
        f.intents.push_back(std::move(intent));
    }

    // Breadcrumbs.
    for (std::size_t i = 0; i < f.breadcrumbs.size() && i < regions_.crumbs.size(); ++i) {
        const RectF& cr = regions_.crumbs[i];
        const bool hov = f.enabled && contains(cr, f.pointer.x, f.pointer.y);
        if (hov) {
            r.fill_rounded_rect(cr, p.px(p.radii().sm), pal.control_hover);
        }
        const ShapedText st = p.shape(type::crumb, f.breadcrumbs[i]);
        p.draw(st, std::round(cr.x + p.px(4.0F)),
               std::round(cr.y + ((cr.h + st.cap_height()) * 0.5F)),
               i + 1 == f.breadcrumbs.size() ? pal.text_primary : pal.text_secondary);
        if (f.enabled && f.pointer.pressed && hov) {
            // Clicking a crumb: Wave 3 maps index → path; emit Up repeatedly or OpenPath.
            Intent intent;
            intent.kind = Intent::Kind::DiskUsageUp;
            intent.index = i;
            f.intents.push_back(std::move(intent));
        }
    }

    if (f.scanning && f.progress != nullptr) {
        const std::string msg =
            substitute(tr("disk_usage.scanning"), "path", f.progress->current_dir.string());
        p.draw(p.shape(type::caption, msg), regions_.treemap.x, regions_.treemap.y + p.px(14.0F),
               pal.text_muted);
    }

    if (f.node != nullptr && !f.node->children.empty()) {
        const disk_usage::TreemapBounds bounds{regions_.treemap.x, regions_.treemap.y,
                                               regions_.treemap.w, regions_.treemap.h};
        layout_rects_ = disk_usage::squarify_children(*f.node, bounds, f.use_disk_bytes);
        regions_.tiles.assign(f.node->children.size(), RectF{});
        for (const disk_usage::TreemapRect& trc : layout_rects_) {
            if (trc.child_index >= f.node->children.size()) {
                continue;
            }
            const RectF tile{trc.x, trc.y, trc.width, trc.height};
            regions_.tiles[trc.child_index] = tile;
            const disk_usage::DiskNode& child = f.node->children[trc.child_index];
            Color fill = bucket_color(pal, child.color_bucket);
            const bool hov = f.enabled && contains(tile, f.pointer.x, f.pointer.y);
            if (hov) {
                hover_tile_ = trc.child_index;
                fill = fill.with_alpha(std::min(1.0F, fill.a + 0.15F));
            }
            r.fill_rect(tile, fill.with_alpha(0.55F));
            r.stroke_rounded_rect(tile, 0.0F, 1.0F, pal.divider);
            if (tile.w > p.px(48.0F) && tile.h > p.px(28.0F)) {
                const ShapedText name = p.shape(type::caption, child.name);
                p.draw(name, std::round(tile.x + p.px(6.0F)), std::round(tile.y + p.px(16.0F)),
                       pal.text_primary);
                const ShapedText sz =
                    p.shape(type::numeric, format_size(child.effective_bytes(f.use_disk_bytes)));
                p.draw(sz, std::round(tile.x + p.px(6.0F)), std::round(tile.y + p.px(32.0F)),
                       pal.text_secondary);
            }
            if (f.enabled && f.pointer.pressed && hov) {
                Intent intent;
                if (child.is_directory) {
                    intent.kind = Intent::Kind::DiskUsageDrillDown;
                } else {
                    intent.kind = Intent::Kind::DiskUsageOpenPath;
                }
                intent.path = child.path;
                intent.index = trc.child_index;
                f.intents.push_back(std::move(intent));
            }
        }
        if (hover_tile_ && *hover_tile_ < f.node->children.size()) {
            const disk_usage::DiskNode& hov_node = f.node->children[*hover_tile_];
            const std::string tip =
                hov_node.name + " — " + format_size(hov_node.effective_bytes(f.use_disk_bytes));
            const ShapedText tip_st = p.shape(type::caption, tip);
            const RectF tip_r{f.pointer.x + p.px(12.0F), f.pointer.y + p.px(16.0F),
                              tip_st.width() + p.px(16.0F), p.px(24.0F)};
            r.fill_rounded_rect(tip_r, p.px(p.radii().sm), pal.surface_raised);
            p.draw(tip_st, std::round(tip_r.x + p.px(8.0F)),
                   std::round(tip_r.y + ((tip_r.h + tip_st.cap_height()) * 0.5F)),
                   pal.text_primary);
        }
    } else if (!f.scanning) {
        p.draw(p.shape(type::body, tr("disk_usage.empty")), regions_.treemap.x + p.px(8.0F),
               regions_.treemap.y + p.px(28.0F), pal.text_muted);
    }

    // Largest-first list.
    p.draw(p.shape(type::section, tr("disk_usage.largest")), regions_.list.x,
           regions_.list.y - p.px(2.0F), pal.text_secondary);
    for (std::size_t i = 0; i < f.largest.size() && i < regions_.list_rows.size(); ++i) {
        const disk_usage::FlatEntry& e = f.largest[i];
        const RectF& row = regions_.list_rows[i];
        const bool hov = f.enabled && contains(row, f.pointer.x, f.pointer.y);
        if (hov) {
            r.fill_rounded_rect(row, p.px(p.radii().sm), pal.row_hover);
        }
        const ShapedText name = p.shape(type::caption, e.name);
        p.draw(name, std::round(row.x + p.px(4.0F)),
               std::round(row.y + ((row.h + name.cap_height()) * 0.5F)), pal.text_primary);
        const ShapedText sz = p.shape(type::numeric, format_size(e.bytes));
        p.draw(sz, std::round(row.right() - sz.width() - p.px(4.0F)),
               std::round(row.y + ((row.h + sz.cap_height()) * 0.5F)), pal.text_muted);
        if (f.enabled && f.pointer.pressed && hov) {
            Intent intent;
            intent.kind =
                e.is_directory ? Intent::Kind::DiskUsageDrillDown : Intent::Kind::DiskUsageOpenPath;
            intent.path = e.path;
            intent.index = i;
            f.intents.push_back(std::move(intent));
        }
    }
}

} // namespace navigator::ui

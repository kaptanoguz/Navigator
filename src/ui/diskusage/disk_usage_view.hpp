// src/ui/diskusage/disk_usage_view.hpp
//
// Interactive Squarified Treemap + largest-first size list. Consumes Wave 0 disk_usage data
// (DiskNode / TreemapRect / FlatEntry / ScanProgress) via Frame; emits DiskUsage* Intents only —
// no link to src/ops disk_scanner. Wave 3 wires into app.cpp (docs/integration/cursor-wave2.md).
// Thread-safety: UI thread only.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <navigator/disk_usage.hpp>
#include <navigator/types.hpp>

#include "shell/painter.hpp"
#include "theme/theme.hpp"
#include "widgets/rect.hpp"
#include "widgets/ui_context.hpp"

namespace navigator::ui {

struct DiskUsageRegions {
    RectF panel{};
    RectF breadcrumb{};
    RectF treemap{};
    RectF list{};
    RectF toolbar{};
    RectF rescan_btn{};
    RectF cancel_btn{};
    RectF close_btn{};
    RectF up_btn{};
    std::vector<RectF> crumbs;    // breadcrumb segments
    std::vector<RectF> tiles;     // parallel to layout rects
    std::vector<RectF> list_rows; // parallel to largest entries shown
};

// Splits `body` into treemap (left ~62%) and list (right) with a top breadcrumb/toolbar strip.
[[nodiscard]] DiskUsageRegions layout_disk_usage(RectF body, float scale, std::size_t crumb_count,
                                                 std::size_t tile_count,
                                                 std::size_t list_count) noexcept;

// Returns the tile index containing (x,y), or nullopt.
[[nodiscard]] std::optional<std::size_t> hit_treemap_tile(Span<const RectF> tiles, float x,
                                                          float y) noexcept;

struct DiskUsageFrame {
    const Painter& painter;
    const Palette& palette;
    const PointerInput& pointer;
    std::vector<Intent>& intents;
    RectF body;
    // Current drill-down node (children laid out by squarify). Null → empty/idle state.
    const disk_usage::DiskNode* node = nullptr;
    // Breadcrumb path labels from root → current (display names).
    Span<const std::string> breadcrumbs;
    // Precomputed largest entries (Wave 3 fills via flatten_largest).
    Span<const disk_usage::FlatEntry> largest;
    // Optional live scan progress (null when idle/done).
    const disk_usage::ScanProgress* progress = nullptr;
    bool scanning = false;
    bool enabled = true;
    bool use_disk_bytes = true;
};

class DiskUsageView {
public:
    void draw(const DiskUsageFrame& f);

    [[nodiscard]] bool hit(float x, float y) const noexcept;
    [[nodiscard]] const DiskUsageRegions& regions() const noexcept { return regions_; }
    [[nodiscard]] std::optional<std::size_t> hovered_tile() const noexcept { return hover_tile_; }

private:
    DiskUsageRegions regions_{};
    std::vector<disk_usage::TreemapRect> layout_rects_;
    std::optional<std::size_t> hover_tile_;
};

} // namespace navigator::ui

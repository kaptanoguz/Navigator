// src/ui/properties/properties_view.hpp
//
// Tabbed Properties panel: General / Permissions / Hashes. Consumes FileProperties, tags, and
// LockerProcess snapshots via Frame; emits Properties* Intents only (no platform/ops calls).
// Wave 3 wires into app.cpp (docs/integration/cursor-wave2.md). Thread-safety: UI thread only.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <navigator/properties.hpp>
#include <navigator/tags.hpp>

#include "properties/hash_panel.hpp"
#include "shell/painter.hpp"
#include "theme/theme.hpp"
#include "widgets/rect.hpp"
#include "widgets/ui_context.hpp"

namespace navigator::ui {

enum class PropertiesTab : std::uint8_t {
    General = 0,
    Permissions = 1,
    Hashes = 2,
    Count = 3,
};

struct PropertiesLayout {
    RectF panel{};
    RectF close_btn{};
    std::vector<RectF> tabs; // size == PropertiesTab::Count
    RectF body{};
    // Permissions matrix (owner/group/other × rwx) + special bits; indices documented in cpp.
    std::vector<RectF> perm_checks;
    RectF octal_field{};
    RectF apply_btn{};
    RectF recursive_btn{};
    RectF refresh_lockers_btn{};
    std::vector<RectF> tag_chips;
    std::vector<RectF> locker_rows;
};

[[nodiscard]] PropertiesLayout layout_properties(RectF bounds, float scale,
                                                 PropertiesTab tab) noexcept;

struct PropertiesFrame {
    const Painter& painter;
    const Palette& palette;
    const PointerInput& pointer;
    std::vector<Intent>& intents;
    RectF bounds;
    const properties::FileProperties* props = nullptr;
    Span<const tags::TagDef> available_tags;
    Span<const std::string> assigned_tag_ids;
    Span<const properties::LockerProcess> lockers;
    const properties::HashResult* hash_result = nullptr;
    properties::HashProgress hash_progress{};
    bool hashing = false;
    bool enabled = true;
    Timestamp now{}; // for date formatting; empty → skip relative labels
};

class PropertiesView {
public:
    void draw(const PropertiesFrame& f);

    [[nodiscard]] PropertiesTab tab() const noexcept { return tab_; }
    void set_tab(PropertiesTab t) noexcept { tab_ = t; }
    [[nodiscard]] HashPanel& hash_panel() noexcept { return hash_panel_; }
    [[nodiscard]] const PropertiesLayout& layout() const noexcept { return layout_; }
    [[nodiscard]] bool hit(float x, float y) const noexcept;

    // Draft mode bits edited in the Permissions tab (synced from props when path changes).
    [[nodiscard]] properties::PosixMode draft_mode() const noexcept { return draft_mode_; }
    void set_draft_mode(properties::PosixMode m) noexcept { draft_mode_ = m; }
    [[nodiscard]] bool recursive_chmod() const noexcept { return recursive_; }

private:
    PropertiesTab tab_ = PropertiesTab::General;
    PropertiesLayout layout_{};
    HashPanel hash_panel_;
    properties::PosixMode draft_mode_{};
    bool recursive_ = false;
    Path last_path_;
};

} // namespace navigator::ui

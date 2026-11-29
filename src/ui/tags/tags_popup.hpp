// src/ui/tags/tags_popup.hpp
//
// Tags management popup: create / rename / recolor / delete tag definitions. Emits CreateTag /
// UpdateTag / DeleteTag / CloseTagsPopup Intents; never writes tags.json itself.
// Wave 3 wires into app.cpp (docs/integration/cursor-wave2.md). Thread-safety: UI thread only.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <navigator/appearance.hpp>
#include <navigator/tags.hpp>

#include "shell/painter.hpp"
#include "theme/theme.hpp"
#include "widgets/rect.hpp"
#include "widgets/text_edit.hpp"
#include "widgets/ui_context.hpp"

namespace navigator::ui {

enum class TagsPopupAction : std::uint8_t {
    Create = 0,
    Save = 1,
    Delete = 2,
    Close = 3,
    Count = 4,
};

struct TagsPopupLayout {
    RectF panel{};
    RectF list{};
    RectF name_field{};
    RectF swatch_row{};
    std::vector<RectF> rows;
    std::vector<RectF> swatches; // palette of candidate colors
    std::vector<RectF> actions;  // TagsPopupAction::Count
};

[[nodiscard]] TagsPopupLayout layout_tags_popup(RectF bounds, float scale, std::size_t tag_count,
                                                std::size_t swatch_count) noexcept;

[[nodiscard]] std::uint32_t pack_rgba8(appearance::Rgba8 c) noexcept;
[[nodiscard]] appearance::Rgba8 unpack_rgba8(std::uint32_t packed) noexcept;

struct TagsPopupFrame {
    const Painter& painter;
    const Palette& palette;
    const PointerInput& pointer;
    std::vector<Intent>& intents;
    RectF bounds; // preferred panel rect (Wave 3 may center/anchor)
    Span<const tags::TagDef> tags;
    bool visible = true;
    bool enabled = true;
};

class TagsPopup {
public:
    void draw(const TagsPopupFrame& f);

    [[nodiscard]] const TagsPopupLayout& layout() const noexcept { return layout_; }
    [[nodiscard]] bool hit(float x, float y) const noexcept;
    [[nodiscard]] TextEdit& name_edit() noexcept { return name_; }
    void reset_editor() noexcept;

private:
    TagsPopupLayout layout_{};
    TextEdit name_;
    float name_scroll_ = 0.0F;
    std::optional<std::size_t> selected_;
    appearance::Rgba8 draft_color_{0x58, 0xA6, 0xFF, 0xFF};
    bool creating_ = true;
};

} // namespace navigator::ui

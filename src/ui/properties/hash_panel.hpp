// src/ui/properties/hash_panel.hpp
//
// Hashes tab panel: CRC32 / MD5 / SHA-1 / SHA-256 / SHA-512 rows, progress + cancel, Copy, and
// paste-to-compare (green match / red mismatch). Frame data only — hash computation runs off
// the UI thread via Wave 3 + Intent::PropertiesStartHash / CancelHash.
// Thread-safety: UI thread only.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <navigator/properties.hpp>

#include "shell/painter.hpp"
#include "theme/theme.hpp"
#include "widgets/rect.hpp"
#include "widgets/text_edit.hpp"
#include "widgets/ui_context.hpp"

namespace navigator::ui {

enum class HashCompareState : std::uint8_t {
    Empty = 0,
    Match,
    Mismatch,
    Invalid,
};

struct HashRowLayout {
    RectF row{};
    RectF copy_btn{};
    RectF value{};
};

struct HashPanelLayout {
    RectF start_btn{};
    RectF cancel_btn{};
    RectF progress_bar{};
    RectF compare_field{};
    RectF compare_status{};
    std::vector<HashRowLayout> rows; // one per HashAlgorithm
};

[[nodiscard]] HashPanelLayout layout_hash_panel(RectF body, float scale) noexcept;

[[nodiscard]] HashCompareState hash_compare_state(std::string_view digest,
                                                  std::string_view pasted) noexcept;

struct HashPanelFrame {
    const Painter& painter;
    const Palette& palette;
    const PointerInput& pointer;
    std::vector<Intent>& intents;
    RectF body;
    // Completed digests (may be empty while computing).
    const properties::HashResult* result = nullptr;
    properties::HashProgress progress{};
    bool computing = false;
    bool enabled = true;
    // Mutable paste-compare buffer owned by the view (or App); drawn as a field.
    TextEdit* compare_edit = nullptr;
    float* compare_scroll = nullptr;
};

class HashPanel {
public:
    void draw(const HashPanelFrame& f);

    [[nodiscard]] const HashPanelLayout& layout() const noexcept { return layout_; }
    [[nodiscard]] TextEdit& compare_edit() noexcept { return compare_; }
    [[nodiscard]] const TextEdit& compare_edit() const noexcept { return compare_; }
    [[nodiscard]] float& compare_scroll() noexcept { return compare_scroll_; }

private:
    HashPanelLayout layout_{};
    TextEdit compare_;
    float compare_scroll_ = 0.0F;
};

} // namespace navigator::ui

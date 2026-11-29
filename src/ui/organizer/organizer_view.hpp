// src/ui/organizer/organizer_view.hpp
//
// Folder Organizer: rule list editor + mandatory Dry-Run preview table (source → target /
// conflict / warning) + Preview / Apply / Undo / Save. Frame + Intent only; dry_run_plan and
// apply_organizer_plan run in Wave 3 / core / ops. Thread-safety: UI thread only.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <navigator/organizer.hpp>

#include "shell/painter.hpp"
#include "theme/theme.hpp"
#include "widgets/rect.hpp"
#include "widgets/ui_context.hpp"

namespace navigator::ui {

enum class OrganizerButton : std::uint8_t {
    Preview = 0,
    Apply = 1,
    Undo = 2,
    Save = 3,
    Close = 4,
    AddRule = 5,
    Count = 6,
};

struct OrganizerLayout {
    RectF panel{};
    RectF rules_list{};
    RectF preview_table{};
    RectF toolbar{};
    std::vector<RectF> rule_rows;
    std::vector<RectF> preview_rows;
    std::vector<RectF> buttons; // OrganizerButton::Count
};

[[nodiscard]] OrganizerLayout layout_organizer(RectF body, float scale, std::size_t rule_count,
                                               std::size_t preview_count) noexcept;

[[nodiscard]] const char* organizer_step_status_key(organizer::StepStatus status) noexcept;
[[nodiscard]] const char* organizer_button_label_key(OrganizerButton btn) noexcept;

struct OrganizerFrame {
    const Painter& painter;
    const Palette& palette;
    const PointerInput& pointer;
    std::vector<Intent>& intents;
    RectF body;
    Span<const organizer::OrganizerRule> rules;
    const organizer::OrganizerPlan* plan = nullptr; // null until Preview has run
    bool enabled = true;
    bool can_undo = false;
    std::size_t selected_rule = static_cast<std::size_t>(-1);
};

class OrganizerView {
public:
    void draw(const OrganizerFrame& f);

    [[nodiscard]] const OrganizerLayout& layout() const noexcept { return layout_; }
    [[nodiscard]] bool hit(float x, float y) const noexcept;
    [[nodiscard]] std::size_t selected_rule() const noexcept { return selected_rule_; }
    void set_selected_rule(std::size_t i) noexcept { selected_rule_ = i; }

private:
    OrganizerLayout layout_{};
    std::size_t selected_rule_ = static_cast<std::size_t>(-1);
    float rules_scroll_ = 0.0F;
    float preview_scroll_ = 0.0F;
};

} // namespace navigator::ui

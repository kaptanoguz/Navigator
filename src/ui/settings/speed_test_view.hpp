// src/ui/settings/speed_test_view.hpp
//
// Built-in Speed Test UI (Settings › Appearance companion / tools.speed_test): measures folder
// listing throughput and small-file copy rate with a non-blocking worker + frame model.
// Never blocks the UI thread; work runs on a std::jthread with std::stop_token.
// Wave 3 wires this into app.cpp (see docs/integration/cursor-wave1.md).
// Thread-safety: UI thread for draw/poll; worker owns its own state under a mutex.
#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <navigator/types.hpp>

#include "shell/painter.hpp"
#include "theme/theme.hpp"
#include "widgets/rect.hpp"
#include "widgets/ui_context.hpp"

namespace navigator::ui {

enum class SpeedTestPhase : std::uint8_t {
    Idle = 0,
    Listing,
    Copying,
    Done,
    Cancelled,
    Failed,
};

struct SpeedTestResult {
    SpeedTestPhase phase = SpeedTestPhase::Idle;
    std::uint64_t listed_entries = 0;
    double list_ms = 0.0;
    double list_entries_per_sec = 0.0;
    std::uint64_t copied_bytes = 0;
    double copy_ms = 0.0;
    double copy_mib_per_sec = 0.0;
    std::string message; // error or status line
};

struct SpeedTestFrame {
    const Painter& painter;
    const Palette& palette;
    const PointerInput& pointer;
    std::vector<Intent>& intents;
    RectF body;
    Path default_dir; // used when starting without an override
};

class SpeedTestView {
public:
    SpeedTestView() = default;
    ~SpeedTestView();

    SpeedTestView(const SpeedTestView&) = delete;
    SpeedTestView& operator=(const SpeedTestView&) = delete;

    void start(const Path& dir);
    void cancel();
    void reset();

    // Pull worker snapshot onto the UI thread (call once per frame before draw).
    void poll();

    void draw(const SpeedTestFrame& f);

    [[nodiscard]] const SpeedTestResult& result() const noexcept { return ui_result_; }
    [[nodiscard]] bool running() const noexcept;

private:
    void worker_main(const std::stop_token& stop, const Path& dir);

    std::jthread worker_;
    mutable std::mutex mu_;
    SpeedTestResult shared_;
    std::atomic<bool> cancel_flag_{false};

    SpeedTestResult ui_result_;
    RectF start_btn_{};
    RectF cancel_btn_{};
};

} // namespace navigator::ui

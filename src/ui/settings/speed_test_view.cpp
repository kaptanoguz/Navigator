// src/ui/settings/speed_test_view.cpp — see speed_test_view.hpp.
#include "settings/speed_test_view.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

#include <navigator/fs.hpp>
#include <navigator/i18n.hpp>

namespace navigator::ui {
namespace {

namespace fs_std = std::filesystem;

bool draw_pill(const Painter& p, const Palette& pal, const RectF& r, std::string_view label,
               bool active, bool enabled, const PointerInput& pointer) {
    Renderer& ren = p.renderer();
    const bool hov = enabled && contains(r, pointer.x, pointer.y);
    const float rad = p.px(p.radii().sm);
    const float border_px = std::max(1.0F, std::round(p.px(1.0F)));
    Color bg = active ? pal.chip : (hov ? pal.control_hover : pal.surface);
    Color border = active ? pal.accent : pal.border;
    Color fg = enabled ? (active ? pal.chip_text : pal.text_primary) : pal.text_muted;
    ren.fill_rounded_rect(r, rad, bg);
    ren.stroke_rounded_rect(r, rad, border_px, border);
    const ShapedText t = p.shape(type::caption, label);
    p.draw(t, std::round(r.x + ((r.w - t.width()) * 0.5F)),
           std::round(r.y + ((r.h + t.cap_height()) * 0.5F)), fg);
    return enabled && pointer.pressed && hov;
}

std::string format_rate(double value, std::string_view unit) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.1f %s", value, unit.data());
    return {buf};
}

} // namespace

SpeedTestView::~SpeedTestView() { cancel(); }

bool SpeedTestView::running() const noexcept {
    return worker_.joinable() && !cancel_flag_.load(std::memory_order_relaxed) &&
           (ui_result_.phase == SpeedTestPhase::Listing ||
            ui_result_.phase == SpeedTestPhase::Copying);
}

void SpeedTestView::cancel() {
    cancel_flag_.store(true, std::memory_order_relaxed);
    if (worker_.joinable()) {
        worker_.request_stop();
        worker_.join();
    }
    {
        std::lock_guard lock(mu_);
        if (shared_.phase == SpeedTestPhase::Listing || shared_.phase == SpeedTestPhase::Copying) {
            shared_.phase = SpeedTestPhase::Cancelled;
            shared_.message = "Cancelled";
        }
    }
    poll();
}

void SpeedTestView::reset() {
    cancel();
    cancel_flag_.store(false, std::memory_order_relaxed);
    {
        std::lock_guard lock(mu_);
        shared_ = SpeedTestResult{};
    }
    ui_result_ = SpeedTestResult{};
}

void SpeedTestView::start(const Path& dir) {
    reset();
    cancel_flag_.store(false, std::memory_order_relaxed);
    {
        std::lock_guard lock(mu_);
        shared_ = SpeedTestResult{};
        shared_.phase = SpeedTestPhase::Listing;
        shared_.message = "Listing…";
    }
    ui_result_ = shared_;
    worker_ = std::jthread([this, dir](const std::stop_token& stop) { worker_main(stop, dir); });
}

void SpeedTestView::poll() {
    std::lock_guard lock(mu_);
    ui_result_ = shared_;
}

void SpeedTestView::worker_main(const std::stop_token& stop, const Path& dir) {
    using clock = std::chrono::steady_clock;
    auto publish = [this](SpeedTestResult r) {
        std::lock_guard lock(mu_);
        shared_ = std::move(r);
    };

    SpeedTestResult r;
    r.phase = SpeedTestPhase::Listing;
    r.message = "Listing…";
    publish(r);

    if (stop.stop_requested() || cancel_flag_.load(std::memory_order_relaxed)) {
        r.phase = SpeedTestPhase::Cancelled;
        r.message = "Cancelled";
        publish(r);
        return;
    }

    const auto list_t0 = clock::now();
    std::uint64_t count = 0;
    {
        auto listed = fs::list_directory(dir);
        if (!listed) {
            r.phase = SpeedTestPhase::Failed;
            r.message = listed.error().message.empty() ? "List failed" : listed.error().message;
            publish(r);
            return;
        }
        count = listed->size();
        // Also walk one level of subdirs lightly for a steadier listing workload.
        for (const fs::DirEntry& e : *listed) {
            if (stop.stop_requested() || cancel_flag_.load(std::memory_order_relaxed)) {
                r.phase = SpeedTestPhase::Cancelled;
                r.message = "Cancelled";
                publish(r);
                return;
            }
            if (e.kind == fs::EntryKind::Directory) {
                auto sub = fs::list_directory(dir / e.name);
                if (sub) {
                    count += sub->size();
                }
            }
        }
    }
    const double list_ms =
        std::chrono::duration<double, std::milli>(clock::now() - list_t0).count();
    r.listed_entries = count;
    r.list_ms = list_ms;
    r.list_entries_per_sec = list_ms > 0.0 ? (static_cast<double>(count) * 1000.0 / list_ms) : 0.0;
    r.phase = SpeedTestPhase::Copying;
    r.message = "Copying…";
    publish(r);

    // Small-file copy: write N tiny files into a temp fixture under the target, then copy them.
    std::error_code ec;
    const Path fixture = dir / ".navigator-speed-test";
    fs_std::remove_all(fixture.native(), ec);
    fs_std::create_directories(fixture.native(), ec);
    if (ec) {
        r.phase = SpeedTestPhase::Failed;
        r.message = "Could not create fixture directory";
        publish(r);
        return;
    }

    constexpr int kFiles = 64;
    constexpr std::size_t kBytes = 4096;
    std::vector<char> payload(kBytes, 'N');
    std::uint64_t bytes = 0;
    const auto copy_t0 = clock::now();
    for (int i = 0; i < kFiles; ++i) {
        if (stop.stop_requested() || cancel_flag_.load(std::memory_order_relaxed)) {
            fs_std::remove_all(fixture.native(), ec);
            r.phase = SpeedTestPhase::Cancelled;
            r.message = "Cancelled";
            publish(r);
            return;
        }
        const Path src = fixture / ("src-" + std::to_string(i) + ".bin");
        const Path dst = fixture / ("dst-" + std::to_string(i) + ".bin");
        {
            std::ofstream out(src.native(), std::ios::binary);
            out.write(payload.data(), static_cast<std::streamsize>(payload.size()));
        }
        fs_std::copy_file(src.native(), dst.native(), fs_std::copy_options::overwrite_existing, ec);
        if (ec) {
            fs_std::remove_all(fixture.native(), ec);
            r.phase = SpeedTestPhase::Failed;
            r.message = "Copy failed";
            publish(r);
            return;
        }
        bytes += kBytes;
        r.copied_bytes = bytes;
        r.copy_ms = std::chrono::duration<double, std::milli>(clock::now() - copy_t0).count();
        if (r.copy_ms > 0.0) {
            r.copy_mib_per_sec =
                (static_cast<double>(bytes) / (1024.0 * 1024.0)) / (r.copy_ms / 1000.0);
        }
        publish(r);
    }
    fs_std::remove_all(fixture.native(), ec);
    r.copy_ms = std::chrono::duration<double, std::milli>(clock::now() - copy_t0).count();
    r.copied_bytes = bytes;
    r.copy_mib_per_sec =
        r.copy_ms > 0.0 ? (static_cast<double>(bytes) / (1024.0 * 1024.0)) / (r.copy_ms / 1000.0)
                        : 0.0;
    r.phase = SpeedTestPhase::Done;
    r.message = "Done";
    publish(r);
}

void SpeedTestView::draw(const SpeedTestFrame& f) {
    poll();
    const Painter& p = f.painter;
    const Palette& pal = f.palette;
    Renderer& ren = p.renderer();
    const float pad = p.px(18.0F);
    const float x = f.body.x + pad;
    float y = f.body.y + p.px(12.0F);
    const float w = f.body.w - (2.0F * pad);
    const float border = std::max(1.0F, std::round(p.px(1.0F)));

    p.draw(p.shape(type::section, tr("speed_test.title")), x, y + p.px(12.0F), pal.text_secondary);
    y += p.px(28.0F);
    p.draw(p.shape(type::body, tr("speed_test.blurb")), x, y + p.px(14.0F), pal.text_muted);
    y += p.px(36.0F);

    const float btn_w = p.px(120.0F);
    const float btn_h = p.px(28.0F);
    start_btn_ = RectF{x, y, btn_w, btn_h};
    cancel_btn_ = RectF{x + btn_w + p.px(8.0F), y, btn_w, btn_h};
    const bool is_run = running();
    if (draw_pill(p, pal, start_btn_, tr("speed_test.start"), false, !is_run, f.pointer)) {
        Intent intent;
        intent.kind = Intent::Kind::SpeedTestStart;
        intent.path = f.default_dir;
        f.intents.push_back(std::move(intent));
    }
    if (draw_pill(p, pal, cancel_btn_, tr("speed_test.cancel"), false, is_run, f.pointer)) {
        Intent intent;
        intent.kind = Intent::Kind::SpeedTestCancel;
        f.intents.push_back(std::move(intent));
    }
    y += btn_h + p.px(16.0F);
    ren.fill_rect(RectF{x, y, w, border}, pal.border);
    y += p.px(14.0F);

    const SpeedTestResult& r = ui_result_;
    auto row = [&](std::string_view label, std::string_view value) {
        p.draw(p.shape(type::body, label), x, y + p.px(14.0F), pal.text_secondary);
        const ShapedText vt = p.shape(type::numeric, value);
        p.draw(vt, x + w - vt.width(), y + p.px(14.0F), pal.text_primary);
        y += p.px(28.0F);
    };

    std::string_view phase_label = tr("speed_test.phase.idle");
    switch (r.phase) {
    case SpeedTestPhase::Listing: phase_label = tr("speed_test.phase.listing"); break;
    case SpeedTestPhase::Copying: phase_label = tr("speed_test.phase.copying"); break;
    case SpeedTestPhase::Done: phase_label = tr("speed_test.phase.done"); break;
    case SpeedTestPhase::Cancelled: phase_label = tr("speed_test.phase.cancelled"); break;
    case SpeedTestPhase::Failed: phase_label = tr("speed_test.phase.failed"); break;
    case SpeedTestPhase::Idle: break;
    }
    row(tr("speed_test.phase"), phase_label);
    row(tr("speed_test.listed"), std::to_string(r.listed_entries));
    row(tr("speed_test.list_rate"),
        format_rate(r.list_entries_per_sec, tr("speed_test.unit.entries_s")));
    row(tr("speed_test.copy_rate"), format_rate(r.copy_mib_per_sec, tr("speed_test.unit.mib_s")));
    if (!r.message.empty()) {
        p.draw(p.shape(type::caption, r.message), x, y + p.px(12.0F),
               r.phase == SpeedTestPhase::Failed ? pal.danger : pal.text_muted);
    }
}

} // namespace navigator::ui

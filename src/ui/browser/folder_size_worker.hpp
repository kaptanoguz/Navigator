// src/ui/browser/folder_size_worker.hpp
//
// Cancellable background worker that computes on-demand recursive folder sizes for the active
// directory listing (`view.toggle_folder_sizes`). Deduplicates hardlinks within each folder by
// POSIX `(st_dev, st_ino)` and never follows directory symlinks.
// Thread-safety: UI thread calls request() / cancel() / poll() / wait_idle(); background jthread
// walks directories and invokes wake().
#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <stop_token>
#include <thread>
#include <utility>
#include <vector>

#include <navigator/types.hpp>

namespace navigator::ui {

struct FolderSizeResult {
    std::uint64_t generation = 0;
    Path folder;
    std::uint64_t bytes = 0;
};

class FolderSizeWorker {
public:
    explicit FolderSizeWorker(std::function<void()> wake = {});
    ~FolderSizeWorker();
    FolderSizeWorker(const FolderSizeWorker&) = delete;
    FolderSizeWorker& operator=(const FolderSizeWorker&) = delete;
    FolderSizeWorker(FolderSizeWorker&&) = delete;
    FolderSizeWorker& operator=(FolderSizeWorker&&) = delete;

    void request(std::uint64_t generation, std::vector<Path> folders);
    void cancel();
    [[nodiscard]] std::vector<FolderSizeResult> take();
    [[nodiscard]] bool busy() const noexcept;
    [[nodiscard]] bool wait_idle(std::chrono::milliseconds timeout);

private:
    void run(const std::stop_token& thread_stop);
    [[nodiscard]] static std::uint64_t compute_dir_bytes(const Path& dir,
                                                         const std::stop_token& stop);

    std::function<void()> wake_;
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::condition_variable idle_cv_;
    std::stop_source job_stop_;
    std::uint64_t pending_gen_ = 0;
    std::vector<Path> pending_folders_;
    bool has_job_ = false;
    bool running_job_ = false;
    std::vector<FolderSizeResult> completed_;
    std::jthread thread_;
};

} // namespace navigator::ui

// src/ui/browser/folder_size_worker.cpp — see folder_size_worker.hpp.
#include "browser/folder_size_worker.hpp"

#include <filesystem>
#include <system_error>
#include <unordered_set>

#include <sys/stat.h>

namespace navigator::ui {
namespace {

struct DevInoHash {
    std::size_t operator()(const std::pair<std::uint64_t, std::uint64_t>& p) const noexcept {
        return std::hash<std::uint64_t>{}(p.first) ^
               (std::hash<std::uint64_t>{}(p.second) * 0x9E3779B97F4A7C15ULL);
    }
};

} // namespace

FolderSizeWorker::FolderSizeWorker(std::function<void()> wake)
    : wake_(std::move(wake)), thread_([this](const std::stop_token& st) { run(st); }) {}

FolderSizeWorker::~FolderSizeWorker() {
    job_stop_.request_stop();
    thread_.request_stop();
    cv_.notify_all();
}

void FolderSizeWorker::request(std::uint64_t generation, std::vector<Path> folders) {
    {
        std::scoped_lock lk(mutex_);
        job_stop_.request_stop();
        job_stop_ = std::stop_source{};
        pending_gen_ = generation;
        pending_folders_ = std::move(folders);
        has_job_ = !pending_folders_.empty();
        completed_.clear();
    }
    cv_.notify_one();
}

void FolderSizeWorker::cancel() {
    std::scoped_lock lk(mutex_);
    job_stop_.request_stop();
    pending_folders_.clear();
    has_job_ = false;
    completed_.clear();
}

std::vector<FolderSizeResult> FolderSizeWorker::take() {
    std::scoped_lock lk(mutex_);
    std::vector<FolderSizeResult> out;
    out.swap(completed_);
    return out;
}

bool FolderSizeWorker::busy() const noexcept {
    std::scoped_lock lk(mutex_);
    return has_job_ || running_job_;
}

bool FolderSizeWorker::wait_idle(std::chrono::milliseconds timeout) {
    std::unique_lock lk(mutex_);
    return idle_cv_.wait_for(lk, timeout, [this] { return !has_job_ && !running_job_; });
}

std::uint64_t FolderSizeWorker::compute_dir_bytes(const Path& dir, const std::stop_token& stop) {
    std::uint64_t total = 0;
    std::unordered_set<std::pair<std::uint64_t, std::uint64_t>, DevInoHash> seen_inodes;
    std::error_code ec;
    std::filesystem::recursive_directory_iterator it(
        dir, std::filesystem::directory_options::skip_permission_denied, ec);
    const std::filesystem::recursive_directory_iterator end;
    std::size_t step = 0;
    while (!ec && it != end) {
        if ((++step & 63U) == 0U && stop.stop_requested()) {
            return total;
        }
        const Path p = it->path();
        struct stat st {};
        if (::lstat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode)) {
            bool count_it = true;
            if (st.st_nlink > 1) {
                const auto key = std::make_pair(static_cast<std::uint64_t>(st.st_dev),
                                                static_cast<std::uint64_t>(st.st_ino));
                count_it = seen_inodes.insert(key).second;
            }
            if (count_it && st.st_size > 0) {
                total += static_cast<std::uint64_t>(st.st_size);
            }
        }
        it.increment(ec);
        if (ec) {
            ec.clear();
        }
    }
    return total;
}

void FolderSizeWorker::run(const std::stop_token& thread_stop) {
    while (!thread_stop.stop_requested()) {
        std::uint64_t gen = 0;
        std::vector<Path> folders;
        std::stop_token jstop;
        {
            std::unique_lock lk(mutex_);
            cv_.wait(lk, [this, &thread_stop] { return thread_stop.stop_requested() || has_job_; });
            if (thread_stop.stop_requested()) {
                break;
            }
            gen = pending_gen_;
            folders = std::move(pending_folders_);
            has_job_ = false;
            running_job_ = true;
            jstop = job_stop_.get_token();
        }

        for (const Path& folder : folders) {
            if (thread_stop.stop_requested() || jstop.stop_requested()) {
                break;
            }
            const std::uint64_t bytes = compute_dir_bytes(folder, jstop);
            if (thread_stop.stop_requested() || jstop.stop_requested()) {
                break;
            }
            {
                std::scoped_lock lk(mutex_);
                if (!jstop.stop_requested()) {
                    completed_.push_back(FolderSizeResult{gen, folder, bytes});
                }
            }
            if (wake_) {
                wake_();
            }
        }

        {
            std::scoped_lock lk(mutex_);
            running_job_ = false;
        }
        idle_cv_.notify_all();
    }
}

} // namespace navigator::ui

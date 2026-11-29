// tests/ops/disk_scanner_test.cpp: src/ops/disk_scanner.cpp (scan_disk_usage,
// measure_folder_size). Temporary fixtures only (S16).
#include <cstdint>
#include <stop_token>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <sys/stat.h>
#include <unistd.h>

#include <navigator/disk_usage.hpp>

#include "support.hpp"

namespace {

using navigator::ErrorCode;
using navigator::Path;
using navigator::disk_usage::DiskNode;
using navigator::disk_usage::measure_folder_size;
using navigator::disk_usage::scan_disk_usage;
using navigator::disk_usage::ScanOptions;
using navigator::disk_usage::ScanProgress;
using navigator::ops::test::Fixture;

const DiskNode* child(const DiskNode& n, const std::string& name) {
    for (const DiskNode& c : n.children) {
        if (c.name == name) {
            return &c;
        }
    }
    return nullptr;
}

// root/
//   big.bin (3000) small.txt (10) .hidden (5) link -> big.bin
//   sub/ a.jpg (200)  deep/ b.mp3 (100)
void make_tree(Fixture& fx) {
    fx.file("root/big.bin", std::string(3000, 'b'));
    fx.file("root/small.txt", std::string(10, 's'));
    fx.file("root/.hidden", std::string(5, 'h'));
    fx.link("root/link", "big.bin");
    fx.file("root/sub/a.jpg", std::string(200, 'a'));
    fx.file("root/sub/deep/b.mp3", std::string(100, 'm'));
}

} // namespace

TEST_CASE("disk scanner: tree totals, sorting and kinds", "[ops][disk_usage]") {
    Fixture fx;
    make_tree(fx);
    for (const std::size_t threads : {std::size_t{1}, std::size_t{4}}) {
        ScanOptions opt;
        opt.max_threads = threads;
        auto r = scan_disk_usage(fx / "root", opt);
        REQUIRE(r.has_value());
        const DiskNode& root = r->root;
        CHECK(root.is_directory);
        CHECK(root.name == "root");
        CHECK(root.path == fx / "root");
        // big + small + hidden + link text ("big.bin", 7 bytes) + a.jpg + b.mp3
        CHECK(root.logical_bytes == 3000 + 10 + 5 + 7 + 200 + 100);
        CHECK(root.file_count == 6);
        CHECK(root.dir_count == 2);
        REQUIRE(root.children.size() == 5);
        for (std::size_t i = 1; i < root.children.size(); ++i) { // largest (allocated) first
            CHECK(root.children[i - 1].disk_bytes >= root.children[i].disk_bytes);
        }
        const DiskNode* sub = child(root, "sub");
        REQUIRE(sub != nullptr);
        CHECK(sub->is_directory);
        CHECK(sub->logical_bytes == 300);
        CHECK(sub->dir_count == 1);
        const DiskNode* jpg = child(*sub, "a.jpg");
        REQUIRE(jpg != nullptr);
        CHECK(jpg->path == fx / "root/sub/a.jpg");
        CHECK(jpg->color_bucket == 1); // image
        const DiskNode* deep = child(*sub, "deep");
        REQUIRE(deep != nullptr);
        REQUIRE(child(*deep, "b.mp3") != nullptr);
        CHECK(child(*deep, "b.mp3")->color_bucket == 3); // audio
        CHECK(r->skipped_errors == 0);
        CHECK_FALSE(r->cancelled);
    }
}

TEST_CASE("disk scanner: hard links counted once", "[ops][disk_usage]") {
    Fixture fx;
    const Path a = fx.file("root/x/data.bin", std::string(4096, 'd'));
    fx.dir("root/y");
    REQUIRE(::link(a.c_str(), (fx / "root/y/data-link.bin").c_str()) == 0);

    auto dedup = scan_disk_usage(fx / "root");
    REQUIRE(dedup.has_value());
    CHECK(dedup->root.logical_bytes == 4096);
    CHECK(dedup->hardlinks_deduplicated == 1);
    CHECK(dedup->root.file_count == 2);

    ScanOptions no_dedup;
    no_dedup.deduplicate_hardlinks = false;
    auto both = scan_disk_usage(fx / "root", no_dedup);
    REQUIRE(both.has_value());
    CHECK(both->root.logical_bytes == 8192);
    CHECK(both->hardlinks_deduplicated == 0);

    auto measured = measure_folder_size(fx / "root");
    REQUIRE(measured.has_value());
    CHECK(*measured == 4096);
}

TEST_CASE("disk scanner: hidden filter and depth limit", "[ops][disk_usage]") {
    Fixture fx;
    make_tree(fx);
    ScanOptions opt;
    opt.include_hidden = false;
    opt.max_depth = 1;
    auto r = scan_disk_usage(fx / "root", opt);
    REQUIRE(r.has_value());
    CHECK(child(r->root, ".hidden") == nullptr);
    const DiskNode* sub = child(r->root, "sub");
    REQUIRE(sub != nullptr);
    CHECK(sub->logical_bytes == 200); // deep/ is listed but not descended
    const DiskNode* deep = child(*sub, "deep");
    REQUIRE(deep != nullptr);
    CHECK(deep->children.empty());
}

TEST_CASE("disk scanner: progress, cancellation and errors", "[ops][disk_usage]") {
    Fixture fx;
    for (int d = 0; d < 20; ++d) {
        for (int f = 0; f < 30; ++f) {
            fx.file("many/d" + std::to_string(d) + "/f" + std::to_string(f), "x");
        }
    }
    SECTION("progress reports reach the totals") {
        std::vector<ScanProgress> seen;
        ScanOptions opt;
        opt.max_threads = 1;
        auto r =
            scan_disk_usage(fx / "many", opt, [&](const ScanProgress& p) { seen.push_back(p); });
        REQUIRE(r.has_value());
        REQUIRE_FALSE(seen.empty());
        CHECK(seen.back().files_scanned == 600);
        CHECK(seen.back().dirs_scanned == 21);
    }
    SECTION("cancelled before start") {
        std::stop_source src;
        src.request_stop();
        auto r = scan_disk_usage(fx / "many", {}, {}, src.get_token());
        REQUIRE_FALSE(r.has_value());
        CHECK(r.error().code == ErrorCode::Cancelled);
        auto m = measure_folder_size(fx / "many", false, src.get_token());
        REQUIRE_FALSE(m.has_value());
        CHECK(m.error().code == ErrorCode::Cancelled);
    }
    SECTION("cancelled from progress") {
        std::stop_source src;
        ScanOptions opt;
        opt.progress_interval = std::chrono::milliseconds{0};
        auto r = scan_disk_usage(
            fx / "many", opt, [&](const ScanProgress&) { src.request_stop(); }, src.get_token());
        REQUIRE_FALSE(r.has_value());
        CHECK(r.error().code == ErrorCode::Cancelled);
    }
    SECTION("invalid roots") {
        CHECK(scan_disk_usage("relative").error().code == ErrorCode::InvalidArgument);
        CHECK(scan_disk_usage(fx / "missing").error().code == ErrorCode::NotFound);
        const Path file = fx.file("plain.txt", "x");
        CHECK(scan_disk_usage(file).error().code == ErrorCode::InvalidArgument);
        CHECK(measure_folder_size(file).error().code == ErrorCode::InvalidArgument);
    }
}

TEST_CASE("disk scanner: unreadable sub-folder is skipped", "[ops][disk_usage]") {
    if (::geteuid() == 0) {
        SKIP("root ignores directory permissions");
    }
    Fixture fx;
    fx.file("root/ok.txt", "12345");
    const Path locked = fx.dir("root/locked");
    fx.file("root/locked/secret.txt", "secret");
    REQUIRE(::chmod(locked.c_str(), 0) == 0);
    auto r = scan_disk_usage(fx / "root");
    REQUIRE(::chmod(locked.c_str(), 0755) == 0);
    REQUIRE(r.has_value());
    CHECK(r->skipped_errors >= 1);
    CHECK(r->root.logical_bytes == 5);
}

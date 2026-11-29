// tests/core/treemap_test.cpp — navigator::disk_usage pure helpers: squarify() geometry
// invariants, squarify_children, sort_tree_by_size and flatten_largest.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numeric>
#include <string>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <navigator/disk_usage.hpp>

using namespace navigator;
using namespace navigator::disk_usage;
using Catch::Approx;

namespace {

DiskNode file(std::string name, std::uint64_t bytes) {
    DiskNode n;
    n.path = Path("/r") / name;
    n.name = std::move(name);
    n.logical_bytes = bytes;
    n.disk_bytes = bytes * 2;
    return n;
}

DiskNode dir(std::string name, std::vector<DiskNode> children) {
    DiskNode n;
    n.path = Path("/r") / name;
    n.name = std::move(name);
    n.is_directory = true;
    for (const DiskNode& c : children) {
        n.logical_bytes += c.logical_bytes;
        n.disk_bytes += c.disk_bytes;
    }
    n.children = std::move(children);
    return n;
}

void check_layout(const std::vector<TreemapRect>& rects, TreemapBounds b) {
    double area = 0.0;
    for (const TreemapRect& r : rects) {
        CHECK(r.width >= 0.0F);
        CHECK(r.height >= 0.0F);
        CHECK(r.x >= b.x - 1e-3F);
        CHECK(r.y >= b.y - 1e-3F);
        CHECK(r.x + r.width <= b.x + b.width + 1e-3F);
        CHECK(r.y + r.height <= b.y + b.height + 1e-3F);
        area += static_cast<double>(r.width) * static_cast<double>(r.height);
    }
    CHECK(area == Approx(static_cast<double>(b.width) * b.height).epsilon(1e-4));
    // No two rectangles overlap (beyond float noise).
    for (std::size_t i = 0; i < rects.size(); ++i) {
        for (std::size_t j = i + 1; j < rects.size(); ++j) {
            const auto& a = rects[i];
            const auto& c = rects[j];
            const float ox = std::min(a.x + a.width, c.x + c.width) - std::max(a.x, c.x);
            const float oy = std::min(a.y + a.height, c.y + c.height) - std::max(a.y, c.y);
            CHECK((ox <= 1e-3F || oy <= 1e-3F));
        }
    }
}

} // namespace

TEST_CASE("squarify edge cases", "[core][treemap]") {
    const std::vector<std::uint64_t> w{1, 2, 3};
    CHECK(squarify(w, TreemapBounds{0, 0, 0, 10}).empty());
    CHECK(squarify(w, TreemapBounds{0, 0, 10, -1}).empty());
    CHECK(squarify(std::vector<std::uint64_t>{}, TreemapBounds{0, 0, 10, 10}).empty());
    CHECK(squarify(std::vector<std::uint64_t>{0, 0}, TreemapBounds{0, 0, 10, 10}).empty());

    const auto one = squarify(std::vector<std::uint64_t>{0, 42, 0}, TreemapBounds{5, 6, 30, 20});
    REQUIRE(one.size() == 1);
    CHECK(one[0] == TreemapRect{1, 5.0F, 6.0F, 30.0F, 20.0F, 42, 1.0});
}

TEST_CASE("squarify classic example matches the paper", "[core][treemap]") {
    // Bruls et al.: weights 6,6,4,3,2,2,1 in a 6x4 rectangle.
    const std::vector<std::uint64_t> w{6, 6, 4, 3, 2, 2, 1};
    const TreemapBounds b{0, 0, 6, 4};
    const auto rects = squarify(w, b);
    REQUIRE(rects.size() == 7);
    check_layout(rects, b);
    // First row: the two 6s stacked in a 3-wide column on the left.
    CHECK(rects[0].child_index == 0);
    CHECK(rects[0].width == Approx(3.0F));
    CHECK(rects[0].height == Approx(2.0F));
    CHECK(rects[1].child_index == 1);
    CHECK(rects[1].y == Approx(2.0F));
    double fractions = 0.0;
    for (const auto& r : rects) {
        fractions += r.fraction;
        CHECK(r.bytes == w[r.child_index]);
        // Area proportional to weight (total weight 24 == area 24).
        CHECK(static_cast<double>(r.width) * r.height ==
              Approx(static_cast<double>(r.bytes)).epsilon(1e-4));
    }
    CHECK(fractions == Approx(1.0));
}

TEST_CASE("squarify invariants on skewed and many weights", "[core][treemap]") {
    std::vector<std::uint64_t> w;
    for (std::uint64_t i = 1; i <= 200; ++i) {
        w.push_back(i * i * 997 % 100'003 + (i % 7 == 0 ? 0 : 1));
    }
    w.push_back(10'000'000'000ULL);
    const TreemapBounds b{10, 20, 800, 450};
    const auto rects = squarify(w, b);
    const auto positive =
        static_cast<std::size_t>(std::count_if(w.begin(), w.end(), [](auto v) { return v > 0; }));
    REQUIRE(rects.size() == positive);
    check_layout(rects, b);
    // Descending order of output and a reasonable aspect ratio for the dominant item.
    for (std::size_t i = 1; i < rects.size(); ++i) {
        CHECK(rects[i - 1].bytes >= rects[i].bytes);
    }
    const auto& big = rects.front();
    CHECK(big.child_index == w.size() - 1);
    CHECK(std::max(big.width / big.height, big.height / big.width) < 2.0F);
}

TEST_CASE("squarify_children uses disk or logical bytes", "[core][treemap]") {
    const DiskNode root = dir("root", {file("a", 30), file("b", 10), file("empty", 0)});
    const TreemapBounds b{0, 0, 40, 10};
    const auto disk = squarify_children(root, b);
    REQUIRE(disk.size() == 2);
    CHECK(disk[0].bytes == 60);
    const auto logical = squarify_children(root, b, false);
    REQUIRE(logical.size() == 2);
    CHECK(logical[0].bytes == 30);
    CHECK(logical[0].fraction == Approx(0.75));
}

TEST_CASE("sort_tree_by_size sorts recursively with name tie-break", "[core][treemap]") {
    DiskNode root = dir("root", {file("small", 1), dir("d", {file("x", 5), file("y", 9)}),
                                 file("b-tie", 7), file("a-tie", 7)});
    sort_tree_by_size(root, false);
    REQUIRE(root.children.size() == 4);
    CHECK(root.children[0].name == "d");
    CHECK(root.children[1].name == "a-tie");
    CHECK(root.children[2].name == "b-tie");
    CHECK(root.children[3].name == "small");
    CHECK(root.children[0].children[0].name == "y");
}

TEST_CASE("flatten_largest returns the N largest entries", "[core][treemap]") {
    const DiskNode root =
        dir("root", {file("a", 50), dir("d", {file("big", 100), file("tiny", 1)}), file("c", 25)});
    const auto top2 = flatten_largest(root, 2, false, false);
    REQUIRE(top2.size() == 2);
    CHECK(top2[0].name == "big");
    CHECK(top2[0].bytes == 100);
    CHECK(top2[0].fraction == Approx(100.0 / 176.0));
    CHECK(top2[1].name == "a");

    const auto with_dirs = flatten_largest(root, 10, true, false);
    REQUIRE(with_dirs.size() == 5);
    CHECK(with_dirs[0].name == "d");
    CHECK(with_dirs[0].is_directory);
    CHECK(with_dirs.back().name == "tiny");

    CHECK(flatten_largest(root, 0).empty());
    const auto disk = flatten_largest(root, 1);
    REQUIRE(disk.size() == 1);
    CHECK(disk[0].bytes == 200);
}

// tests/core/shelf_test.cpp — navigator::shelf: ordered dedup, capacity, reorder, relocate and
// prune (the stat overload runs on a temporary fixture directory).
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include <navigator/shelf.hpp>

#include "temp_dir.hpp"

using namespace navigator;
using namespace navigator::shelf;

namespace {

std::vector<std::string> names(const Shelf& s) {
    std::vector<std::string> out;
    for (const ShelfItem& i : s.items()) {
        out.push_back(i.path.native());
    }
    return out;
}

} // namespace

TEST_CASE("Shelf add keeps order and ignores duplicates", "[core][shelf]") {
    Shelf s;
    CHECK(s.empty());
    const auto rev0 = s.revision();
    CHECK(s.add("/a/one.txt", false, 10) == 1);
    CHECK(s.add("/a/dir", true) == 1);
    CHECK(s.add("/a//one.txt") == 0); // same path after normalization
    CHECK(s.add("/a/dir/") == 0);
    CHECK(s.add("") == 0);
    CHECK(s.size() == 2);
    CHECK(s.revision() > rev0);
    CHECK(s.items()[0].display_name == "one.txt");
    CHECK(s.items()[1].display_name == "dir");
    CHECK(s.items()[1].is_directory);
    CHECK(s.contains("/a/./one.txt"));
    CHECK(s.total_bytes() == 10);

    const std::vector<ShelfItem> batch{
        {"/b/x", "Custom", false, 5}, {"/a/one.txt", "", false, 99}, {"/b/y", "", true, 0}};
    CHECK(s.add_many(batch) == 2);
    CHECK(names(s) == std::vector<std::string>{"/a/one.txt", "/a/dir", "/b/x", "/b/y"});
    CHECK(s.items()[2].display_name == "Custom");

    const std::vector<Path> more{"/c/1", "/c/2", "/c/1"};
    CHECK(s.add_paths(more) == 2);
    CHECK(s.paths().back() == Path("/c/2"));
}

TEST_CASE("Shelf caps at kMaxShelfItems and saturates total_bytes", "[core][shelf]") {
    Shelf s;
    std::vector<ShelfItem> items;
    for (std::size_t i = 0; i < kMaxShelfItems + 10; ++i) {
        items.push_back(ShelfItem{Path("/f/" + std::to_string(i)), "", false,
                                  i < 2 ? std::numeric_limits<std::uint64_t>::max() / 2 + 1 : 1});
    }
    CHECK(s.add_many(items) == kMaxShelfItems);
    CHECK(s.size() == kMaxShelfItems);
    CHECK(s.add("/f/extra") == 0);
    CHECK(s.total_bytes() == std::numeric_limits<std::uint64_t>::max());
}

TEST_CASE("Shelf remove, remove_at, move_item, clear", "[core][shelf]") {
    Shelf s;
    const std::vector<Path> p{"/a", "/b", "/c", "/d"};
    REQUIRE(s.add_paths(p) == 4);

    CHECK(s.move_item(0, 3));
    CHECK(names(s) == std::vector<std::string>{"/b", "/c", "/d", "/a"});
    CHECK(s.move_item(3, 1));
    CHECK(names(s) == std::vector<std::string>{"/b", "/a", "/c", "/d"});
    CHECK_FALSE(s.move_item(1, 1));
    CHECK_FALSE(s.move_item(0, 4));
    CHECK_FALSE(s.move_item(9, 0));

    CHECK(s.remove("/a/"));
    CHECK_FALSE(s.remove("/a"));
    CHECK(s.remove_at(0));
    CHECK_FALSE(s.remove_at(5));
    CHECK(names(s) == std::vector<std::string>{"/c", "/d"});

    const std::vector<Path> drop{"/d", "/zzz"};
    CHECK(s.remove_many(drop) == 1);
    const auto rev = s.revision();
    s.clear();
    CHECK(s.empty());
    CHECK(s.revision() > rev);
    const auto rev2 = s.revision();
    s.clear();
    CHECK(s.revision() == rev2);
}

TEST_CASE("Shelf relocate updates items at and beneath the moved path", "[core][shelf]") {
    Shelf s;
    const std::vector<Path> p{"/src/dir", "/src/dir/a.txt", "/src/dirx", "/dst/new/a.txt",
                              "/other"};
    REQUIRE(s.add_paths(p) == 5);

    CHECK(s.relocate("/src/dir", "/dst/new") == 2);
    // "/src/dir/a.txt" became "/dst/new/a.txt", which was already on the shelf: deduplicated.
    CHECK(names(s) ==
          std::vector<std::string>{"/dst/new", "/dst/new/a.txt", "/src/dirx", "/other"});
    CHECK(s.items()[0].display_name == "new");

    CHECK(s.relocate("/nothing", "/x") == 0);
    CHECK(s.relocate("/other", "/other") == 0);
    CHECK(s.relocate("/other", "/renamed") == 1);
    CHECK(s.contains("/renamed"));
    CHECK(s.items().back().display_name == "renamed");
}

TEST_CASE("Shelf prune_missing with a predicate and with lstat", "[core][shelf]") {
    Shelf s;
    const std::vector<Path> p{"/keep/1", "/drop/2", "/keep/3"};
    REQUIRE(s.add_paths(p) == 3);
    CHECK(s.prune_missing(std::function<bool(const Path&)>{}) == 0);
    CHECK(s.prune_missing([](const Path& x) { return x.native().starts_with("/keep"); }) == 1);
    CHECK(s.size() == 2);

    navigator::test::TempDir tmp;
    const auto file = tmp.file("present.txt", 3);
    const auto dangling = tmp.link("dangling", "no-such-target");
    Shelf disk;
    disk.add(Path(file.native()), false, 3);
    disk.add(Path(dangling.native()));
    disk.add(Path((tmp / "missing.txt").native()));
    disk.add(Path((tmp / "missing-dir/child").native()));
    CHECK(disk.prune_missing() == 2);
    CHECK(disk.contains(Path(file.native())));
    CHECK(disk.contains(Path(dangling.native()))); // lstat: the link itself exists
}

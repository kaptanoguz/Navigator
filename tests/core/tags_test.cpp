// tests/core/tags_test.cpp — navigator::tags: defaults, CRUD, assignments, relocate, JSON and
// atomic tags.json I/O (temporary fixture directories only).
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include <navigator/tags.hpp>

#include "temp_dir.hpp"

using namespace navigator;
using namespace navigator::tags;
using navigator::appearance::Rgba8;

TEST_CASE("default_tags has the 7 documented built-in colors", "[core][tags]") {
    const auto defs = default_tags();
    REQUIRE(defs.size() == 7);
    const std::vector<std::string> ids{"red",  "orange", "yellow", "green",
                                       "blue", "purple", "gray"};
    for (std::size_t i = 0; i < ids.size(); ++i) {
        CHECK(defs[i].id == ids[i]);
        CHECK(defs[i].builtin);
        CHECK_FALSE(defs[i].name.empty());
    }
    CHECK(defs[0].color == Rgba8{0xE5, 0x53, 0x4B, 0xFF});
    CHECK(defs[4].color == Rgba8{0x58, 0xA6, 0xFF, 0xFF});
    CHECK(defs[6].color == Rgba8{0x8B, 0x94, 0x9E, 0xFF});

    const TagStore store;
    CHECK(store.definitions().size() == 7);
    CHECK(TagStore::empty().definitions().empty());
    CHECK(tags_file("/cfg") == Path("/cfg/tags.json"));
}

TEST_CASE("TagStore create / rename / recolor / delete", "[core][tags]") {
    TagStore store;
    const auto before = store.revision();

    auto work = store.create_tag("  Work Stuff! ", Rgba8{1, 2, 3, 255});
    REQUIRE(work.has_value());
    CHECK(work->id == "work-stuff");
    CHECK(work->name == "Work Stuff!");
    CHECK_FALSE(work->builtin);
    CHECK(store.revision() > before);
    REQUIRE(store.find_tag("work-stuff") != nullptr);

    // Same slug -> numbered id; same (case-insensitive) name -> AlreadyExists.
    auto dup_name = store.create_tag("work stuff!", Rgba8{});
    REQUIRE_FALSE(dup_name.has_value());
    CHECK(dup_name.error().code == ErrorCode::AlreadyExists);
    auto slug2 = store.create_tag("Work-Stuff", Rgba8{});
    REQUIRE(slug2.has_value());
    CHECK(slug2->id == "work-stuff-2");

    auto preferred = store.create_tag("Urgent", Rgba8{}, "urgent");
    REQUIRE(preferred.has_value());
    CHECK(preferred->id == "urgent");
    auto preferred_dup = store.create_tag("Urgent 2", Rgba8{}, "urgent");
    REQUIRE_FALSE(preferred_dup.has_value());
    CHECK(preferred_dup.error().code == ErrorCode::AlreadyExists);
    CHECK_FALSE(store.create_tag("bad id", Rgba8{}, "has space").has_value());

    CHECK(store.create_tag("", Rgba8{}).error().code == ErrorCode::InvalidArgument);
    CHECK(store.create_tag("   ", Rgba8{}).error().code == ErrorCode::InvalidArgument);
    CHECK(store.create_tag(std::string(kMaxTagNameBytes + 1, 'x'), Rgba8{}).error().code ==
          ErrorCode::InvalidArgument);
    // Non-ASCII names work; the id falls back to "tag".
    auto tr = store.create_tag("Önemli", Rgba8{});
    REQUIRE(tr.has_value());
    CHECK(tr->id == "nemli");
    auto only_symbols = store.create_tag("çğ", Rgba8{});
    REQUIRE(only_symbols.has_value());
    CHECK(only_symbols->id == "tag");

    REQUIRE(store.rename_tag("red", "Kırmızı").has_value());
    CHECK(store.find_tag("red")->name == "Kırmızı");
    CHECK(store.rename_tag("red", "Blue").error().code == ErrorCode::AlreadyExists);
    CHECK(store.rename_tag("nope", "X").error().code == ErrorCode::NotFound);
    CHECK(store.rename_tag("red", "").error().code == ErrorCode::InvalidArgument);

    REQUIRE(store.recolor_tag("blue", Rgba8{9, 9, 9, 255}).has_value());
    CHECK(store.find_tag("blue")->color == Rgba8{9, 9, 9, 255});
    CHECK(store.recolor_tag("nope", Rgba8{}).error().code == ErrorCode::NotFound);

    REQUIRE(store.assign("/home/u/a.txt", "urgent").has_value());
    REQUIRE(store.assign("/home/u/a.txt", "red").has_value());
    REQUIRE(store.delete_tag("urgent").has_value());
    CHECK(store.find_tag("urgent") == nullptr);
    CHECK(store.tag_ids_for("/home/u/a.txt") == std::vector<std::string>{"red"});
    CHECK(store.delete_tag("urgent").error().code == ErrorCode::NotFound);
    // Built-ins may be deleted too.
    REQUIRE(store.delete_tag("red").has_value());
    CHECK(store.tagged_path_count() == 0);
}

TEST_CASE("TagStore enforces kMaxTags", "[core][tags]") {
    TagStore store = TagStore::empty();
    for (std::size_t i = 0; i < kMaxTags; ++i) {
        REQUIRE(store.create_tag("t" + std::to_string(i), Rgba8{}).has_value());
    }
    const auto over = store.create_tag("one more", Rgba8{});
    REQUIRE_FALSE(over.has_value());
    CHECK(over.error().code == ErrorCode::InvalidArgument);
}

TEST_CASE("TagStore assignments, toggle and queries", "[core][tags]") {
    TagStore store;
    CHECK(store.assign("", "red").error().code == ErrorCode::InvalidArgument);
    CHECK(store.assign("/a", "nope").error().code == ErrorCode::NotFound);

    // Lexical normalization of absolute paths.
    REQUIRE(store.assign("/home/u//docs/./x.pdf", "red").has_value());
    CHECK(store.has_tag("/home/u/docs/x.pdf", "red"));
    CHECK(store.has_tag("/home/u/docs/sub/../x.pdf", "red"));
    REQUIRE(store.assign("/home/u/docs/x.pdf", "red").has_value()); // idempotent
    CHECK(store.tag_ids_for("/home/u/docs/x.pdf").size() == 1);

    REQUIRE(store.assign("/home/u/docs/x.pdf", "green").has_value());
    REQUIRE(store.assign("/home/u/b", "red").has_value());
    CHECK(store.count_for_tag("red") == 2);
    CHECK(store.count_for_tag("green") == 1);
    CHECK(store.tagged_path_count() == 2);
    CHECK(store.paths_with_tag("red") ==
          std::vector<Path>{Path("/home/u/b"), Path("/home/u/docs/x.pdf")});

    // tags_for follows definition order (red before green) regardless of assignment order.
    REQUIRE(store.assign("/home/u/c", "green").has_value());
    REQUIRE(store.assign("/home/u/c", "red").has_value());
    const auto defs = store.tags_for("/home/u/c");
    REQUIRE(defs.size() == 2);
    CHECK(defs[0].id == "red");
    CHECK(defs[1].id == "green");

    auto t = store.toggle("/home/u/c", "red");
    REQUIRE(t.has_value());
    CHECK_FALSE(*t);
    t = store.toggle("/home/u/c", "red");
    REQUIRE(t.has_value());
    CHECK(*t);
    CHECK(store.toggle("/home/u/c", "nope").error().code == ErrorCode::NotFound);

    REQUIRE(store.unassign("/home/u/c", "red").has_value());
    REQUIRE(store.unassign("/home/u/c", "red").has_value()); // not assigned: no-op
    CHECK(store.unassign("/home/u/c", "nope").error().code == ErrorCode::NotFound);
    REQUIRE(store.unassign("/home/u/c", "green").has_value());
    CHECK(store.tag_ids_for("/home/u/c").empty());

    store.clear_path("/home/u/b");
    CHECK_FALSE(store.has_tag("/home/u/b", "red"));
}

TEST_CASE("TagStore relocate and remove_missing cover descendants", "[core][tags]") {
    TagStore store;
    REQUIRE(store.assign("/p/dir", "red").has_value());
    REQUIRE(store.assign("/p/dir/a.txt", "blue").has_value());
    REQUIRE(store.assign("/p/dir/sub/b.txt", "green").has_value());
    REQUIRE(store.assign("/p/dirx", "gray").has_value()); // sibling with a shared prefix
    REQUIRE(store.assign("/q/new/a.txt", "red").has_value());

    const auto rev = store.revision();
    store.relocate("/p/dir", "/q/new");
    CHECK(store.revision() > rev);
    CHECK(store.has_tag("/q/new", "red"));
    CHECK(store.has_tag("/q/new/sub/b.txt", "green"));
    // Merged with the tags already at the destination.
    CHECK(store.tag_ids_for("/q/new/a.txt") == std::vector<std::string>{"red", "blue"});
    CHECK_FALSE(store.has_tag("/p/dir", "red"));
    CHECK(store.has_tag("/p/dirx", "gray"));

    store.relocate("/q/new/a.txt", "/q/renamed.txt");
    CHECK(store.has_tag("/q/renamed.txt", "blue"));

    const std::vector<Path> gone{"/q/new", "/does/not/matter"};
    store.remove_missing(gone);
    CHECK_FALSE(store.has_tag("/q/new", "red"));
    CHECK_FALSE(store.has_tag("/q/new/sub/b.txt", "green"));
    CHECK(store.has_tag("/q/renamed.txt", "blue"));
    CHECK(store.has_tag("/p/dirx", "gray"));
}

TEST_CASE("Tags JSON round-trip and lenient parsing", "[core][tags]") {
    TagStore store;
    REQUIRE(store.rename_tag("red", "Acil").has_value());
    REQUIRE(store.delete_tag("gray").has_value());
    REQUIRE(store.create_tag("Proje", Rgba8{0x10, 0x20, 0x30, 0x80}, "proje").has_value());
    REQUIRE(store.assign("/home/u/a", "proje").has_value());
    REQUIRE(store.assign("/home/u/a", "red").has_value());
    REQUIRE(store.assign(Path(std::string("/home/u/\xff")), "blue").has_value());

    const auto json = to_json(store);
    REQUIRE(json.has_value());
    CHECK(json->find("\"version\": 1") != std::string::npos);
    CHECK(json->find("\"hex\"") != std::string::npos); // non-UTF-8 path as <bytes>
    const auto back = from_json(*json);
    REQUIRE(back.has_value());
    CHECK(*back == store);
    CHECK(back->find_tag("red")->builtin);
    CHECK_FALSE(back->find_tag("proje")->builtin);
    CHECK(back->find_tag("gray") == nullptr);

    SECTION("missing tags array keeps the defaults; unknown tags are dropped") {
        const auto r = from_json(
            R"({"assignments": [{"path": "/x", "tags": ["red", "ghost"]}, {"path": "", "tags": ["red"]}]})");
        REQUIRE(r.has_value());
        CHECK(r->definitions().size() == 7);
        CHECK(r->tag_ids_for("/x") == std::vector<std::string>{"red"});
        CHECK(r->tagged_path_count() == 1);
    }
    SECTION("invalid tag entries are skipped") {
        const auto r = from_json(
            R"({"tags": [{"id": "a", "name": "A", "color": "nope"},
                         {"id": "b", "name": "B", "color": "#010203"},
                         {"id": "b", "name": "B2", "color": "#010203"},
                         {"name": "no id", "color": "#010203"}]})");
        REQUIRE(r.has_value());
        REQUIRE(r->definitions().size() == 1);
        CHECK(r->definitions()[0].id == "b");
    }
    SECTION("not an object is InvalidArgument") {
        CHECK(from_json("[]").error().code == ErrorCode::InvalidArgument);
        CHECK(from_json("{oops").error().code == ErrorCode::InvalidArgument);
    }
}

TEST_CASE("Tags atomic file I/O and corrupt-file move-aside", "[core][tags]") {
    navigator::test::TempDir tmp;
    const Path file = tags_file(Path(tmp.path()) / "cfg");

    CHECK(load_tags(file).error().code == ErrorCode::NotFound);

    TagStore store;
    REQUIRE(store.assign("/home/u/z", "purple").has_value());
    REQUIRE(save_tags(file, store).has_value());
    const auto loaded = load_tags(file);
    REQUIRE(loaded.has_value());
    CHECK(*loaded == store);
    CHECK((std::filesystem::status(file).permissions() & std::filesystem::perms::group_read) ==
          std::filesystem::perms::none);

    {
        std::ofstream out(file);
        out << "not json";
    }
    const auto bad = load_tags(file);
    REQUIRE_FALSE(bad.has_value());
    CHECK(bad.error().code == ErrorCode::InvalidArgument);
    CHECK(std::filesystem::exists(file.native() + ".bad"));
}

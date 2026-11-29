// tests/core/aliases_test.cpp — navigator::aliases: AliasStore validation, @alias expansion and
// completion, aliases.json I/O, command tokenizing, and address-bar classification.
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include <navigator/aliases.hpp>

#include "temp_dir.hpp"

using namespace navigator;
using namespace navigator::aliases;

namespace {

AliasStore sample() {
    AliasStore s;
    REQUIRE(s.set("@proj", "/home/u/Projects/").has_value());
    REQUIRE(s.set("pics", "/home/u/Pictures").has_value());
    REQUIRE(s.set("prod", "/srv/prod").has_value());
    return s;
}

std::vector<std::string> argv(std::string_view in) {
    auto r = tokenize_command(in);
    INFO("input: " << in);
    REQUIRE(r.has_value());
    return *r;
}

} // namespace

TEST_CASE("AliasStore set / lookup / remove validation", "[core][aliases]") {
    AliasStore s = sample();
    REQUIRE(s.all().size() == 3);
    // Sorted by name.
    CHECK(s.all()[0].name == "pics");
    CHECK(s.all()[1].name == "prod");
    CHECK(s.all()[2].name == "proj");
    CHECK(s.lookup("proj") == Path("/home/u/Projects"));
    CHECK(s.lookup("@proj") == Path("/home/u/Projects"));
    CHECK_FALSE(s.lookup("PROJ").has_value());

    // Update in place.
    REQUIRE(s.set(" proj ", "/data/p").has_value());
    CHECK(s.all().size() == 3);
    CHECK(s.lookup("proj") == Path("/data/p"));

    CHECK(s.set("", "/x").error().code == ErrorCode::InvalidArgument);
    CHECK(s.set("@", "/x").error().code == ErrorCode::InvalidArgument);
    CHECK(s.set("a/b", "/x").error().code == ErrorCode::InvalidArgument);
    CHECK(s.set("a b", "/x").error().code == ErrorCode::InvalidArgument);
    CHECK(s.set(std::string("a\0b", 3), "/x").error().code == ErrorCode::InvalidArgument);
    CHECK(s.set("rel", "relative/path").error().code == ErrorCode::InvalidArgument);
    REQUIRE(s.set("türkçe", "/home/u/Belgeler").has_value());

    CHECK(s.remove("@pics"));
    CHECK_FALSE(s.remove("pics"));
    s.clear();
    CHECK(s.all().empty());

    AliasStore full;
    for (std::size_t i = 0; i < kMaxAliases; ++i) {
        REQUIRE(full.set("a" + std::to_string(i), "/x").has_value());
    }
    CHECK(full.set("overflow", "/x").error().code == ErrorCode::InvalidArgument);
    REQUIRE(full.set("a0", "/y").has_value()); // updating an existing one still works
}

TEST_CASE("resolve_alias_path and complete", "[core][aliases]") {
    const AliasStore s = sample();
    CHECK(s.resolve_alias_path("@proj") == Path("/home/u/Projects"));
    CHECK(s.resolve_alias_path("@proj/") == Path("/home/u/Projects"));
    CHECK(s.resolve_alias_path("  @proj/navigator/src/ ") ==
          Path("/home/u/Projects/navigator/src"));
    CHECK(s.resolve_alias_path("@proj/a/../b") == Path("/home/u/Projects/b"));
    CHECK_FALSE(s.resolve_alias_path("@nope/x").has_value());
    CHECK_FALSE(s.resolve_alias_path("proj").has_value());
    CHECK_FALSE(s.resolve_alias_path("@").has_value());

    const auto all = s.complete("@");
    REQUIRE(all.size() == 3);
    CHECK(all[0].text == "@pics/");
    const auto pr = s.complete("@PR");
    REQUIRE(pr.size() == 2);
    CHECK(pr[0].name == "prod");
    CHECK(pr[1].name == "proj");
    CHECK(pr[1].text == "@proj/");
    CHECK(pr[1].target == Path("/home/u/Projects"));
    CHECK(s.complete("@pr", 1).size() == 1);
    CHECK(s.complete("@proj/").empty());
    CHECK(s.complete("proj").empty());
    CHECK(s.complete("@zzz").empty());
}

TEST_CASE("aliases JSON and atomic file I/O", "[core][aliases]") {
    AliasStore s = sample();
    REQUIRE(s.set("raw", Path(std::string("/data/\xfe"))).has_value());
    const auto json = to_json(s);
    REQUIRE(json.has_value());
    const auto back = from_json(*json);
    REQUIRE(back.has_value());
    CHECK(*back == s);

    const auto lenient = from_json(R"({"aliases": [
        {"name": "ok", "target": "/ok"}, {"name": "ok", "target": "/second"},
        {"name": "bad name", "target": "/x"}, {"name": "rel", "target": "rel"},
        {"target": "/no-name"}, 7]})");
    REQUIRE(lenient.has_value());
    REQUIRE(lenient->all().size() == 1);
    CHECK(lenient->lookup("ok") == Path("/ok"));
    CHECK(from_json("{}")->all().empty());
    CHECK(from_json("\"x\"").error().code == ErrorCode::InvalidArgument);

    navigator::test::TempDir tmp;
    const Path file = aliases_file(tmp.path());
    CHECK(load_aliases(file).error().code == ErrorCode::NotFound);
    REQUIRE(save_aliases(file, s).has_value());
    const auto loaded = load_aliases(file);
    REQUIRE(loaded.has_value());
    CHECK(*loaded == s);
    {
        std::ofstream out(file);
        out << "{bad";
    }
    CHECK(load_aliases(file).error().code == ErrorCode::InvalidArgument);
    CHECK(std::filesystem::exists(file.native() + ".bad"));
}

TEST_CASE("tokenize_command quoting rules", "[core][aliases]") {
    CHECK(argv("ls -la") == std::vector<std::string>{"ls", "-la"});
    CHECK(argv("  echo   'a b'  \"c d\" ") == std::vector<std::string>{"echo", "a b", "c d"});
    CHECK(argv("echo 'it'\\''s'") == std::vector<std::string>{"echo", "it's"});
    CHECK(argv(R"(echo "say \"hi\" \$HOME \n")") ==
          std::vector<std::string>{"echo", R"(say "hi" $HOME \n)"});
    CHECK(argv(R"(touch a\ b)") == std::vector<std::string>{"touch", "a b"});
    CHECK(argv("echo '' \"\"") == std::vector<std::string>{"echo", "", ""});
    CHECK(argv("echo $HOME *.txt") == std::vector<std::string>{"echo", "$HOME", "*.txt"});
    CHECK(argv("a\\") == std::vector<std::string>{"a\\"});
    CHECK(argv("a\\\nb") == std::vector<std::string>{"ab"});

    CHECK(tokenize_command("").error().code == ErrorCode::InvalidArgument);
    CHECK(tokenize_command("   ").error().code == ErrorCode::InvalidArgument);
    CHECK(tokenize_command("echo 'open").error().code == ErrorCode::InvalidArgument);
    CHECK(tokenize_command("echo \"open").error().code == ErrorCode::InvalidArgument);
}

TEST_CASE("classify_address_input separates paths, URIs and commands", "[core][aliases]") {
    const AliasStore s = sample();
    const auto kind = [&](std::string_view in, bool commands = true, bool exists = false) {
        return classify_address_input(in, s, commands, exists).kind;
    };

    CHECK(kind("") == AddressInputKind::Empty);
    CHECK(kind(" \t\n") == AddressInputKind::Empty);

    for (const char* uri : {"file:///tmp", "smb://nas/share", "sftp://host/dir", "mtp://phone",
                            "https://example.org", "HTTP://x", "dav+s://h"}) {
        INFO(uri);
        CHECK(kind(uri) == AddressInputKind::Uri);
    }

    const auto alias = classify_address_input("@proj/navigator", s, true);
    CHECK(alias.kind == AddressInputKind::Path);
    CHECK(alias.alias_expanded_path == Path("/home/u/Projects/navigator"));
    CHECK(alias.raw == "@proj/navigator");
    CHECK(alias.command_argv.empty());

    for (const char* p : {"/usr/bin", "~/Downloads", "./x", "../y", "$HOME/a", "%HOME%"}) {
        INFO(p);
        CHECK(kind(p) == AddressInputKind::Path);
    }
    CHECK(kind("Documents", true, true) == AddressInputKind::Path); // exists wins

    const auto cmd = classify_address_input("  git status --short ", s, true);
    CHECK(cmd.kind == AddressInputKind::Command);
    CHECK(cmd.command_argv == std::vector<std::string>{"git", "status", "--short"});
    CHECK(cmd.raw == "  git status --short ");
    CHECK_FALSE(cmd.alias_expanded_path.has_value());

    // Commands disabled, an unknown alias, or an unparsable command fall back to Path.
    CHECK(kind("git status", false) == AddressInputKind::Path);
    CHECK(kind("echo 'oops") == AddressInputKind::Path);
    CHECK(kind("@unknown", false) == AddressInputKind::Path);
    CHECK(kind("c:dir") == AddressInputKind::Command); // no "://": not a URI
}

// tests/ops/archive_create_test.cpp: create_archive() and extract_smart() (src/ops/archive.cpp).
// Temporary fixtures only (S16).
#include <array>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <sys/stat.h>

#include <navigator/archive.hpp>

#include "support.hpp"

namespace {

using navigator::ErrorCode;
using navigator::Path;
using navigator::archive::ArchiveFormat;
using navigator::archive::ArchiveProgress;
using navigator::archive::create_archive;
using navigator::archive::CreateArchiveOptions;
using navigator::archive::extract_smart;
using navigator::ops::test::Fixture;
using navigator::ops::test::part_files;
using navigator::ops::test::present;
using navigator::ops::test::read_file;

struct TarItem {
    std::string name;
    std::string content;
    char type = '0'; // '0' file, '2' symlink, '5' directory
    std::string link;
};

// Minimal USTAR writer for hostile-archive tests (names up to 99 bytes).
void write_tar(const Path& tar_path, const std::vector<TarItem>& items) {
    std::ofstream out(tar_path, std::ios::binary | std::ios::trunc);
    REQUIRE(out.is_open());
    for (const TarItem& it : items) {
        std::array<char, 512> hdr{};
        std::snprintf(hdr.data(), 100, "%s", it.name.c_str());
        std::snprintf(hdr.data() + 100, 8, "%07o", it.type == '5' ? 0755U : 0644U);
        std::snprintf(hdr.data() + 108, 8, "%07o", 0U);
        std::snprintf(hdr.data() + 116, 8, "%07o", 0U);
        const auto size = it.type == '0' ? it.content.size() : std::size_t{0};
        std::snprintf(hdr.data() + 124, 12, "%011lo", static_cast<unsigned long>(size)); // NOLINT
        std::snprintf(hdr.data() + 136, 12, "%011lo", 1700000000UL);
        std::memset(hdr.data() + 148, ' ', 8);
        hdr[156] = it.type;
        std::snprintf(hdr.data() + 157, 100, "%s", it.link.c_str());
        std::memcpy(hdr.data() + 257, "ustar", 6);
        std::memcpy(hdr.data() + 263, "00", 2);
        unsigned sum = 0;
        for (const char c : hdr) {
            sum += static_cast<unsigned char>(c);
        }
        std::snprintf(hdr.data() + 148, 7, "%06o", sum);
        hdr[155] = ' ';
        out.write(hdr.data(), 512);
        if (size > 0) {
            out.write(it.content.data(), static_cast<std::streamsize>(size));
            if (const std::size_t rem = size % 512; rem != 0) {
                const std::array<char, 512> pad{};
                out.write(pad.data(), static_cast<std::streamsize>(512 - rem));
            }
        }
    }
    const std::array<char, 1024> eof{};
    out.write(eof.data(), 1024);
}

void make_project(Fixture& fx) {
    fx.file("src/project/readme.md", "# hello\n");
    fx.file("src/project/data/numbers.csv", "1,2,3\n");
    fx.file("src/project/.secret", "hidden");
    fx.link("src/project/latest", "readme.md");
    REQUIRE(::chmod((fx / "src/project/readme.md").c_str(), 0640) == 0);
}

} // namespace

TEST_CASE("archive create: every format round-trips through extract_smart", "[ops][archive]") {
    if (!navigator::archive::libarchive_available()) {
        SKIP("built without libarchive");
    }
    const auto format = GENERATE(ArchiveFormat::Zip, ArchiveFormat::TarZst, ArchiveFormat::TarGz,
                                 ArchiveFormat::SevenZ);
    INFO("format " << navigator::archive::to_string(format));
    Fixture fx;
    make_project(fx);
    fx.dir("out");
    const Path archive =
        fx / ("out/project" + std::string(navigator::archive::format_extension(format)));
    const std::array sources = {fx / "src/project"};
    CreateArchiveOptions opt;
    opt.format = format;
    opt.compression_level = 6;
    std::vector<ArchiveProgress> seen;
    auto made =
        create_archive(sources, archive, opt, [&](const ArchiveProgress& p) { seen.push_back(p); });
    REQUIRE(made.has_value());
    CHECK(*made == archive);
    CHECK(present(archive));
    CHECK(part_files(fx / "out").empty());
    REQUIRE_FALSE(seen.empty());
    CHECK(seen.back().entries_done == seen.back().entries_total);
    CHECK(seen.back().entries_total == 6); // project, data, numbers.csv, latest, readme, .secret
    CHECK(seen.back().bytes_done == seen.back().bytes_total);

    auto listing = navigator::archive::list_archive_directory(archive, "project");
    REQUIRE(listing.has_value());
    CHECK(listing->size() == 4);

    // One top-level folder: extracted straight into the destination.
    fx.dir("dest");
    auto ex = extract_smart(archive, fx / "dest");
    REQUIRE(ex.has_value());
    CHECK_FALSE(ex->created_subfolder);
    CHECK(ex->output_root == fx / "dest");
    CHECK(read_file(fx / "dest/project/readme.md") == "# hello\n");
    CHECK(read_file(fx / "dest/project/data/numbers.csv") == "1,2,3\n");
    CHECK(read_file(fx / "dest/project/.secret") == "hidden");
    CHECK((navigator::ops::test::lstat_of(fx / "dest/project/readme.md").st_mode & 0777U) == 0640U);
    const auto link_st = navigator::ops::test::lstat_of(fx / "dest/project/latest");
    CHECK(S_ISLNK(link_st.st_mode));

    // Same archive again: the folder name is taken, so a fresh sub-folder is used instead.
    auto again = extract_smart(archive, fx / "dest");
    REQUIRE(again.has_value());
    CHECK(again->created_subfolder);
    CHECK(again->output_root == fx / "dest/project (2)");
    CHECK(read_file(fx / "dest/project (2)/project/readme.md") == "# hello\n");
    CHECK(read_file(fx / "dest/project/readme.md") == "# hello\n"); // untouched
}

TEST_CASE("archive create: several roots extract into a sub-folder", "[ops][archive]") {
    if (!navigator::archive::libarchive_available()) {
        SKIP("built without libarchive");
    }
    Fixture fx;
    const Path a = fx.file("in/a.txt", "A");
    const Path b = fx.file("in/b.txt", "B");
    fx.file("in/.hidden-dir/x", "x");
    const std::array sources = {a, b};
    auto made = create_archive(sources, fx / "loose.tar.gz", {ArchiveFormat::TarGz, -1, true});
    REQUIRE(made.has_value());
    fx.dir("dest");
    auto ex = extract_smart(fx / "loose.tar.gz", fx / "dest");
    REQUIRE(ex.has_value());
    CHECK(ex->created_subfolder);
    CHECK(ex->output_root == fx / "dest/loose");
    CHECK(read_file(fx / "dest/loose/a.txt") == "A");
    CHECK(read_file(fx / "dest/loose/b.txt") == "B");
    CHECK_FALSE(present(fx / "dest/a.txt"));

    // include_hidden = false drops dot-entries below the top level.
    const std::array folder = {fx / "in"};
    auto no_hidden = create_archive(folder, fx / "nohidden.zip", {ArchiveFormat::Zip, -1, false});
    REQUIRE(no_hidden.has_value());
    auto listing = navigator::archive::list_archive_directory(fx / "nohidden.zip", "in");
    REQUIRE(listing.has_value());
    CHECK(listing->size() == 2);
}

TEST_CASE("archive create: refusals, existing targets and cancellation", "[ops][archive]") {
    if (!navigator::archive::libarchive_available()) {
        SKIP("built without libarchive");
    }
    Fixture fx;
    const Path big = fx.file("in/big.bin", std::string(std::size_t{2} * 1024U * 1024U, 'z'));
    const std::array sources = {big};

    SECTION("an existing archive is never overwritten") {
        const Path existing = fx.file("out.zip", "keep me");
        auto r = create_archive(sources, existing);
        REQUIRE_FALSE(r.has_value());
        CHECK(r.error().code == ErrorCode::AlreadyExists);
        CHECK(read_file(existing) == "keep me");
    }
    SECTION("invalid requests") {
        CHECK(create_archive({}, fx / "x.zip").error().code == ErrorCode::InvalidArgument);
        CHECK(create_archive(sources, "rel.zip").error().code == ErrorCode::InvalidArgument);
        const std::array missing = {fx / "in/missing"};
        CHECK(create_archive(missing, fx / "x.zip").error().code == ErrorCode::NotFound);
        CHECK(create_archive(sources, fx / "no/such/dir/x.zip").error().code ==
              ErrorCode::NotFound);
        CHECK_FALSE(present(fx / "x.zip"));
    }
    SECTION("cancellation leaves no archive and no temp file") {
        std::stop_source src;
        auto r = create_archive(
            sources, fx / "out.tar.zst", {ArchiveFormat::TarZst, 1, true},
            [&](const ArchiveProgress& p) {
                if (p.bytes_done > 0) {
                    src.request_stop();
                }
            },
            src.get_token());
        REQUIRE_FALSE(r.has_value());
        CHECK(r.error().code == ErrorCode::Cancelled);
        CHECK_FALSE(present(fx / "out.tar.zst"));
        CHECK(part_files(fx.root()).empty());
    }
}

TEST_CASE("archive smart extract: Zip Slip and link escapes are refused", "[ops][archive]") {
    if (!navigator::archive::libarchive_available()) {
        SKIP("built without libarchive");
    }
    Fixture fx;
    fx.dir("dest");
    const Path tar = fx / "evil.tar";
    write_tar(tar, {
                       {"good.txt", "ok", '0', ""},
                       {"../escape.txt", "bad", '0', ""},
                       {"/abs.txt", "bad", '0', ""},
                       {"out", "", '2', "../../"},
                       {"out/through-link.txt", "bad", '0', ""},
                       {"inner", "", '2', "good.txt"},
                   });
    auto ex = extract_smart(tar, fx / "dest");
    REQUIRE(ex.has_value());
    CHECK(ex->created_subfolder);
    const Path root = fx / "dest/evil";
    CHECK(ex->output_root == root);
    CHECK(read_file(root / "good.txt") == "ok");
    CHECK_FALSE(present(fx / "escape.txt"));
    CHECK_FALSE(present(fx / "dest/escape.txt"));
    CHECK(read_file(root / "abs.txt") == "bad"); // "/abs.txt" is re-rooted inside, never at "/"
    CHECK_FALSE(present(root / "out"));          // escaping link not created
    CHECK_FALSE(present(fx / "through-link.txt"));
    CHECK(S_ISLNK(navigator::ops::test::lstat_of(root / "inner").st_mode)); // stays inside

    SECTION("errors") {
        CHECK(extract_smart(fx / "missing.zip", fx / "dest").error().code == ErrorCode::NotFound);
        CHECK(extract_smart(tar, "relative").error().code == ErrorCode::InvalidArgument);
        const Path junk = fx.file("junk.zip", "this is not an archive at all");
        CHECK(extract_smart(junk, fx / "dest").error().code == ErrorCode::IoError);
    }
}

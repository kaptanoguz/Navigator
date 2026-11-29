// tests/ops/simple_ops_extra_test.cpp: v0.2.0 quick operations (src/ops/simple_ops.cpp):
// Duplicate, NewFile, FolderWithSelection, CreateSymlink, PasteClipboardAsFile, RotateImage,
// organizer::apply_organizer_plan and IOperationQueue::submit_custom. Temporary fixtures and
// the fixture-local FakeTrash only (S16).
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <jpeglib.h>
#include <png.h>
#include <sys/stat.h>

#include <navigator/ops.hpp>
#include <navigator/organizer.hpp>

#include "support.hpp"

namespace {

using navigator::ErrorCode;
using navigator::Path;
using namespace navigator::ops;       // NOLINT(google-build-using-namespace)
using namespace navigator::ops::test; // NOLINT(google-build-using-namespace)

std::vector<std::uint8_t> bytes_of(std::string_view s) { return {s.begin(), s.end()}; }

void undo(Env& env, const OpResult& forward) {
    auto u = run(env, undo_req(record_of(forward)));
    REQUIRE(u.has_value());
    CHECK(u->failed == 0);
    CHECK(u->changed == 0);
}

// ---- tiny image codecs for the rotation tests ----

struct Rgba {
    std::uint32_t w = 0;
    std::uint32_t h = 0;
    std::vector<std::uint8_t> px; // RGBA
};

void write_png(const Path& p, const Rgba& img) {
    png_image image{};
    image.version = PNG_IMAGE_VERSION;
    image.width = img.w;
    image.height = img.h;
    image.format = PNG_FORMAT_RGBA;
    REQUIRE(png_image_write_to_file(&image, p.c_str(), 0, img.px.data(), 0, nullptr) != 0);
}

Rgba read_png(const Path& p) {
    png_image image{};
    image.version = PNG_IMAGE_VERSION;
    REQUIRE(png_image_begin_read_from_file(&image, p.c_str()) != 0);
    image.format = PNG_FORMAT_RGBA;
    Rgba out{image.width, image.height, {}};
    out.px.resize(PNG_IMAGE_SIZE(image));
    REQUIRE(png_image_finish_read(&image, nullptr, out.px.data(), 0, nullptr) != 0);
    return out;
}

void write_jpeg(const Path& p, std::uint32_t w, std::uint32_t h) {
    std::FILE* f = std::fopen(p.c_str(), "wb");
    REQUIRE(f != nullptr);
    jpeg_compress_struct c{};
    jpeg_error_mgr err{};
    c.err = jpeg_std_error(&err);
    jpeg_create_compress(&c);
    jpeg_stdio_dest(&c, f);
    c.image_width = w;
    c.image_height = h;
    c.input_components = 3;
    c.in_color_space = JCS_RGB;
    jpeg_set_defaults(&c);
    jpeg_set_quality(&c, 95, TRUE);
    jpeg_start_compress(&c, TRUE);
    std::vector<std::uint8_t> row(static_cast<std::size_t>(w) * 3U);
    for (std::uint32_t x = 0; x < w; ++x) { // left half red, right half blue
        const bool left = x < w / 2;
        row[std::size_t{x} * 3U] = left ? 255 : 0;
        row[std::size_t{x} * 3U + 1U] = 0;
        row[std::size_t{x} * 3U + 2U] = left ? 0 : 255;
    }
    while (c.next_scanline < c.image_height) {
        JSAMPROW r = row.data();
        (void)jpeg_write_scanlines(&c, &r, 1);
    }
    jpeg_finish_compress(&c);
    jpeg_destroy_compress(&c);
    (void)std::fclose(f);
}

struct Rgb {
    std::uint32_t w = 0;
    std::uint32_t h = 0;
    std::vector<std::uint8_t> px;
};

Rgb read_jpeg(const Path& p) {
    std::FILE* f = std::fopen(p.c_str(), "rb");
    REQUIRE(f != nullptr);
    jpeg_decompress_struct d{};
    jpeg_error_mgr err{};
    d.err = jpeg_std_error(&err);
    jpeg_create_decompress(&d);
    jpeg_stdio_src(&d, f);
    (void)jpeg_read_header(&d, TRUE);
    d.out_color_space = JCS_RGB;
    (void)jpeg_start_decompress(&d);
    Rgb out{d.output_width, d.output_height, {}};
    out.px.resize(static_cast<std::size_t>(out.w) * out.h * 3U);
    while (d.output_scanline < d.output_height) {
        JSAMPROW r = &out.px[static_cast<std::size_t>(d.output_scanline) * out.w * 3U];
        (void)jpeg_read_scanlines(&d, &r, 1);
    }
    (void)jpeg_finish_decompress(&d);
    jpeg_destroy_decompress(&d);
    (void)std::fclose(f);
    return out;
}

} // namespace

TEST_CASE("quick ops: duplicate uses KeepBoth names and is undoable", "[ops][quick]") {
    Fixture fx;
    Env env(fx);
    const Path a = fx.file("work/a.txt", "alpha");
    const Path d = fx.dir("work/folder");
    fx.file("work/folder/inner.txt", "inner");
    const Path other = fx.file("elsewhere/b.txt", "beta");
    const std::array sources = {a, d, other};
    auto r = duplicate_items(sources, env.engine);
    REQUIRE(r.has_value());
    CHECK(r->done == 3);
    CHECK(read_file(fx / "work/a (2).txt") == "alpha");
    CHECK(read_file(fx / "work/folder (2)/inner.txt") == "inner");
    CHECK(read_file(fx / "elsewhere/b (2).txt") == "beta");
    CHECK(read_file(a) == "alpha");
    REQUIRE(r->record.has_value());
    CHECK(record_of(*r).steps.size() == 3);

    auto again = duplicate_items(std::array{a}, env.engine);
    REQUIRE(again.has_value());
    CHECK(present(fx / "work/a (3).txt"));

    undo(env, *r);
    CHECK_FALSE(present(fx / "work/a (2).txt"));
    CHECK_FALSE(present(fx / "work/folder (2)"));
    CHECK_FALSE(present(fx / "elsewhere/b (2).txt"));
    CHECK(read_file(a) == "alpha");

    CHECK(duplicate_items({}, env.engine).error().code == ErrorCode::InvalidArgument);
}

TEST_CASE("quick ops: new file templates", "[ops][quick]") {
    Fixture fx;
    Env env(fx);
    const Path dir = fx.dir("docs");

    auto txt = create_new_file(dir, "notes.txt", NewFileTemplate::Text, env.engine);
    REQUIRE(txt.has_value());
    CHECK(txt->items.front().destination == dir / "notes.txt");
    CHECK(read_file(dir / "notes.txt").empty());

    auto md = create_new_file(dir, "Plan.md", NewFileTemplate::Markdown, env.engine);
    REQUIRE(md.has_value());
    CHECK(read_file(dir / "Plan.md") == "# Plan\n\n");

    auto sh = create_new_file(dir, "run.sh", NewFileTemplate::ShellScript, env.engine);
    REQUIRE(sh.has_value());
    CHECK(read_file(dir / "run.sh").starts_with("#!/usr/bin/env bash\n"));
    CHECK((lstat_of(dir / "run.sh").st_mode & 0777U) == 0755U);

    // Name taken: never replaced, the next free name is used.
    auto dup = create_new_file(dir, "notes.txt", NewFileTemplate::Empty, env.engine);
    REQUIRE(dup.has_value());
    CHECK(dup->items.front().destination == dir / "notes (2).txt");

    auto deflt = create_new_file(dir, "", NewFileTemplate::Empty, env.engine);
    REQUIRE(deflt.has_value());
    CHECK(deflt->items.front().destination == dir / "New File");

    CHECK(create_new_file(dir, "a/b", NewFileTemplate::Empty, env.engine).error().code ==
          ErrorCode::InvalidArgument);
    CHECK(create_new_file(fx / "missing", "x", NewFileTemplate::Empty, env.engine).error().code ==
          ErrorCode::NotFound);
    CHECK(part_files(dir).empty());

    // Undo moves the new file to the (fixture) trash, never deletes it.
    undo(env, *md);
    CHECK_FALSE(present(dir / "Plan.md"));
    CHECK(env.trash->item_count() == 1);
}

TEST_CASE("quick ops: paste clipboard text and PNG as files", "[ops][quick]") {
    Fixture fx;
    Env env(fx);
    const Path dir = fx.dir("inbox");

    ClipboardFilePayload text;
    text.bytes = bytes_of("hello from the clipboard");
    auto t = paste_clipboard_as_file(dir, text, env.engine);
    REQUIRE(t.has_value());
    CHECK(read_file(dir / "Pasted text.txt") == "hello from the clipboard");

    const Path png = fx / "src.png";
    write_png(png, Rgba{1, 1, {1, 2, 3, 255}});
    ClipboardFilePayload image;
    image.is_png = true;
    image.suggested_name = "screenshot";
    const std::string png_bytes = read_file(png);
    image.bytes.assign(png_bytes.begin(), png_bytes.end());
    auto i = paste_clipboard_as_file(dir, image, env.engine);
    REQUIRE(i.has_value());
    CHECK(i->items.front().destination == dir / "screenshot.png");
    CHECK(read_file(dir / "screenshot.png") == png_bytes);

    ClipboardFilePayload bogus;
    bogus.is_png = true;
    bogus.bytes = bytes_of("not a png");
    CHECK(paste_clipboard_as_file(dir, bogus, env.engine).error().code ==
          ErrorCode::InvalidArgument);
    CHECK(paste_clipboard_as_file(dir, ClipboardFilePayload{}, env.engine).error().code ==
          ErrorCode::InvalidArgument);
    CHECK(part_files(dir).empty());
}

TEST_CASE("quick ops: folder with selection is one undo step", "[ops][quick]") {
    Fixture fx;
    Env env(fx);
    const Path a = fx.file("desk/a.txt", "A");
    const Path b = fx.file("desk/b.txt", "B");
    fx.dir("desk/Group"); // taken: the new folder becomes "Group (2)"
    const std::array sources = {a, b};
    auto r = create_folder_with_selection(fx / "desk", "Group", sources, env.engine);
    REQUIRE(r.has_value());
    CHECK(read_file(fx / "desk/Group (2)/a.txt") == "A");
    CHECK(read_file(fx / "desk/Group (2)/b.txt") == "B");
    CHECK_FALSE(present(a));
    REQUIRE(r->record.has_value());
    CHECK(record_of(*r).kind == OpKind::Move);
    CHECK(record_of(*r).steps.size() == 3); // MakeDirectory + 2 moves
    CHECK(record_of(*r).steps.front().kind == OpKind::MakeDirectory);

    undo(env, *r);
    CHECK(read_file(a) == "A");
    CHECK(read_file(b) == "B");
    CHECK_FALSE(present(fx / "desk/Group (2)")); // empty folder Navigator made: rmdir'ed (S1c)
    CHECK(present(fx / "desk/Group"));

    CHECK(create_folder_with_selection(fx / "desk", "x", {}, env.engine).error().code ==
          ErrorCode::InvalidArgument);
    CHECK(create_folder_with_selection(fx / "desk", "..", sources, env.engine).error().code ==
          ErrorCode::InvalidArgument);
}

TEST_CASE("quick ops: create symlink and undo", "[ops][quick]") {
    Fixture fx;
    Env env(fx);
    const Path target = fx.file("data/report.pdf", "pdf");
    const Path links = fx.dir("links");
    OpRequest req;
    req.kind = OpKind::CreateSymlink;
    req.sources = {target};
    req.destination = links;
    auto r = run(env, req);
    REQUIRE(r.has_value());
    REQUIRE(r->done == 1);
    const auto st = lstat_of(links / "report.pdf");
    CHECK(S_ISLNK(st.st_mode));
    CHECK(std::filesystem::read_symlink(links / "report.pdf") == target);
    undo(env, *r);
    CHECK_FALSE(present(links / "report.pdf"));
    CHECK(read_file(target) == "pdf");
}

TEST_CASE("quick ops: rotate PNG losslessly", "[ops][quick][rotate]") {
    Fixture fx;
    // 3 x 2: pixel (x, y) has R = 10*x + y.
    Rgba img{3, 2, {}};
    for (std::uint32_t y = 0; y < 2; ++y) {
        for (std::uint32_t x = 0; x < 3; ++x) {
            img.px.insert(img.px.end(), {static_cast<std::uint8_t>(10 * x + y), 0, 0, 255});
        }
    }
    const Path p = fx / "pic.png";
    write_png(p, img);
    REQUIRE(::chmod(p.c_str(), 0640) == 0);

    auto cw = rotate_image_file(p, ImageRotation::Clockwise90);
    REQUIRE(cw.has_value());
    CHECK(cw->done == 1);
    const Rgba r = read_png(p);
    REQUIRE(r.w == 2);
    REQUIRE(r.h == 3);
    // Clockwise: destination (row, col) = source (x = row, y = h - 1 - col).
    for (std::uint32_t row = 0; row < 3; ++row) {
        for (std::uint32_t col = 0; col < 2; ++col) {
            CHECK(r.px[(std::size_t{row} * 2U + col) * 4U] == 10 * row + (1 - col));
        }
    }
    CHECK((lstat_of(p).st_mode & 0777U) == 0640U);
    CHECK(part_files(fx.root()).empty());

    auto ccw = rotate_image_file(p, ImageRotation::CounterClockwise90);
    REQUIRE(ccw.has_value());
    CHECK(read_png(p).px == img.px);
}

TEST_CASE("quick ops: rotate JPEG and refuse other files", "[ops][quick][rotate]") {
    Fixture fx;
    const Path p = fx / "photo.jpg";
    write_jpeg(p, 16, 8);
    auto r = rotate_image_file(p, ImageRotation::Clockwise90);
    REQUIRE(r.has_value());
    const Rgb out = read_jpeg(p);
    REQUIRE(out.w == 8);
    REQUIRE(out.h == 16);
    const auto at = [&](std::uint32_t row, std::uint32_t col, int ch) {
        return out
            .px[(static_cast<std::size_t>(row) * out.w + col) * 3U + static_cast<unsigned>(ch)];
    };
    CHECK(at(2, 4, 0) > 200); // left half (red) is now on top
    CHECK(at(2, 4, 2) < 60);
    CHECK(at(13, 4, 2) > 200); // right half (blue) at the bottom
    CHECK(at(13, 4, 0) < 60);

    const Path txt = fx.file("not-an-image.png", "hello");
    CHECK(rotate_image_file(txt, ImageRotation::Clockwise90).error().code ==
          ErrorCode::Unsupported);
    CHECK(read_file(txt) == "hello");
    const Path broken = fx.file("broken.png", std::string("\x89PNG\r\n\x1a\nxxxx", 12));
    CHECK(rotate_image_file(broken, ImageRotation::Clockwise90).error().code ==
          ErrorCode::InvalidArgument);
    CHECK(rotate_image_file(fx / "missing.jpg", ImageRotation::Clockwise90).error().code ==
          ErrorCode::NotFound);
    CHECK(part_files(fx.root()).empty());
}

TEST_CASE("organizer: apply plan as one undoable batch", "[ops][organizer]") {
    using namespace navigator::organizer; // NOLINT(google-build-using-namespace)
    Fixture fx;
    Env env(fx);
    const Path root = fx.dir("Downloads");
    fx.file("Downloads/a.txt", "a");
    fx.file("Downloads/b.txt", "b");
    fx.file("Downloads/c.log", "c");
    fx.file("Downloads/junk.tmp", "j");
    fx.file("Downloads/skip.dat", "s");

    OrganizerPlan plan;
    plan.root = root;
    auto step = [&](ActionKind k, const std::string& src, const std::string& dst) {
        PlanStep s;
        s.action = k;
        s.source = root / src;
        if (!dst.empty()) {
            s.destination = root / dst;
        }
        plan.steps.push_back(s);
    };
    step(ActionKind::MoveToFolder, "a.txt", "Docs/text/a.txt");
    step(ActionKind::MoveToFolder, "b.txt", "Docs/text/b.txt");
    step(ActionKind::Rename, "c.log", "c-old.log");
    step(ActionKind::MoveToTrash, "junk.tmp", "");
    step(ActionKind::MoveToFolder, "skip.dat", "Other/skip.dat");
    plan.steps.back().status = StepStatus::Collision;                   // not Ready: left alone
    step(ActionKind::MoveToFolder, "../escape.txt", "Docs/escape.txt"); // outside root: ignored

    auto r = apply_organizer_plan(plan, env.engine);
    REQUIRE(r.has_value());
    CHECK_FALSE(r->cancelled);
    CHECK(read_file(root / "Docs/text/a.txt") == "a");
    CHECK(read_file(root / "Docs/text/b.txt") == "b");
    CHECK(read_file(root / "c-old.log") == "c");
    CHECK_FALSE(present(root / "junk.tmp"));
    CHECK(read_file(root / "skip.dat") == "s");
    CHECK_FALSE(present(root / "Other"));
    REQUIRE(r->record.has_value());
    CHECK(record_of(*r).destination == root);
    // Docs, Docs/text, 2 moves, 1 rename, 1 trash.
    CHECK(record_of(*r).steps.size() == 6);

    undo(env, *r);
    CHECK(read_file(root / "a.txt") == "a");
    CHECK(read_file(root / "b.txt") == "b");
    CHECK(read_file(root / "c.log") == "c");
    CHECK(read_file(root / "junk.tmp") == "j");
    CHECK_FALSE(present(root / "Docs"));
}

TEST_CASE("queue: submit_custom runs a composite operation", "[ops][quick][queue]") {
    Fixture fx;
    Env env(fx);
    const Path a = fx.file("q/a.txt", "A");
    QueueOptions qo;
    qo.engine = env.engine;
    auto queue = create_operation_queue(qo);
    REQUIRE(queue.has_value());
    const Path parent = fx / "q";
    const std::vector<Path> affected = {a};
    auto id = (*queue)->submit_custom(
        OpKind::Move, affected, parent,
        [parent, a](const EngineOptions& eo, const ConflictResolver& res, const ProgressSink& ps,
                    const std::stop_token& st) {
            return create_folder_with_selection(parent, "Bundle", std::array{a}, eo, res, ps, st);
        });
    REQUIRE(id.has_value());
    std::shared_ptr<const OpResult> result;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!result && std::chrono::steady_clock::now() < deadline) {
        std::vector<OpEvent> events;
        (void)(*queue)->poll(events);
        for (const OpEvent& ev : events) {
            CHECK(ev.op == *id);
            if (ev.type == OpEvent::Type::Finished) {
                result = ev.result;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    REQUIRE(result != nullptr);
    CHECK(result->id == *id);
    CHECK(result->kind == OpKind::Move);
    CHECK(read_file(fx / "q/Bundle/a.txt") == "A");
    REQUIRE(result->record.has_value());
    CHECK(record_of(*result).steps.size() == 2);

    CHECK_FALSE((*queue)->submit_custom(OpKind::Move, {}, {}, {}).has_value());
    (*queue)->shutdown();
}

// tests/platform/file_props_test.cpp: src/platform/file_props.cpp (read_file_properties,
// apply_posix_mode, find_locking_processes). TempDir fixtures only; no root required.
#include <filesystem>
#include <fstream>
#include <stop_token>
#include <string>

#include <catch2/catch_test_macros.hpp>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <navigator/properties.hpp>

#include "test_support.hpp"

namespace {

using navigator::ErrorCode;
using navigator::Path;
using navigator::platform_test::TempDir;
using namespace navigator::properties; // NOLINT(google-build-using-namespace)

void write(const Path& p, const std::string& s) {
    std::filesystem::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << s;
}

mode_t mode_of(const Path& p) {
    struct stat st {};
    REQUIRE(::lstat(p.c_str(), &st) == 0);
    return st.st_mode & 07777U;
}

class OpenFd {
public:
    OpenFd(const Path& p, int flags) : fd_(::open(p.c_str(), flags | O_CLOEXEC)) {
        REQUIRE(fd_ >= 0);
    }
    OpenFd(const OpenFd&) = delete;
    OpenFd& operator=(const OpenFd&) = delete;
    OpenFd(OpenFd&&) = delete;
    OpenFd& operator=(OpenFd&&) = delete;
    ~OpenFd() { ::close(fd_); }
    [[nodiscard]] int get() const noexcept { return fd_; }

private:
    int fd_;
};

} // namespace

TEST_CASE("file props: metadata of files, folders and links", "[platform][properties]") {
    const TempDir tmp;
    const Path file = tmp.path() / "notes.txt";
    write(file, "hello world");
    REQUIRE(::chmod(file.c_str(), 0640) == 0);
    REQUIRE(::link(file.c_str(), (tmp.path() / "hard").c_str()) == 0);

    auto p = read_file_properties(file);
    REQUIRE(p.has_value());
    CHECK(p->path == file);
    CHECK(p->name == "notes.txt");
    CHECK(p->kind == navigator::fs::EntryKind::File);
    CHECK(p->size == 11);
    CHECK(p->hardlink_count == 2);
    CHECK(p->mode.bits == 0640U);
    CHECK(format_symbolic_mode(p->mode) == "rw-r-----");
    CHECK(p->uid == ::getuid());
    CHECK_FALSE(p->owner_name.empty());
    CHECK_FALSE(p->group_name.empty());
    CHECK(p->mime_type == "text/plain");
    CHECK(p->can_chmod);
    CHECK(p->mtime != navigator::Timestamp{});
    struct stat st {};
    REQUIRE(::stat(file.c_str(), &st) == 0);
    CHECK(p->id.inode == st.st_ino);
    CHECK(p->id.device == st.st_dev);

    const Path link = tmp.path() / "link";
    REQUIRE(::symlink("notes.txt", link.c_str()) == 0);
    auto l = read_file_properties(link);
    REQUIRE(l.has_value());
    CHECK(l->kind == navigator::fs::EntryKind::Symlink);
    CHECK(l->symlink_target == Path("notes.txt"));
    CHECK(l->target_kind == navigator::fs::EntryKind::File);
    CHECK_FALSE(l->dangling_symlink);
    CHECK_FALSE(l->can_chmod);
    auto followed = read_file_properties(link, true);
    REQUIRE(followed.has_value());
    CHECK(followed->kind == navigator::fs::EntryKind::File);
    CHECK(followed->size == 11);

    const Path dangling = tmp.path() / "dangling";
    REQUIRE(::symlink("missing-target", dangling.c_str()) == 0);
    auto d = read_file_properties(dangling);
    REQUIRE(d.has_value());
    CHECK(d->dangling_symlink);

    auto dir = read_file_properties(tmp.path());
    REQUIRE(dir.has_value());
    CHECK(dir->kind == navigator::fs::EntryKind::Directory);

    CHECK(read_file_properties("relative").error().code == ErrorCode::InvalidArgument);
    CHECK(read_file_properties(tmp.path() / "nope").error().code == ErrorCode::NotFound);
}

TEST_CASE("file props: chmod single and recursive", "[platform][properties]") {
    const TempDir tmp;
    const Path root = tmp.path() / "tree";
    write(root / "a.txt", "a");
    write(root / "sub/b.txt", "b");
    REQUIRE(::symlink("/etc/hostname", (root / "outside-link").c_str()) == 0);

    REQUIRE(apply_posix_mode(root / "a.txt", PosixMode{0600U}).has_value());
    CHECK(mode_of(root / "a.txt") == 0600U);

    auto parsed = parse_octal_mode("0750");
    REQUIRE(parsed.has_value());
    const PosixMode parsed_mode = parsed.value_or(PosixMode{});
    REQUIRE(apply_posix_mode(root, parsed_mode, true).has_value());
    CHECK(mode_of(root) == 0750U);
    CHECK(mode_of(root / "sub") == 0750U);
    CHECK(mode_of(root / "sub/b.txt") == 0750U);
    CHECK(mode_of(root / "a.txt") == 0750U);
    // The link was not followed: /etc/hostname keeps its own mode (we could not change it anyway).

    // Removing x from folders still reaches every child (children first).
    REQUIRE(apply_posix_mode(root, PosixMode{0600U}, true).has_value());
    CHECK(mode_of(root) == 0600U);
    REQUIRE(::chmod(root.c_str(), 0700) == 0);
    CHECK(mode_of(root / "sub") == 0600U);
    REQUIRE(::chmod((root / "sub").c_str(), 0700) == 0);
    CHECK(mode_of(root / "sub/b.txt") == 0600U);

    PosixMode m{0644U};
    m.set_bit(PosixMode::kOwnerExec, true);
    CHECK(format_octal_mode(m) == "0744");
    std::stop_source src;
    src.request_stop();
    CHECK(apply_posix_mode(root, m, true, src.get_token()).error().code == ErrorCode::Cancelled);
    CHECK(apply_posix_mode(root, PosixMode{010000U}).error().code == ErrorCode::InvalidArgument);
    CHECK(apply_posix_mode(tmp.path() / "missing", m).error().code == ErrorCode::NotFound);
}

TEST_CASE("file props: this process is found holding a file open", "[platform][properties]") {
    const TempDir tmp;
    const Path file = tmp.path() / "held.bin";
    write(file, "data");
    const Path other = tmp.path() / "dir/other.txt";
    write(other, "x");

    {
        const OpenFd rd(file, O_RDONLY);
        auto lockers = find_locking_processes(file);
        REQUIRE(lockers.has_value());
        bool mine = false;
        for (const LockerProcess& lp : *lockers) {
            if (lp.pid == ::getpid() && lp.fd == rd.get()) {
                mine = true;
                CHECK_FALSE(lp.writable);
                CHECK_FALSE(lp.name.empty());
                CHECK_FALSE(lp.cmdline.empty());
                CHECK_FALSE(lp.user.empty());
            }
        }
        CHECK(mine);
    }
    {
        const OpenFd wr(other, O_WRONLY);
        auto by_dir = find_locking_processes(tmp.path() / "dir");
        REQUIRE(by_dir.has_value());
        bool mine = false;
        for (const LockerProcess& lp : *by_dir) {
            if (lp.pid == ::getpid() && lp.fd == wr.get()) {
                mine = true;
                CHECK(lp.writable);
            }
        }
        CHECK(mine);
    }
    auto none = find_locking_processes(file);
    REQUIRE(none.has_value());
    for (const LockerProcess& lp : *none) {
        CHECK(lp.pid != ::getpid());
    }
    CHECK(find_locking_processes(tmp.path() / "missing").error().code == ErrorCode::NotFound);
    std::stop_source src;
    src.request_stop();
    CHECK(find_locking_processes(file, src.get_token()).error().code == ErrorCode::Cancelled);
}

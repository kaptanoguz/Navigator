// tests/platform/desktop_actions_test.cpp: src/platform/desktop_actions.cpp. The wallpaper
// tests use a fake IProcessRunner (no gsettings / plasma / xfconf is ever run, so the real
// desktop is never touched); the address-command test starts one harmless program (touch) in a
// TempDir through the real launcher to prove argv reaches execvp verbatim (no shell).
#include <chrono>
#include <deque>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include <navigator/platform.hpp>

#include "test_support.hpp"

namespace {

using navigator::ErrorCode;
using navigator::Path;
using navigator::Result;
using navigator::platform_test::TempDir;
using namespace navigator::platform; // NOLINT(google-build-using-namespace)

class FakeRunner final : public IProcessRunner {
public:
    Result<ProcessResult> run(const ProcessRequest& request, std::stop_token /*stop*/) override {
        calls.push_back(request.argv);
        if (missing.contains(request.argv.front())) {
            return navigator::fail(ErrorCode::NotFound, "not found");
        }
        ProcessResult r;
        r.exit_code = 0;
        if (!script.empty()) {
            r = script.front();
            script.pop_front();
        }
        return r;
    }
    std::vector<std::vector<std::string>> calls;
    std::deque<ProcessResult> script;
    std::set<std::string> missing;
};

class FakeLauncher final : public IAppLauncher {
public:
    Result<void> launch(const LaunchRequest& request) override {
        requests.push_back(request);
        return navigator::ok();
    }
    std::vector<LaunchRequest> requests;
};

Path make_image(const TempDir& tmp, const std::string& name) {
    const Path p = tmp.path() / name;
    std::ofstream(p, std::ios::binary) << "img";
    return p;
}

} // namespace

TEST_CASE("desktop: environment detection", "[platform][desktop_actions]") {
    CHECK(detect_desktop_environment("GNOME") == DesktopEnvironment::Gnome);
    CHECK(detect_desktop_environment("ubuntu:GNOME") == DesktopEnvironment::Gnome);
    CHECK(detect_desktop_environment("X-Cinnamon") == DesktopEnvironment::Cinnamon);
    CHECK(detect_desktop_environment("KDE") == DesktopEnvironment::Kde);
    CHECK(detect_desktop_environment("XFCE") == DesktopEnvironment::Xfce);
    CHECK(detect_desktop_environment("MATE") == DesktopEnvironment::Mate);
    CHECK(detect_desktop_environment("Budgie:GNOME") == DesktopEnvironment::Gnome);
    CHECK(detect_desktop_environment("", "cinnamon") == DesktopEnvironment::Cinnamon);
    CHECK(detect_desktop_environment("", "/usr/share/xsessions/plasma.desktop") ==
          DesktopEnvironment::Kde);
    CHECK(detect_desktop_environment("Hyprland", "") == DesktopEnvironment::Unknown);
    CHECK(to_string(DesktopEnvironment::Xfce) == "xfce");
}

TEST_CASE("desktop: wallpaper argv per desktop", "[platform][desktop_actions]") {
    const TempDir tmp;
    const Path img = make_image(tmp, "my photo; $(rm -rf ~).jpg");
    const std::string uri_tail = "my%20photo%3B%20%24%28rm%20-rf%20~%29.jpg";

    SECTION("GNOME sets light and dark keys with a file URI") {
        FakeRunner r;
        REQUIRE(set_desktop_wallpaper(img, r, DesktopEnvironment::Gnome).has_value());
        REQUIRE(r.calls.size() == 2);
        CHECK(r.calls[0][0] == "gsettings");
        CHECK(r.calls[0][2] == "org.gnome.desktop.background");
        CHECK(r.calls[0][3] == "picture-uri");
        CHECK(r.calls[0][4].starts_with("file:///"));
        CHECK(r.calls[0][4].ends_with(uri_tail));
        CHECK(r.calls[1][3] == "picture-uri-dark");
    }
    SECTION("Cinnamon and MATE") {
        FakeRunner c;
        REQUIRE(set_desktop_wallpaper(img, c, DesktopEnvironment::Cinnamon).has_value());
        REQUIRE(c.calls.size() == 1);
        CHECK(c.calls[0][2] == "org.cinnamon.desktop.background");
        FakeRunner m;
        REQUIRE(set_desktop_wallpaper(img, m, DesktopEnvironment::Mate).has_value());
        CHECK(m.calls[0][4] == img.native()); // a plain path, one argv element
    }
    SECTION("KDE falls back to qdbus when plasma-apply-wallpaperimage is missing") {
        FakeRunner k;
        k.missing = {"plasma-apply-wallpaperimage"};
        REQUIRE(set_desktop_wallpaper(img, k, DesktopEnvironment::Kde).has_value());
        REQUIRE(k.calls.size() == 2);
        CHECK(k.calls[1][0] == "qdbus");
        CHECK(k.calls[1][3] == "org.kde.PlasmaShell.evaluateScript");
        CHECK(k.calls[1][4].find(uri_tail) != std::string::npos);
        FakeRunner direct;
        REQUIRE(set_desktop_wallpaper(img, direct, DesktopEnvironment::Kde).has_value());
        REQUIRE(direct.calls.size() == 1);
        CHECK(direct.calls[0] ==
              std::vector<std::string>{"plasma-apply-wallpaperimage", img.native()});
    }
    SECTION("XFCE sets every listed last-image property") {
        FakeRunner x;
        ProcessResult listing;
        listing.exit_code = 0;
        listing.stdout_text = "/backdrop/screen0/monitor0/workspace0/last-image\n"
                              "/backdrop/screen0/monitorHDMI-1/workspace0/last-image\n"
                              "/backdrop/screen0/monitor0/workspace0/image-style\n";
        x.script.push_back(listing);
        REQUIRE(set_desktop_wallpaper(img, x, DesktopEnvironment::Xfce).has_value());
        REQUIRE(x.calls.size() == 3);
        CHECK(x.calls[1][4] == "/backdrop/screen0/monitor0/workspace0/last-image");
        CHECK(x.calls[2][4] == "/backdrop/screen0/monitorHDMI-1/workspace0/last-image");
        CHECK(x.calls[2][6] == img.native());
    }
    SECTION("tool failure and unknown desktops") {
        FakeRunner bad;
        ProcessResult failed;
        failed.exit_code = 1;
        failed.stderr_text = "No such schema";
        bad.script.push_back(failed);
        auto r = set_desktop_wallpaper(img, bad, DesktopEnvironment::Cinnamon);
        REQUIRE_FALSE(r.has_value());
        CHECK(r.error().code == ErrorCode::PlatformError);
        CHECK(r.error().message.find("No such schema") != std::string::npos);

        FakeRunner none;
        none.missing = {"gsettings"};
        CHECK(set_desktop_wallpaper(img, none, DesktopEnvironment::Unknown).error().code ==
              ErrorCode::Unsupported);
    }
    SECTION("invalid images are refused before any tool runs") {
        FakeRunner r;
        CHECK(set_desktop_wallpaper("rel.jpg", r, DesktopEnvironment::Gnome).error().code ==
              ErrorCode::InvalidArgument);
        CHECK(set_desktop_wallpaper(tmp.path() / "missing.jpg", r, DesktopEnvironment::Gnome)
                  .error()
                  .code == ErrorCode::NotFound);
        CHECK(set_desktop_wallpaper(tmp.path(), r, DesktopEnvironment::Gnome).error().code ==
              ErrorCode::InvalidArgument);
        CHECK(r.calls.empty());
    }
}

TEST_CASE("desktop: address-bar commands go to the launcher verbatim",
          "[platform][desktop_actions]") {
    const TempDir tmp;
    FakeLauncher fake;
    const std::vector<std::string> argv = {"grep", "-r", "a; rm -rf ~", "."};
    REQUIRE(run_address_command(argv, tmp.path(), fake).has_value());
    REQUIRE(fake.requests.size() == 1);
    CHECK(fake.requests[0].argv == argv);
    CHECK(fake.requests[0].working_dir == tmp.path());

    CHECK(run_address_command(std::vector<std::string>{}, tmp.path(), fake).error().code ==
          ErrorCode::InvalidArgument);
    CHECK(run_address_command(std::vector<std::string>{""}, tmp.path(), fake).error().code ==
          ErrorCode::InvalidArgument);
    const std::vector<std::string> nul = {"echo", std::string("a\0b", 3)};
    CHECK(run_address_command(nul, tmp.path(), fake).error().code == ErrorCode::InvalidArgument);
    CHECK(run_address_command(argv, "relative", fake).error().code == ErrorCode::InvalidArgument);
    CHECK(run_address_command(argv, tmp.path() / "missing", fake).error().code ==
          ErrorCode::NotFound);
    CHECK(fake.requests.size() == 1);
}

TEST_CASE("desktop: real launcher runs argv without a shell", "[platform][desktop_actions]") {
    const TempDir tmp;
    const std::string odd = "x; touch injected";
    const std::vector<std::string> argv = {"touch", odd};
    REQUIRE(run_address_command(argv, tmp.path()).has_value());
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!std::filesystem::exists(tmp.path() / odd) &&
           std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(std::filesystem::exists(tmp.path() / odd)); // one file, literally named
    CHECK_FALSE(std::filesystem::exists(tmp.path() / "injected"));
}

// src/platform/desktop_actions.cpp: navigator/platform.hpp "v0.2.0 Desktop Actions".
//
// Wallpaper: the desktop is detected from XDG_CURRENT_DESKTOP / DESKTOP_SESSION and the matching
// settings tool is run through IProcessRunner with a fixed argv (never a shell; the image path
// is one argv element, so quotes, spaces, '$' or ';' in it are inert):
//   GNOME     gsettings set org.gnome.desktop.background picture-uri[-dark] file://...
//   Cinnamon  gsettings set org.cinnamon.desktop.background picture-uri file://...
//   MATE      gsettings set org.mate.background picture-filename /path
//   KDE       plasma-apply-wallpaperimage /path, else qdbus org.kde.plasmashell evaluateScript
//             (the path is embedded as an escaped JavaScript string literal)
//   XFCE      xfconf-query -c xfce4-desktop: every ".../last-image" property is set
//   Unknown   GNOME's keys are tried (many GNOME-based sessions report odd names)
// Address-bar commands: argv goes verbatim to IAppLauncher (fork + execvp in the default
// launcher), started detached in `working_dir`. Nothing is ever passed to "sh -c".
//
// Thread-safety: no shared mutable state except the lazily created default runner / launcher
// (function-local statics, initialised thread-safely). Wallpaper calls block on child processes.
#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <sys/stat.h>

#include <navigator/platform.hpp>

#include "errno_util.hpp"

namespace navigator::platform {
namespace {

using namespace std::chrono_literals;

[[nodiscard]] std::string lower(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

[[nodiscard]] DesktopEnvironment from_token(std::string_view token) noexcept {
    const std::string t = lower(token);
    if (t == "x-cinnamon" || t == "cinnamon") {
        return DesktopEnvironment::Cinnamon;
    }
    if (t == "kde" || t == "plasma" || t == "plasmawayland" || t == "plasmax11") {
        return DesktopEnvironment::Kde;
    }
    if (t == "xfce" || t == "xfce4" || t == "xubuntu") {
        return DesktopEnvironment::Xfce;
    }
    if (t == "mate") {
        return DesktopEnvironment::Mate;
    }
    if (t == "gnome" || t == "gnome-classic" || t == "gnome-xorg" || t == "ubuntu" ||
        t == "unity" || t == "pop" || t == "budgie" || t == "budgie-desktop" || t == "zorin") {
        return DesktopEnvironment::Gnome;
    }
    return DesktopEnvironment::Unknown;
}

// "file://" URI with RFC 3986 percent-encoding of everything but unreserved bytes and '/'.
[[nodiscard]] std::string file_uri(const Path& path) {
    static constexpr std::string_view kHex = "0123456789ABCDEF";
    std::string out = "file://";
    for (const char ch : path.native()) {
        const auto c = static_cast<unsigned char>(ch);
        if (std::isalnum(c) != 0 || c == '/' || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(ch);
        } else {
            out.push_back('%');
            out.push_back(kHex[c >> 4U]);
            out.push_back(kHex[c & 0x0FU]);
        }
    }
    return out;
}

// JavaScript string literal for KDE's evaluateScript (no code can break out of the quotes).
[[nodiscard]] std::string js_string(std::string_view s) {
    std::string out = "\"";
    for (const char ch : s) {
        const auto c = static_cast<unsigned char>(ch);
        if (ch == '"' || ch == '\\') {
            out.push_back('\\');
            out.push_back(ch);
        } else if (c < 0x20U || c == 0x7FU || ch == '<' || ch == '>') {
            std::array<char, 8> buf{};
            std::snprintf(buf.data(), buf.size(), "\\u%04x", static_cast<unsigned>(c));
            out.append(buf.data());
        } else {
            out.push_back(ch);
        }
    }
    out.push_back('"');
    return out;
}

[[nodiscard]] Result<ProcessResult> run_tool(IProcessRunner& runner, std::vector<std::string> argv,
                                             const std::stop_token& stop) {
    ProcessRequest req;
    req.argv = std::move(argv);
    req.timeout = 15s;
    req.max_capture_bytes = std::size_t{64} * 1024U;
    return runner.run(req, stop);
}

// Runs one tool and requires exit status 0.
[[nodiscard]] Result<void> run_ok(IProcessRunner& runner, std::vector<std::string> argv,
                                  const std::stop_token& stop) {
    const std::string tool = argv.empty() ? std::string{} : argv.front();
    auto r = run_tool(runner, std::move(argv), stop);
    if (!r) {
        return Unexpected<Error>(r.error());
    }
    if (!r->succeeded()) {
        std::string msg = "wallpaper: " + tool + " failed";
        if (r->timed_out) {
            msg += " (timed out)";
        } else if (!r->stderr_text.empty()) {
            msg += ": " + r->stderr_text.substr(0, 512);
        }
        return fail(ErrorCode::PlatformError, std::move(msg));
    }
    return ok();
}

[[nodiscard]] Result<void> set_gnome(IProcessRunner& runner, const Path& image,
                                     const std::stop_token& stop) {
    const std::string uri = file_uri(image);
    auto light = run_ok(
        runner, {"gsettings", "set", "org.gnome.desktop.background", "picture-uri", uri}, stop);
    if (!light) {
        return light;
    }
    // GNOME >= 42 shows picture-uri-dark in dark mode; older versions lack the key (ignored).
    (void)run_ok(runner,
                 {"gsettings", "set", "org.gnome.desktop.background", "picture-uri-dark", uri},
                 stop);
    return ok();
}

[[nodiscard]] Result<void> set_kde(IProcessRunner& runner, const Path& image,
                                   const std::stop_token& stop) {
    auto direct = run_ok(runner, {"plasma-apply-wallpaperimage", image.native()}, stop);
    if (direct || direct.error().code == ErrorCode::Cancelled) {
        return direct;
    }
    const std::string script =
        "var all = desktops(); for (var i = 0; i < all.length; i++) { var d = all[i]; "
        "d.wallpaperPlugin = \"org.kde.image\"; d.currentConfigGroup = "
        "Array(\"Wallpaper\", \"org.kde.image\", \"General\"); d.writeConfig(\"Image\", " +
        js_string(file_uri(image)) + "); }";
    for (const char* qdbus : {"qdbus", "qdbus6", "qdbus-qt5"}) {
        auto r = run_ok(runner,
                        {qdbus, "org.kde.plasmashell", "/PlasmaShell",
                         "org.kde.PlasmaShell.evaluateScript", script},
                        stop);
        if (r || r.error().code != ErrorCode::NotFound) {
            return r;
        }
    }
    return direct;
}

[[nodiscard]] Result<void> set_xfce(IProcessRunner& runner, const Path& image,
                                    const std::stop_token& stop) {
    auto list = run_tool(runner, {"xfconf-query", "-c", "xfce4-desktop", "-l"}, stop);
    if (!list) {
        return Unexpected<Error>(list.error());
    }
    std::vector<std::string> props;
    if (list->succeeded()) {
        std::string_view text = list->stdout_text;
        while (!text.empty()) {
            const std::size_t nl = text.find('\n');
            std::string_view line = text.substr(0, nl);
            text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) {
                line.remove_suffix(1);
            }
            if (line.starts_with("/backdrop/") && line.ends_with("/last-image")) {
                props.emplace_back(line);
            }
        }
    }
    if (props.empty()) {
        return run_ok(runner,
                      {"xfconf-query", "-c", "xfce4-desktop", "-p",
                       "/backdrop/screen0/monitor0/workspace0/last-image", "-n", "-t", "string",
                       "-s", image.native()},
                      stop);
    }
    for (const std::string& prop : props) {
        auto r =
            run_ok(runner,
                   {"xfconf-query", "-c", "xfce4-desktop", "-p", prop, "-s", image.native()}, stop);
        if (!r) {
            return r;
        }
    }
    return ok();
}

[[nodiscard]] Result<void> check_image(const Path& image_path) {
    if (image_path.empty() || !image_path.is_absolute()) {
        return fail(ErrorCode::InvalidArgument, "wallpaper: image path must be absolute");
    }
    if (image_path.native().find('\0') != std::string::npos) {
        return fail(ErrorCode::InvalidArgument, "wallpaper: NUL in path");
    }
    struct stat st {};
    if (::stat(image_path.c_str(), &st) != 0) {
        return Unexpected<Error>(
            platform_internal::errno_error(errno, "wallpaper: cannot read", image_path));
    }
    if (!S_ISREG(st.st_mode)) {
        return fail(ErrorCode::InvalidArgument, "wallpaper: not a regular file");
    }
    return ok();
}

[[nodiscard]] std::string_view env_or_empty(const char* name) noexcept {
    const char* v = std::getenv(name); // NOLINT(concurrency-mt-unsafe): read-only use
    return v != nullptr ? std::string_view{v} : std::string_view{};
}

} // namespace

DesktopEnvironment detect_desktop_environment(std::string_view xdg_current_desktop,
                                              std::string_view desktop_session) noexcept {
    std::string_view rest = xdg_current_desktop;
    while (!rest.empty()) {
        const std::size_t colon = rest.find(':');
        const std::string_view token = rest.substr(0, colon);
        rest = colon == std::string_view::npos ? std::string_view{} : rest.substr(colon + 1);
        if (const DesktopEnvironment env = from_token(token); env != DesktopEnvironment::Unknown) {
            return env;
        }
    }
    if (!desktop_session.empty()) {
        // DESKTOP_SESSION may be a path to a .desktop session file on some display managers.
        std::string_view s = desktop_session;
        if (const std::size_t slash = s.rfind('/'); slash != std::string_view::npos) {
            s.remove_prefix(slash + 1);
        }
        if (s.ends_with(".desktop")) {
            s.remove_suffix(8);
        }
        return from_token(s);
    }
    return DesktopEnvironment::Unknown;
}

DesktopEnvironment detect_desktop_environment() noexcept {
    return detect_desktop_environment(env_or_empty("XDG_CURRENT_DESKTOP"),
                                      env_or_empty("DESKTOP_SESSION"));
}

Result<void> set_desktop_wallpaper(const Path& image_path, IProcessRunner& runner,
                                   DesktopEnvironment desktop, const std::stop_token& stop) {
    if (auto c = check_image(image_path); !c) {
        return c;
    }
    if (stop.stop_requested()) {
        return fail(ErrorCode::Cancelled, "cancelled");
    }
    const Path image = image_path.lexically_normal();
    switch (desktop) {
    case DesktopEnvironment::Gnome: return set_gnome(runner, image, stop);
    case DesktopEnvironment::Cinnamon:
        return run_ok(
            runner,
            {"gsettings", "set", "org.cinnamon.desktop.background", "picture-uri", file_uri(image)},
            stop);
    case DesktopEnvironment::Mate:
        return run_ok(
            runner, {"gsettings", "set", "org.mate.background", "picture-filename", image.native()},
            stop);
    case DesktopEnvironment::Kde: return set_kde(runner, image, stop);
    case DesktopEnvironment::Xfce: return set_xfce(runner, image, stop);
    case DesktopEnvironment::Unknown: break;
    }
    auto g = set_gnome(runner, image, stop);
    if (!g && g.error().code != ErrorCode::Cancelled) {
        return fail(ErrorCode::Unsupported,
                    "wallpaper: unknown desktop environment (" + g.error().message + ")");
    }
    return g;
}

Result<void> set_desktop_wallpaper(const Path& image_path, const std::stop_token& stop) {
    if (auto c = check_image(image_path); !c) {
        return c;
    }
    static const Result<std::unique_ptr<IProcessRunner>> shared = create_default_process_runner();
    if (!shared) {
        return Unexpected<Error>(shared.error());
    }
    return set_desktop_wallpaper(image_path, **shared, detect_desktop_environment(), stop);
}

Result<void> run_address_command(Span<const std::string> argv, const Path& working_dir,
                                 IAppLauncher& launcher) {
    if (argv.empty() || argv.front().empty()) {
        return fail(ErrorCode::InvalidArgument, "command: empty command");
    }
    for (const std::string& a : argv) {
        if (a.find('\0') != std::string::npos) {
            return fail(ErrorCode::InvalidArgument, "command: NUL byte in an argument");
        }
    }
    if (working_dir.empty() || !working_dir.is_absolute()) {
        return fail(ErrorCode::InvalidArgument, "command: working folder must be absolute");
    }
    struct stat st {};
    if (::stat(working_dir.c_str(), &st) != 0) {
        return Unexpected<Error>(
            platform_internal::errno_error(errno, "command: cannot open folder", working_dir));
    }
    if (!S_ISDIR(st.st_mode)) {
        return fail(ErrorCode::InvalidArgument, "command: working folder is not a folder");
    }
    LaunchRequest req;
    req.argv.assign(argv.begin(), argv.end());
    req.working_dir = working_dir.lexically_normal();
    return launcher.launch(req);
}

Result<void> run_address_command(Span<const std::string> argv, const Path& working_dir) {
    static const Result<std::unique_ptr<IAppLauncher>> shared = create_default_launcher();
    if (!shared) {
        return Unexpected<Error>(shared.error());
    }
    return run_address_command(argv, working_dir, **shared);
}

} // namespace navigator::platform

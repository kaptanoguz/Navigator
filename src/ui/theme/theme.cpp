// src/ui/theme/theme.cpp — palettes and color math. See theme.hpp.
#include "theme/theme.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

#include <sys/wait.h>
#include <unistd.h>

namespace navigator::ui {
namespace {

Color from_rgba8(appearance::Rgba8 c) noexcept {
    constexpr float inv = 1.0F / 255.0F;
    return Color{static_cast<float>(c.r) * inv, static_cast<float>(c.g) * inv,
                 static_cast<float>(c.b) * inv, static_cast<float>(c.a) * inv};
}

// Dark: classic neutral graphite charcoal without blue/purple/green cast or glow; restrained warm
// stone / champagne-amber accent applied consistently across folders, sidebar, storage and rows.
constexpr Palette kDark{
    .background = rgb(0x121213),
    .background_alt = rgb(0x19191B),
    .surface = rgb(0x19191B),
    .surface_raised = rgb(0x212124),
    .text_primary = rgb(0xECECE8),
    .text_secondary = rgb(0xADADA8),
    .text_muted = rgb(0x8E8E89),
    .accent = rgb(0xD4AE7A),
    .border = rgb(0x2C2C30),
    .shadow = Color{0.0F, 0.0F, 0.0F, 0.55F},
    .keycap_edge = rgb(0x0B0B0C),
    .keycap_border = rgb(0x49494E),
    .keycap_text = rgb(0x9B9B96),
    .row_alt = Color{1.0F, 1.0F, 1.0F, 0.032F},
    .row_hover = Color{1.0F, 1.0F, 1.0F, 0.065F},
    .selection = Color{0.831F, 0.682F, 0.478F, 0.22F},
    .selection_inactive = Color{1.0F, 0.99F, 0.97F, 0.090F},
    .selection_marker = rgb(0xD4AE7A),
    .focus_ring = Color{0.831F, 0.682F, 0.478F, 0.82F},
    .control_hover = Color{1.0F, 1.0F, 1.0F, 0.06F},
    .control_pressed = Color{1.0F, 1.0F, 1.0F, 0.10F},
    .danger = rgb(0xFF8F86),
    .danger_surface = rgb(0x2B1A1C),
    .danger_border = rgb(0x4D2A2E),
    .scrollbar = Color{0.84F, 0.84F, 0.82F, 0.28F},
    .scrollbar_hover = Color{0.84F, 0.84F, 0.82F, 0.50F},
    .icon_folder_back = rgb(0x9A784B),
    .icon_folder_front = rgb(0xCCA56E),
    .icon_page = rgb(0x2E2E32),
    .icon_page_border = rgb(0x7E7E84),
    .tint_image = rgb(0x5EB8A6),
    .tint_audio = rgb(0xD982B2),
    .tint_video = rgb(0xC2956E),
    .tint_archive = rgb(0xDDA955),
    .tint_code = rgb(0x78BA88),
    .tint_document = rgb(0xB8B4AC),
    .tint_pdf = rgb(0xE67067),
    .tint_sheet = rgb(0x64B478),
    .tint_slides = rgb(0xE5935C),
    .tint_program = rgb(0xA6A6AA),
    .on_accent = rgb(0x18140E),
    .warning = rgb(0xE5A93B),
    .match = rgb(0xDEC094),
    .chip = Color{0.831F, 0.682F, 0.478F, 0.16F},
    .chip_text = rgb(0xE2C498),
    .control_border = rgb(0x79797E),
    .backdrop_wash = Color{0.0F, 0.0F, 0.0F, 0.0F},
    .card_bg = rgb(0x1D1D20),
    .divider = Color{1.0F, 1.0F, 1.0F, 0.08F},
    .toolbar_bg = rgb(0x161618),
    .tag_dot_border = Color{1.0F, 1.0F, 1.0F, 0.24F},
    .glass_highlight = Color{1.0F, 1.0F, 1.0F, 0.03F},
    .success = rgb(0x68C482),
    .success_surface = rgb(0x18261D),
};

// Light: cool paper white with Soft-Glass tokens; accent deepened for contrast on white.
constexpr Palette kLight{
    .background = rgb(0xF3F5F8),
    .background_alt = rgb(0xFFFFFF),
    .surface = rgb(0xFFFFFF),
    .surface_raised = rgb(0xFFFFFF),
    .text_primary = rgb(0x15171C),
    .text_secondary = rgb(0x535966),
    .text_muted = rgb(0x676D7A),
    .accent = rgb(0x3F63DB),
    .border = rgb(0xD8DDE6),
    .shadow = Color{0.07F, 0.09F, 0.16F, 0.14F},
    .keycap_edge = rgb(0xC9CED8),
    .keycap_border = rgb(0xB8BEC9),
    .keycap_text = rgb(0x5E6472),
    .row_alt = Color{0.08F, 0.10F, 0.20F, 0.026F},
    .row_hover = Color{0.08F, 0.10F, 0.20F, 0.060F},
    .selection = Color{0.247F, 0.388F, 0.859F, 0.14F},
    .selection_inactive = Color{0.08F, 0.10F, 0.20F, 0.08F},
    .selection_marker = rgb(0x3F63DB),
    .focus_ring = Color{0.247F, 0.388F, 0.859F, 0.85F},
    .control_hover = Color{0.08F, 0.10F, 0.20F, 0.06F},
    .control_pressed = Color{0.08F, 0.10F, 0.20F, 0.11F},
    .danger = rgb(0xC0322B),
    .danger_surface = rgb(0xFDEFEE),
    .danger_border = rgb(0xF2C9C6),
    .scrollbar = Color{0.10F, 0.12F, 0.20F, 0.26F},
    .scrollbar_hover = Color{0.10F, 0.12F, 0.20F, 0.45F},
    .icon_folder_back = rgb(0x5C7FE6),
    .icon_folder_front = rgb(0x8AA6F6),
    .icon_page = rgb(0xFFFFFF),
    .icon_page_border = rgb(0x9DA4B1),
    .tint_image = rgb(0x16958A),
    .tint_audio = rgb(0xC2428C),
    .tint_video = rgb(0x7656D6),
    .tint_archive = rgb(0xB7861A),
    .tint_code = rgb(0x2E9A55),
    .tint_document = rgb(0x4469D8),
    .tint_pdf = rgb(0xD33A31),
    .tint_sheet = rgb(0x22893F),
    .tint_slides = rgb(0xD9692A),
    .tint_program = rgb(0x6B7385),
    .on_accent = rgb(0xFFFFFF),
    .warning = rgb(0xB06F00),
    .match = rgb(0x2C49B8),
    .chip = Color{0.247F, 0.388F, 0.859F, 0.12F},
    .chip_text = rgb(0x2C49B8),
    .control_border = rgb(0x868C99),
    .backdrop_wash = Color{0.247F, 0.388F, 0.859F, 0.045F},
    .card_bg = rgb(0xF7F9FC),
    .divider = Color{0.07F, 0.09F, 0.16F, 0.08F},
    .toolbar_bg = rgb(0xEEF1F6),
    .tag_dot_border = Color{0.0F, 0.0F, 0.0F, 0.18F},
    .glass_highlight = Color{1.0F, 1.0F, 1.0F, 0.72F},
    .success = rgb(0x1A8749),
    .success_surface = rgb(0xEAF7EF),
};

// OLED Black: true black canvas, elevated charcoal panels, cool accent.
constexpr Palette kOledBlack{
    .background = rgb(0x000000),
    .background_alt = rgb(0x0A0C10),
    .surface = rgb(0x0C0E12),
    .surface_raised = rgb(0x161A22),
    .text_primary = rgb(0xF2F4F8),
    .text_secondary = rgb(0xB0B6C4),
    .text_muted = rgb(0x8E95A5),
    .accent = rgb(0x7AA2FF),
    .border = rgb(0x22262F),
    .shadow = Color{0.0F, 0.0F, 0.0F, 0.70F},
    .keycap_edge = rgb(0x050608),
    .keycap_border = rgb(0x3A4150),
    .keycap_text = rgb(0x9AA1B0),
    .row_alt = Color{1.0F, 1.0F, 1.0F, 0.040F},
    .row_hover = Color{1.0F, 1.0F, 1.0F, 0.070F},
    .selection = Color{0.478F, 0.635F, 1.0F, 0.22F},
    .selection_inactive = Color{1.0F, 1.0F, 1.0F, 0.090F},
    .selection_marker = rgb(0x7AA2FF),
    .focus_ring = Color{0.478F, 0.635F, 1.0F, 0.85F},
    .control_hover = Color{1.0F, 1.0F, 1.0F, 0.07F},
    .control_pressed = Color{1.0F, 1.0F, 1.0F, 0.12F},
    .danger = rgb(0xFF8F86),
    .danger_surface = rgb(0x241416),
    .danger_border = rgb(0x4A282C),
    .scrollbar = Color{0.82F, 0.85F, 0.92F, 0.30F},
    .scrollbar_hover = Color{0.82F, 0.85F, 0.92F, 0.52F},
    .icon_folder_back = rgb(0x4A63B8),
    .icon_folder_front = rgb(0x7A96F0),
    .icon_page = rgb(0x1A1E28),
    .icon_page_border = rgb(0x7A8294),
    .tint_image = rgb(0x4CC2B0),
    .tint_audio = rgb(0xE57BB8),
    .tint_video = rgb(0xA88BF0),
    .tint_archive = rgb(0xE0B04E),
    .tint_code = rgb(0x6CC488),
    .tint_document = rgb(0x7FA0F0),
    .tint_pdf = rgb(0xEF6B62),
    .tint_sheet = rgb(0x55B96E),
    .tint_slides = rgb(0xEF925A),
    .tint_program = rgb(0x9AA3B5),
    .on_accent = rgb(0x06080F),
    .warning = rgb(0xE5A93B),
    .match = rgb(0xA8C0FF),
    .chip = Color{0.478F, 0.635F, 1.0F, 0.18F},
    .chip_text = rgb(0xB8CBFF),
    .control_border = rgb(0x757C8E),
    .backdrop_wash = Color{0.478F, 0.635F, 1.0F, 0.04F},
    .card_bg = rgb(0x10141C),
    .divider = Color{1.0F, 1.0F, 1.0F, 0.10F},
    .toolbar_bg = rgb(0x080A0E),
    .tag_dot_border = Color{1.0F, 1.0F, 1.0F, 0.28F},
    .glass_highlight = Color{1.0F, 1.0F, 1.0F, 0.05F},
    .success = rgb(0x52D681),
    .success_surface = rgb(0x0E1E16),
};

// Nord: Polar Night + Frost accents (https://www.nordtheme.com/).
constexpr Palette kNord{
    .background = rgb(0x2E3440),
    .background_alt = rgb(0x3B4252),
    .surface = rgb(0x343B49),
    .surface_raised = rgb(0x3B4252),
    .text_primary = rgb(0xECEFF4),
    .text_secondary = rgb(0xD8DEE9),
    .text_muted = rgb(0xA7B1C5),
    .accent = rgb(0x88C0D0),
    .border = rgb(0x434C5E),
    .shadow = Color{0.05F, 0.07F, 0.10F, 0.50F},
    .keycap_edge = rgb(0x242933),
    .keycap_border = rgb(0x5E6A82),
    .keycap_text = rgb(0xB8C1D4),
    .row_alt = Color{1.0F, 1.0F, 1.0F, 0.035F},
    .row_hover = Color{1.0F, 1.0F, 1.0F, 0.070F},
    .selection = Color{0.533F, 0.753F, 0.816F, 0.22F},
    .selection_inactive = Color{1.0F, 1.0F, 1.0F, 0.090F},
    .selection_marker = rgb(0x88C0D0),
    .focus_ring = Color{0.533F, 0.753F, 0.816F, 0.85F},
    .control_hover = Color{1.0F, 1.0F, 1.0F, 0.07F},
    .control_pressed = Color{1.0F, 1.0F, 1.0F, 0.12F},
    .danger = rgb(0xBF616A),
    .danger_surface = rgb(0x3B2A30),
    .danger_border = rgb(0x5A3A40),
    .scrollbar = Color{0.85F, 0.88F, 0.93F, 0.28F},
    .scrollbar_hover = Color{0.85F, 0.88F, 0.93F, 0.50F},
    .icon_folder_back = rgb(0x5E81AC),
    .icon_folder_front = rgb(0x81A1C1),
    .icon_page = rgb(0x3B4252),
    .icon_page_border = rgb(0x8A94A8),
    .tint_image = rgb(0x8FBCBB),
    .tint_audio = rgb(0xB48EAD),
    .tint_video = rgb(0x81A1C1),
    .tint_archive = rgb(0xEBCB8B),
    .tint_code = rgb(0xA3BE8C),
    .tint_document = rgb(0x88C0D0),
    .tint_pdf = rgb(0xBF616A),
    .tint_sheet = rgb(0xA3BE8C),
    .tint_slides = rgb(0xD08770),
    .tint_program = rgb(0xD8DEE9),
    .on_accent = rgb(0x2E3440),
    .warning = rgb(0xEBCB8B),
    .match = rgb(0xA3D4E0),
    .chip = Color{0.533F, 0.753F, 0.816F, 0.18F},
    .chip_text = rgb(0xA3D4E0),
    .control_border = rgb(0x7B869C),
    .backdrop_wash = Color{0.533F, 0.753F, 0.816F, 0.06F},
    .card_bg = rgb(0x363D4B),
    .divider = Color{1.0F, 1.0F, 1.0F, 0.08F},
    .toolbar_bg = rgb(0x2A303C),
    .tag_dot_border = Color{1.0F, 1.0F, 1.0F, 0.22F},
    .glass_highlight = Color{1.0F, 1.0F, 1.0F, 0.06F},
    .success = rgb(0xA3BE8C),
    .success_surface = rgb(0x2E3A30),
};

// Catppuccin Mocha.
constexpr Palette kCatppuccin{
    .background = rgb(0x1E1E2E),
    .background_alt = rgb(0x181825),
    .surface = rgb(0x313244),
    .surface_raised = rgb(0x45475A),
    .text_primary = rgb(0xCDD6F4),
    .text_secondary = rgb(0xBAC2DE),
    .text_muted = rgb(0xB0B6D2),
    .accent = rgb(0xCBA6F7),
    .border = rgb(0x45475A),
    .shadow = Color{0.04F, 0.04F, 0.08F, 0.55F},
    .keycap_edge = rgb(0x11111B),
    .keycap_border = rgb(0x585B70),
    .keycap_text = rgb(0xBAC2DE),
    .row_alt = Color{1.0F, 1.0F, 1.0F, 0.035F},
    .row_hover = Color{1.0F, 1.0F, 1.0F, 0.070F},
    .selection = Color{0.796F, 0.651F, 0.969F, 0.22F},
    .selection_inactive = Color{1.0F, 1.0F, 1.0F, 0.090F},
    .selection_marker = rgb(0xCBA6F7),
    .focus_ring = Color{0.796F, 0.651F, 0.969F, 0.85F},
    .control_hover = Color{1.0F, 1.0F, 1.0F, 0.07F},
    .control_pressed = Color{1.0F, 1.0F, 1.0F, 0.12F},
    .danger = rgb(0xF38BA8),
    .danger_surface = rgb(0x3A2430),
    .danger_border = rgb(0x5A3544),
    .scrollbar = Color{0.80F, 0.84F, 0.96F, 0.28F},
    .scrollbar_hover = Color{0.80F, 0.84F, 0.96F, 0.50F},
    .icon_folder_back = rgb(0x89B4FA),
    .icon_folder_front = rgb(0xB4BEFE),
    .icon_page = rgb(0x313244),
    .icon_page_border = rgb(0x9399B2),
    .tint_image = rgb(0x94E2D5),
    .tint_audio = rgb(0xF5C2E7),
    .tint_video = rgb(0xCBA6F7),
    .tint_archive = rgb(0xF9E2AF),
    .tint_code = rgb(0xA6E3A1),
    .tint_document = rgb(0x89B4FA),
    .tint_pdf = rgb(0xF38BA8),
    .tint_sheet = rgb(0xA6E3A1),
    .tint_slides = rgb(0xFAB387),
    .tint_program = rgb(0xBAC2DE),
    .on_accent = rgb(0x1E1E2E),
    .warning = rgb(0xF9E2AF),
    .match = rgb(0xD4B8FA),
    .chip = Color{0.796F, 0.651F, 0.969F, 0.18F},
    .chip_text = rgb(0xD4B8FA),
    .control_border = rgb(0x7F849C),
    .backdrop_wash = Color{0.796F, 0.651F, 0.969F, 0.06F},
    .card_bg = rgb(0x2A2B3C),
    .divider = Color{1.0F, 1.0F, 1.0F, 0.08F},
    .toolbar_bg = rgb(0x181825),
    .tag_dot_border = Color{1.0F, 1.0F, 1.0F, 0.22F},
    .glass_highlight = Color{1.0F, 1.0F, 1.0F, 0.06F},
    .success = rgb(0xA6E3A1),
    .success_surface = rgb(0x24322A),
};

// Warm Slate: warm charcoal with amber accent.
constexpr Palette kWarmSlate{
    .background = rgb(0x1A1816),
    .background_alt = rgb(0x24201C),
    .surface = rgb(0x221F1C),
    .surface_raised = rgb(0x2C2824),
    .text_primary = rgb(0xF2EDE6),
    .text_secondary = rgb(0xC4B8A8),
    .text_muted = rgb(0xA39686),
    .accent = rgb(0xE0A45A),
    .border = rgb(0x3A342E),
    .shadow = Color{0.04F, 0.03F, 0.02F, 0.55F},
    .keycap_edge = rgb(0x100E0C),
    .keycap_border = rgb(0x564C42),
    .keycap_text = rgb(0xB8AA98),
    .row_alt = Color{1.0F, 0.96F, 0.90F, 0.035F},
    .row_hover = Color{1.0F, 0.96F, 0.90F, 0.070F},
    .selection = Color{0.878F, 0.643F, 0.353F, 0.22F},
    .selection_inactive = Color{1.0F, 0.96F, 0.90F, 0.090F},
    .selection_marker = rgb(0xE0A45A),
    .focus_ring = Color{0.878F, 0.643F, 0.353F, 0.85F},
    .control_hover = Color{1.0F, 0.96F, 0.90F, 0.07F},
    .control_pressed = Color{1.0F, 0.96F, 0.90F, 0.12F},
    .danger = rgb(0xE07A70),
    .danger_surface = rgb(0x2E1C1A),
    .danger_border = rgb(0x4A2E2A),
    .scrollbar = Color{0.90F, 0.86F, 0.80F, 0.28F},
    .scrollbar_hover = Color{0.90F, 0.86F, 0.80F, 0.50F},
    .icon_folder_back = rgb(0xB88848),
    .icon_folder_front = rgb(0xD4A868),
    .icon_page = rgb(0x2A2622),
    .icon_page_border = rgb(0x9A8E7E),
    .tint_image = rgb(0x6CB8A8),
    .tint_audio = rgb(0xD488B0),
    .tint_video = rgb(0xA888D0),
    .tint_archive = rgb(0xE0A45A),
    .tint_code = rgb(0x7CBC78),
    .tint_document = rgb(0x8AA8D8),
    .tint_pdf = rgb(0xE07A70),
    .tint_sheet = rgb(0x7CBC78),
    .tint_slides = rgb(0xE09860),
    .tint_program = rgb(0xB0A494),
    .on_accent = rgb(0x1A1410),
    .warning = rgb(0xE0A45A),
    .match = rgb(0xF0C078),
    .chip = Color{0.878F, 0.643F, 0.353F, 0.18F},
    .chip_text = rgb(0xF0C078),
    .control_border = rgb(0x8A7E70),
    .backdrop_wash = Color{0.878F, 0.643F, 0.353F, 0.05F},
    .card_bg = rgb(0x26221E),
    .divider = Color{1.0F, 0.96F, 0.90F, 0.08F},
    .toolbar_bg = rgb(0x161410),
    .tag_dot_border = Color{1.0F, 0.96F, 0.90F, 0.22F},
    .glass_highlight = Color{1.0F, 0.98F, 0.94F, 0.05F},
    .success = rgb(0x7CBC78),
    .success_surface = rgb(0x1E2A1C),
};

std::string xdg_config_home() {
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg != nullptr && xdg[0] != '\0') {
        return {xdg};
    }
    if (const char* home = std::getenv("HOME"); home != nullptr && home[0] != '\0') {
        return std::string(home) + "/.config";
    }
    return {};
}

std::string read_file_text(const std::string& path) {
    std::ifstream in(path);
    if (!in) {
        return {};
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

std::string ini_value(std::string_view text, std::string_view key) {
    const std::string needle = std::string(key) + "=";
    std::size_t pos = 0;
    while (pos < text.size()) {
        const std::size_t end = text.find('\n', pos);
        const std::string_view line =
            text.substr(pos, end == std::string_view::npos ? text.size() - pos : end - pos);
        pos = end == std::string_view::npos ? text.size() : end + 1;
        auto trim = [](std::string_view s) {
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front())) != 0) {
                s.remove_prefix(1);
            }
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())) != 0) {
                s.remove_suffix(1);
            }
            return s;
        };
        const std::string_view t = trim(line);
        if (t.empty() || t.front() == '#' || t.front() == '[') {
            continue;
        }
        if (t.starts_with(needle)) {
            return std::string(trim(t.substr(needle.size())));
        }
    }
    return {};
}

std::optional<appearance::Rgba8> gnome_named_accent(std::string_view name) {
    // GNOME 46+ accent-color enum values.
    struct Named {
        const char* id;
        unsigned hex;
    };
    constexpr std::array kNamed{
        Named{"blue", 0x3584E4},   Named{"teal", 0x2190A4},   Named{"green", 0x3A944A},
        Named{"yellow", 0xC88800}, Named{"orange", 0xED5B00}, Named{"red", 0xE62D42},
        Named{"pink", 0xD56199},   Named{"purple", 0x9141AC}, Named{"slate", 0x6F8396},
    };
    std::string n(name);
    while (!n.empty() && (n.front() == '\'' || n.front() == '"')) {
        n.erase(n.begin());
    }
    while (!n.empty() && (n.back() == '\'' || n.back() == '"' || n.back() == '\n')) {
        n.pop_back();
    }
    for (char& c : n) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    for (const Named& e : kNamed) {
        if (n == e.id) {
            return appearance::Rgba8{static_cast<std::uint8_t>((e.hex >> 16U) & 0xFFU),
                                     static_cast<std::uint8_t>((e.hex >> 8U) & 0xFFU),
                                     static_cast<std::uint8_t>(e.hex & 0xFFU), 255};
        }
    }
    return std::nullopt;
}

std::optional<appearance::Rgba8> gsettings_accent() {
    // Safe fork/exec (never sh -c). Best-effort; ignore failures.
    int pipefd[2] = {-1, -1};
    if (pipe(pipefd) != 0) {
        return std::nullopt;
    }
    const pid_t pid = fork();
    if (pid < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        return std::nullopt;
    }
    if (pid == 0) {
        close(pipefd[0]);
        dup2(pipefd[1], STDOUT_FILENO);
        close(pipefd[1]);
        const char* argv[] = {"gsettings", "get", "org.gnome.desktop.interface", "accent-color",
                              nullptr};
        execvp(argv[0], const_cast<char* const*>(argv));
        _exit(127);
    }
    close(pipefd[1]);
    std::string out;
    char buf[128];
    ssize_t n = 0;
    while ((n = read(pipefd[0], buf, sizeof(buf))) > 0) {
        out.append(buf, static_cast<std::size_t>(n));
        if (out.size() > 64) {
            break;
        }
    }
    close(pipefd[0]);
    int status = 0;
    waitpid(pid, &status, 0);
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0 || out.empty()) {
        return std::nullopt;
    }
    return gnome_named_accent(out);
}

std::optional<appearance::Rgba8> accent_from_theme_name(std::string_view theme) {
    std::string lower(theme);
    for (char& c : lower) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    if (lower.find("yaru-blue") != std::string::npos || lower.find("blue") != std::string::npos) {
        return gnome_named_accent("blue");
    }
    if (lower.find("yaru-magenta") != std::string::npos ||
        lower.find("purple") != std::string::npos) {
        return gnome_named_accent("purple");
    }
    if (lower.find("yaru-olive") != std::string::npos || lower.find("green") != std::string::npos) {
        return gnome_named_accent("green");
    }
    if (lower.find("yaru-prussiangreen") != std::string::npos ||
        lower.find("teal") != std::string::npos) {
        return gnome_named_accent("teal");
    }
    if (lower.find("yaru-bark") != std::string::npos || lower.find("orange") != std::string::npos) {
        return gnome_named_accent("orange");
    }
    if (lower.find("yaru-red") != std::string::npos || lower.find("red") != std::string::npos) {
        return gnome_named_accent("red");
    }
    if (lower.find("yaru-sage") != std::string::npos) {
        return gnome_named_accent("green");
    }
    if (lower.find("yaru-viridian") != std::string::npos) {
        return gnome_named_accent("teal");
    }
    if (lower.find("adwaita") != std::string::npos || lower.find("yaru") != std::string::npos) {
        return gnome_named_accent("blue");
    }
    return std::nullopt;
}

} // namespace

float srgb_to_linear(float c) noexcept {
    return c <= 0.04045F ? c / 12.92F : std::pow((c + 0.055F) / 1.055F, 2.4F);
}

float linear_to_srgb(float c) noexcept {
    c = std::clamp(c, 0.0F, 1.0F);
    return c <= 0.0031308F ? c * 12.92F : (1.055F * std::pow(c, 1.0F / 2.4F)) - 0.055F;
}

float relative_luminance(const Color& c) noexcept {
    return (0.2126F * srgb_to_linear(c.r)) + (0.7152F * srgb_to_linear(c.g)) +
           (0.0722F * srgb_to_linear(c.b));
}

float contrast_ratio(const Color& a, const Color& b) noexcept {
    const float la = relative_luminance(a);
    const float lb = relative_luminance(b);
    return (std::max(la, lb) + 0.05F) / (std::min(la, lb) + 0.05F);
}

Color mix(const Color& a, const Color& b, float t) noexcept {
    t = std::clamp(t, 0.0F, 1.0F);
    const auto channel = [t](float x, float y) {
        const float lx = srgb_to_linear(x);
        const float ly = srgb_to_linear(y);
        return linear_to_srgb(lx + ((ly - lx) * t));
    };
    return Color{channel(a.r, b.r), channel(a.g, b.g), channel(a.b, b.b), a.a + ((b.a - a.a) * t)};
}

const Palette& palette(Theme theme) noexcept { return theme == Theme::Light ? kLight : kDark; }

Theme builtin_theme_base(std::string_view theme_id) noexcept {
    if (theme_id == appearance::kBuiltinLightId) {
        return Theme::Light;
    }
    return Theme::Dark;
}

const Palette& builtin_palette(std::string_view theme_id) noexcept {
    if (theme_id == appearance::kBuiltinLightId) {
        return kLight;
    }
    if (theme_id == appearance::kBuiltinBlackId) {
        return kOledBlack;
    }
    if (theme_id == appearance::kBuiltinNordId) {
        return kNord;
    }
    if (theme_id == appearance::kBuiltinCatppuccinId) {
        return kCatppuccin;
    }
    if (theme_id == appearance::kBuiltinSlateId) {
        return kWarmSlate;
    }
    return kDark;
}

Palette apply_accent(Palette p, appearance::Rgba8 accent, Theme base) noexcept {
    p.accent = from_rgba8(accent);
    p.selection_marker = p.accent;
    p.match = base == Theme::Light ? mix(p.accent, rgb(0x000000), 0.18F)
                                   : mix(p.accent, rgb(0xFFFFFF), 0.18F);
    p.chip = p.accent.with_alpha(base == Theme::Light ? 0.14F : 0.18F);
    p.chip_text = base == Theme::Light ? mix(p.accent, rgb(0x000000), 0.22F)
                                       : mix(p.accent, rgb(0xFFFFFF), 0.22F);
    p.selection = p.accent.with_alpha(base == Theme::Light ? 0.14F : 0.22F);
    p.focus_ring = p.accent.with_alpha(0.82F);
    p.icon_folder_back = base == Theme::Light ? mix(p.accent, rgb(0xFFFFFF), 0.15F)
                                              : mix(p.accent, rgb(0x000000), 0.30F);
    p.icon_folder_front = base == Theme::Light ? mix(p.accent, rgb(0xFFFFFF), 0.36F)
                                               : mix(p.accent, rgb(0xFFFFFF), 0.04F);
    p.backdrop_wash = p.accent.with_alpha(base == Theme::Light ? 0.045F : 0.035F);
    // Keep on_accent readable: pick the better of near-black / white (some accents fail both
    // naive luminance thresholds — e.g. vivid magenta).
    {
        const Color dark = rgb(0x101018);
        const Color light = rgb(0xFFFFFF);
        const float cd = contrast_ratio(dark, p.accent);
        const float cl = contrast_ratio(light, p.accent);
        p.on_accent = cd >= cl ? dark : light;
        if (std::max(cd, cl) < 4.5F) {
            // Extreme mid-luminance accents: darken/lighten the fill slightly via on_accent only
            // is impossible; bump toward black which usually wins on saturated hues.
            p.on_accent = dark;
        }
    }
    return p;
}

std::optional<appearance::Rgba8> detect_desktop_accent() noexcept {
    if (auto gs = gsettings_accent()) {
        return gs;
    }
    const std::string cfg = xdg_config_home();
    if (cfg.empty()) {
        return std::nullopt;
    }
    for (const char* rel : {"/gtk-4.0/settings.ini", "/gtk-3.0/settings.ini"}) {
        const std::string text = read_file_text(cfg + rel);
        if (text.empty()) {
            continue;
        }
        if (const std::string hex = ini_value(text, "gtk-accent-color"); !hex.empty()) {
            if (auto parsed = appearance::parse_hex_color(hex)) {
                return parsed;
            }
        }
        if (const std::string theme = ini_value(text, "gtk-theme-name"); !theme.empty()) {
            if (auto mapped = accent_from_theme_name(theme)) {
                return mapped;
            }
        }
    }
    // Cinnamon: reuse gtk-theme-name path above; also try cinnamon schema via gsettings.
    int pipefd[2] = {-1, -1};
    if (pipe(pipefd) == 0) {
        const pid_t pid = fork();
        if (pid == 0) {
            close(pipefd[0]);
            dup2(pipefd[1], STDOUT_FILENO);
            close(pipefd[1]);
            const char* argv[] = {"gsettings", "get", "org.cinnamon.desktop.interface", "gtk-theme",
                                  nullptr};
            execvp(argv[0], const_cast<char* const*>(argv));
            _exit(127);
        }
        if (pid > 0) {
            close(pipefd[1]);
            std::string out;
            char buf[128];
            ssize_t n = 0;
            while ((n = read(pipefd[0], buf, sizeof(buf))) > 0) {
                out.append(buf, static_cast<std::size_t>(n));
                if (out.size() > 96) {
                    break;
                }
            }
            close(pipefd[0]);
            int status = 0;
            waitpid(pid, &status, 0);
            if (WIFEXITED(status) && WEXITSTATUS(status) == 0 && !out.empty()) {
                while (!out.empty() && (out.front() == '\'' || out.front() == '"')) {
                    out.erase(out.begin());
                }
                while (!out.empty() &&
                       (out.back() == '\'' || out.back() == '"' || out.back() == '\n')) {
                    out.pop_back();
                }
                if (auto mapped = accent_from_theme_name(out)) {
                    return mapped;
                }
            }
        } else {
            close(pipefd[0]);
            close(pipefd[1]);
        }
    }
    return std::nullopt;
}

Palette
resolve_appearance_palette(const appearance::AppearanceSettings& settings,
                           const std::vector<appearance::ThemeScheme>& custom_themes) noexcept {
    Palette p;
    Theme base = Theme::Dark;
    if (appearance::is_builtin_theme_id(settings.theme_id)) {
        p = builtin_palette(settings.theme_id);
        base = builtin_theme_base(settings.theme_id);
    } else {
        bool found = false;
        for (const appearance::ThemeScheme& sc : custom_themes) {
            if (sc.id == settings.theme_id) {
                p = palette_from_scheme(sc);
                base = sc.base;
                found = true;
                break;
            }
        }
        if (!found) {
            p = builtin_palette(appearance::kBuiltinDarkId);
            base = Theme::Dark;
        }
    }
    if (settings.accent_override) {
        p = apply_accent(p, *settings.accent_override, base);
    } else if (settings.follow_system_accent) {
        if (auto sys = detect_desktop_accent()) {
            p = apply_accent(p, *sys, base);
        }
    }
    return p;
}

Palette palette_from_scheme(const appearance::ThemeScheme& scheme) noexcept {
    Palette p = palette(scheme.base);
    constexpr float inv = 1.0F / 255.0F;
    auto to_color = [](appearance::Rgba8 c) noexcept {
        return Color{static_cast<float>(c.r) * inv, static_cast<float>(c.g) * inv,
                     static_cast<float>(c.b) * inv, static_cast<float>(c.a) * inv};
    };
    const auto apply = [&](const std::optional<appearance::Rgba8>& src, Color& dst) noexcept {
        if (src) {
            dst = to_color(*src);
        }
    };
    const appearance::ThemeColors& c = scheme.colors;
    apply(c.background, p.background);
    apply(c.background_alt, p.background_alt);
    apply(c.surface, p.surface);
    apply(c.surface_raised, p.surface_raised);
    apply(c.text_primary, p.text_primary);
    apply(c.text_secondary, p.text_secondary);
    apply(c.text_muted, p.text_muted);
    if (c.accent) {
        p.accent = to_color(*c.accent);
        p.selection_marker = p.accent;
        p.match = p.accent;
        p.chip = p.accent.with_alpha(scheme.base == Theme::Light ? 0.14F : 0.18F);
        p.chip_text = p.accent;
        if (!c.selection) {
            p.selection = p.accent.with_alpha(scheme.base == Theme::Light ? 0.14F : 0.20F);
        }
        if (!c.focus_ring) {
            p.focus_ring = p.accent.with_alpha(0.82F);
        }
    }
    apply(c.on_accent, p.on_accent);
    apply(c.border, p.border);
    apply(c.danger, p.danger);
    apply(c.warning, p.warning);
    apply(c.selection, p.selection);
    apply(c.row_alt, p.row_alt);
    apply(c.row_hover, p.row_hover);
    apply(c.focus_ring, p.focus_ring);
    apply(c.icon_folder_back, p.icon_folder_back);
    apply(c.icon_folder_front, p.icon_folder_front);
    return p;
}

Palette mix(const Palette& a, const Palette& b, float t) noexcept {
    return Palette{
        .background = mix(a.background, b.background, t),
        .background_alt = mix(a.background_alt, b.background_alt, t),
        .surface = mix(a.surface, b.surface, t),
        .surface_raised = mix(a.surface_raised, b.surface_raised, t),
        .text_primary = mix(a.text_primary, b.text_primary, t),
        .text_secondary = mix(a.text_secondary, b.text_secondary, t),
        .text_muted = mix(a.text_muted, b.text_muted, t),
        .accent = mix(a.accent, b.accent, t),
        .border = mix(a.border, b.border, t),
        .shadow = mix(a.shadow, b.shadow, t),
        .keycap_edge = mix(a.keycap_edge, b.keycap_edge, t),
        .keycap_border = mix(a.keycap_border, b.keycap_border, t),
        .keycap_text = mix(a.keycap_text, b.keycap_text, t),
        .row_alt = mix(a.row_alt, b.row_alt, t),
        .row_hover = mix(a.row_hover, b.row_hover, t),
        .selection = mix(a.selection, b.selection, t),
        .selection_inactive = mix(a.selection_inactive, b.selection_inactive, t),
        .selection_marker = mix(a.selection_marker, b.selection_marker, t),
        .focus_ring = mix(a.focus_ring, b.focus_ring, t),
        .control_hover = mix(a.control_hover, b.control_hover, t),
        .control_pressed = mix(a.control_pressed, b.control_pressed, t),
        .danger = mix(a.danger, b.danger, t),
        .danger_surface = mix(a.danger_surface, b.danger_surface, t),
        .danger_border = mix(a.danger_border, b.danger_border, t),
        .scrollbar = mix(a.scrollbar, b.scrollbar, t),
        .scrollbar_hover = mix(a.scrollbar_hover, b.scrollbar_hover, t),
        .icon_folder_back = mix(a.icon_folder_back, b.icon_folder_back, t),
        .icon_folder_front = mix(a.icon_folder_front, b.icon_folder_front, t),
        .icon_page = mix(a.icon_page, b.icon_page, t),
        .icon_page_border = mix(a.icon_page_border, b.icon_page_border, t),
        .tint_image = mix(a.tint_image, b.tint_image, t),
        .tint_audio = mix(a.tint_audio, b.tint_audio, t),
        .tint_video = mix(a.tint_video, b.tint_video, t),
        .tint_archive = mix(a.tint_archive, b.tint_archive, t),
        .tint_code = mix(a.tint_code, b.tint_code, t),
        .tint_document = mix(a.tint_document, b.tint_document, t),
        .tint_pdf = mix(a.tint_pdf, b.tint_pdf, t),
        .tint_sheet = mix(a.tint_sheet, b.tint_sheet, t),
        .tint_slides = mix(a.tint_slides, b.tint_slides, t),
        .tint_program = mix(a.tint_program, b.tint_program, t),
        .on_accent = mix(a.on_accent, b.on_accent, t),
        .warning = mix(a.warning, b.warning, t),
        .match = mix(a.match, b.match, t),
        .chip = mix(a.chip, b.chip, t),
        .chip_text = mix(a.chip_text, b.chip_text, t),
        .control_border = mix(a.control_border, b.control_border, t),
        .backdrop_wash = mix(a.backdrop_wash, b.backdrop_wash, t),
        .card_bg = mix(a.card_bg, b.card_bg, t),
        .divider = mix(a.divider, b.divider, t),
        .toolbar_bg = mix(a.toolbar_bg, b.toolbar_bg, t),
        .tag_dot_border = mix(a.tag_dot_border, b.tag_dot_border, t),
        .glass_highlight = mix(a.glass_highlight, b.glass_highlight, t),
        .success = mix(a.success, b.success, t),
        .success_surface = mix(a.success_surface, b.success_surface, t),
    };
}

Palette dimmed(const Palette& p, Theme theme) noexcept {
    Palette d = p;
    if (theme == Theme::Light) {
        // White cards would barely move toward #F5F6F8 (about 1.03:1): go a step below it.
        d.surface = mix(p.background, rgb(0xDCE0E7), 0.30F);
        d.surface_raised = mix(p.surface_raised, p.background, 0.6F);
        d.card_bg = mix(p.card_bg, p.background, 0.5F);
        d.toolbar_bg = mix(p.toolbar_bg, p.background, 0.5F);
        d.text_primary = mix(p.text_primary, p.text_secondary, 0.40F);
        d.text_secondary = mix(p.text_secondary, p.text_muted, 0.25F);
    } else {
        d.surface = mix(p.background, rgb(0x08090C), 0.25F);
        d.surface_raised = mix(p.surface_raised, p.background, 0.5F);
        d.card_bg = mix(p.card_bg, p.background, 0.45F);
        d.toolbar_bg = mix(p.toolbar_bg, p.background, 0.45F);
        d.text_primary = mix(p.text_primary, p.text_secondary, 0.40F);
        d.text_secondary = mix(p.text_secondary, p.text_muted, 0.30F);
    }
    d.icon_folder_back = mix(p.icon_folder_back, p.background, 0.22F);
    d.icon_folder_front = mix(p.icon_folder_front, p.background, 0.22F);
    d.icon_page_border = mix(p.icon_page_border, p.background, 0.15F);
    d.scrollbar = p.scrollbar.with_alpha(p.scrollbar.a * 0.7F);
    return d;
}

Theme toggled(Theme theme) noexcept { return theme == Theme::Dark ? Theme::Light : Theme::Dark; }

} // namespace navigator::ui

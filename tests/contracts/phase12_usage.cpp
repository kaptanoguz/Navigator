// Compile-only contract usage check for Phase 12 / v0.2.0 Wave 0 public headers.
#include <cstdint>
#include <vector>

#include <navigator/aliases.hpp>
#include <navigator/appearance.hpp>
#include <navigator/archive.hpp>
#include <navigator/commands.hpp>
#include <navigator/disk_usage.hpp>
#include <navigator/menu.hpp>
#include <navigator/ops.hpp>
#include <navigator/organizer.hpp>
#include <navigator/platform.hpp>
#include <navigator/properties.hpp>
#include <navigator/shelf.hpp>
#include <navigator/tags.hpp>

namespace {

[[maybe_unused]] void check_phase12_contracts() {
    using namespace navigator;

    // Color Tags
    const auto def_tags = tags::default_tags();
    tags::TagStore tag_store = tags::TagStore::empty();
    (void)def_tags;
    (void)tags::tags_file("/tmp");
    (void)tag_store.definitions();
    (void)tag_store.revision();

    // Staging Shelf
    shelf::Shelf shelf_store;
    shelf::ShelfItem sitem{"/tmp/a.txt", "a.txt", false, 128};
    (void)sitem;
    (void)shelf_store.empty();
    (void)shelf_store.size();

    // Disk Usage & Treemap
    disk_usage::DiskNode root_node;
    root_node.name = "root";
    root_node.disk_bytes = 4096;
    const std::uint64_t weights[] = {100U, 200U};
    (void)disk_usage::squarify(weights, disk_usage::TreemapBounds{0.0F, 0.0F, 100.0F, 100.0F});
    (void)disk_usage::squarify_children(root_node,
                                        disk_usage::TreemapBounds{0.0F, 0.0F, 100.0F, 100.0F});
    disk_usage::sort_tree_by_size(root_node);
    (void)disk_usage::flatten_largest(root_node, 10);
    disk_usage::ScanOptions scan_opts;
    (void)scan_opts.stay_on_filesystem;

    // Properties & Hashes
    properties::PosixMode mode{0755U};
    mode.set_bit(properties::PosixMode::kSetUid, true);
    (void)properties::format_octal_mode(mode);
    (void)properties::parse_octal_mode("0755");
    (void)properties::format_symbolic_mode(mode);
    (void)properties::to_string(properties::HashAlgorithm::Sha256);
    (void)properties::hash_hex_length(properties::HashAlgorithm::Sha512);
    (void)properties::normalize_hash_hex("ABCDEF");
    (void)properties::hashes_match("abc", "ABC");
    properties::HashProgress hp{50, 100};
    (void)hp.fraction();

    // Folder Organizer
    organizer::OrganizerRule rule;
    rule.id = "r1";
    rule.conditions.push_back(organizer::RuleCondition{organizer::ConditionKind::Extension, "txt"});
    rule.action = organizer::RuleAction{organizer::ActionKind::MoveToFolder, "{year}/{kind}"};
    (void)rule;
    (void)organizer::rules_file("/tmp");

    // Folder Aliases & Address-Bar Classification
    aliases::AliasStore alias_store;
    (void)aliases::aliases_file("/tmp");
    (void)alias_store.all();
    (void)aliases::AddressInputKind::Command;

    // Extended Commands
    const CommandId new_cmds[] = {
        CommandId::Duplicate,        CommandId::ShowProperties,    CommandId::ArchiveCreateZip,
        CommandId::ManageTags,       CommandId::ToggleShelf,       CommandId::OpenDiskUsage,
        CommandId::OpenOrganizer,    CommandId::OpenSpeedTest,     CommandId::SortByName,
        CommandId::ToggleCommandBar, CommandId::SetThemeOledBlack,
    };
    (void)new_cmds;

    // Extended Menu
    menu::Item mitem;
    mitem.kind = menu::Item::Kind::TagToggle;
    mitem.icon = menu::MenuIconId::Tag;
    mitem.checkable = true;
    mitem.checked = false;
    mitem.payload = "red";
    (void)mitem;
    menu::QuickAction qa;
    qa.icon = menu::MenuIconId::Copy;
    (void)qa;
    (void)menu::MenuKind::SidebarTag;
    (void)menu::MenuKind::ShelfItem;

    // Extended Archive
    (void)archive::format_extension(archive::ArchiveFormat::TarZst);
    (void)archive::to_string(archive::ArchiveFormat::SevenZ);
    archive::CreateArchiveOptions arch_opts;
    (void)arch_opts.format;

    // Extended Appearance
    appearance::AppearanceSettings app_cfg;
    app_cfg.theme_id = std::string(appearance::kBuiltinCatppuccinId);
    app_cfg.backdrop = appearance::BackdropStyle::GlassWash;
    app_cfg.follow_system_accent = true;
    app_cfg.show_command_bar = true;
    app_cfg.address_bar_commands = true;
    (void)appearance::is_builtin_theme_id(app_cfg.theme_id);
    (void)appearance::to_string(app_cfg.backdrop);
    (void)appearance::parse_backdrop("glass_wash");
    (void)appearance::theme_icons_dir("/tmp", "nord");

    // Extended Ops & Platform
    (void)ops::NewFileTemplate::ShellScript;
    (void)ops::ImageRotation::Clockwise90;
    ops::ClipboardFilePayload clip_payload;
    (void)clip_payload.is_png;
    (void)platform::to_string(platform::DesktopEnvironment::Cinnamon);
}

} // namespace

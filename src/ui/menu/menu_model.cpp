// Pure context menu model: builders, quick actions, shortcut application, pin/destructive
// arrangement (M1-M3), and searchable filter (M4-M5) (navigator/menu.hpp).
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <navigator/menu.hpp>

namespace navigator::menu {
namespace {

constexpr std::int32_t kMenuCommandNameDiscount = 24;

[[nodiscard]] bool is_space(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f';
}

[[nodiscard]] std::string_view trim_ascii(std::string_view text) noexcept {
    while (!text.empty() && is_space(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && is_space(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

Item make_separator() {
    Item sep;
    sep.kind = Item::Kind::Separator;
    sep.pinnable = false;
    return sep;
}

Item make_submenu(std::string_view id, std::string_view label_key,
                  MenuIconId icon = MenuIconId::None) {
    Item sub;
    sub.kind = Item::Kind::Submenu;
    sub.id = std::string(id);
    sub.label_key = std::string(label_key);
    sub.pinnable = false;
    sub.icon = icon;
    return sub;
}

Item make_tag_item(std::string_view tag_id, std::string_view label_key, appearance::Rgba8 color) {
    Item item;
    item.kind = Item::Kind::TagToggle;
    item.id = std::string("tag:").append(tag_id);
    item.label_key = std::string(label_key);
    item.pinnable = false;
    item.checkable = true;
    item.checked = false;
    item.swatch = color;
    item.payload = std::string(tag_id);
    item.icon = MenuIconId::Tag;
    return item;
}

std::optional<Item> make_cmd(const CommandRegistry& registry, const CommandContext& context,
                             CommandId id, std::uint64_t arg = 0,
                             std::string_view label_override = {},
                             MenuIconId icon = MenuIconId::None, bool checkable = false,
                             bool require_applicable = false, bool force_variant_id = false) {
    const CommandInfo* info = registry.find(id);
    if (info == nullptr) {
        return std::nullopt;
    }
    if (require_applicable && !is_applicable(*info, context)) {
        return std::nullopt;
    }
    Item item;
    item.kind = Item::Kind::Command;
    item.command = Command{id, arg};
    item.id = std::string(info->name);
    if (force_variant_id || (info->arg_kind == ArgKind::Flags && arg != 0)) {
        item.id.append("#").append(std::to_string(arg));
    }
    item.label_key =
        label_override.empty() ? std::string(info->title_key) : std::string(label_override);
    item.danger = effective_danger(*info, context);
    item.enabled = true;
    item.pinnable = (item.danger != Danger::Destructive);
    item.icon = icon;
    item.checkable = checkable;
    return item;
}

std::optional<QuickAction> make_quick(const CommandRegistry& registry,
                                      const CommandContext& context, CommandId id, MenuIconId icon,
                                      std::uint64_t arg = 0, std::string_view label_override = {}) {
    const CommandInfo* info = registry.find(id);
    if (info == nullptr) {
        return std::nullopt;
    }
    QuickAction qa;
    qa.id = std::string(info->name);
    if (info->arg_kind == ArgKind::Flags && arg != 0) {
        qa.id.append("#").append(std::to_string(arg));
    }
    qa.command = Command{id, arg};
    qa.label_key =
        label_override.empty() ? std::string(info->title_key) : std::string(label_override);
    qa.icon = icon;
    qa.danger = effective_danger(*info, context);
    qa.enabled = true;
    return qa;
}

void push_if(std::vector<Item>& out, std::optional<Item> item) {
    if (item) {
        out.push_back(std::move(*item));
    }
}

void push_quick_if(std::vector<QuickAction>& out, std::optional<QuickAction> qa) {
    if (qa) {
        out.push_back(std::move(*qa));
    }
}

void push_sep_if_needed(std::vector<Item>& out) {
    if (!out.empty() && out.back().kind != Item::Kind::Separator) {
        out.push_back(make_separator());
    }
}

void trim_separators(std::vector<Item>& items) {
    std::vector<Item> clean;
    clean.reserve(items.size());
    for (Item& item : items) {
        if (item.kind == Item::Kind::Separator) {
            if (clean.empty() || clean.back().kind == Item::Kind::Separator) {
                continue;
            }
        }
        if (item.kind == Item::Kind::Submenu) {
            trim_separators(item.children);
        }
        clean.push_back(std::move(item));
    }
    while (!clean.empty() && clean.back().kind == Item::Kind::Separator) {
        clean.pop_back();
    }
    items = std::move(clean);
}

Item build_tags_submenu(const CommandRegistry& registry, const CommandContext& context) {
    Item sub = make_submenu(kSubmenuTags, "menu.submenu.tags", MenuIconId::Tag);
    sub.children.push_back(
        make_tag_item("red", "menu.tag.red", appearance::Rgba8{0xE5, 0x53, 0x4B, 0xFF}));
    sub.children.push_back(
        make_tag_item("orange", "menu.tag.orange", appearance::Rgba8{0xF0, 0x88, 0x3E, 0xFF}));
    sub.children.push_back(
        make_tag_item("yellow", "menu.tag.yellow", appearance::Rgba8{0xD2, 0x99, 0x22, 0xFF}));
    sub.children.push_back(
        make_tag_item("green", "menu.tag.green", appearance::Rgba8{0x3F, 0xB9, 0x50, 0xFF}));
    sub.children.push_back(
        make_tag_item("blue", "menu.tag.blue", appearance::Rgba8{0x58, 0xA6, 0xFF, 0xFF}));
    sub.children.push_back(
        make_tag_item("purple", "menu.tag.purple", appearance::Rgba8{0xBC, 0x8C, 0xFF, 0xFF}));
    sub.children.push_back(
        make_tag_item("gray", "menu.tag.gray", appearance::Rgba8{0x8B, 0x94, 0x9E, 0xFF}));
    push_sep_if_needed(sub.children);
    push_if(sub.children,
            make_cmd(registry, context, CommandId::ManageTags, 0, {}, MenuIconId::Edit));
    push_if(sub.children,
            make_cmd(registry, context, CommandId::ClearTagFilter, 0, {}, MenuIconId::Close));
    return sub;
}

Item build_compress_submenu(const CommandRegistry& registry, const CommandContext& context) {
    Item sub = make_submenu(kSubmenuCompress, "menu.submenu.compress", MenuIconId::Archive);
    push_if(sub.children,
            make_cmd(registry, context, CommandId::ArchiveCreateZip, 0, {}, MenuIconId::Archive));
    push_if(sub.children, make_cmd(registry, context, CommandId::ArchiveCreateTarZst, 0, {},
                                   MenuIconId::Archive));
    push_if(sub.children,
            make_cmd(registry, context, CommandId::ArchiveCreateTarGz, 0, {}, MenuIconId::Archive));
    push_if(sub.children,
            make_cmd(registry, context, CommandId::ArchiveCreate7z, 0, {}, MenuIconId::Archive));
    push_sep_if_needed(sub.children);
    push_if(sub.children, make_cmd(registry, context, CommandId::ArchiveExtractSmart, 0, {},
                                   MenuIconId::Extract));
    push_if(sub.children,
            make_cmd(registry, context, CommandId::ArchiveExtractHere, 0, {}, MenuIconId::Extract));
    return sub;
}

Item build_new_submenu(const CommandRegistry& registry, const CommandContext& context) {
    Item sub = make_submenu(kSubmenuNew, "menu.submenu.new", MenuIconId::NewFolder);
    push_if(sub.children,
            make_cmd(registry, context, CommandId::NewFolder, 0, {}, MenuIconId::NewFolder));
    push_sep_if_needed(sub.children);
    push_if(sub.children,
            make_cmd(registry, context, CommandId::NewFileEmpty, 0, {}, MenuIconId::NewFile));
    push_if(sub.children,
            make_cmd(registry, context, CommandId::NewFileText, 0, {}, MenuIconId::NewFile));
    push_if(sub.children,
            make_cmd(registry, context, CommandId::NewFileMarkdown, 0, {}, MenuIconId::NewFile));
    push_if(sub.children,
            make_cmd(registry, context, CommandId::NewFileShell, 0, {}, MenuIconId::NewFile));
    return sub;
}

Item build_view_submenu(const CommandRegistry& registry, const CommandContext& context) {
    Item sub = make_submenu(kSubmenuView, "menu.submenu.view", MenuIconId::View);
    push_if(sub.children,
            make_cmd(registry, context, CommandId::ViewModeDetails, 0, {}, MenuIconId::View, true));
    push_if(sub.children,
            make_cmd(registry, context, CommandId::ViewModeIcons, 0, {}, MenuIconId::View, true));
    push_if(sub.children,
            make_cmd(registry, context, CommandId::ViewModeList, 0, {}, MenuIconId::View, true));
    push_if(sub.children,
            make_cmd(registry, context, CommandId::ViewModeTree, 0, {}, MenuIconId::View, true));
    push_if(sub.children,
            make_cmd(registry, context, CommandId::ViewModeColumns, 0, {}, MenuIconId::View, true));
    push_sep_if_needed(sub.children);
    push_if(sub.children,
            make_cmd(registry, context, CommandId::ToggleHidden, 0, {}, MenuIconId::Eye, true));
    push_if(sub.children, make_cmd(registry, context, CommandId::ToggleFolderSizes, 0, {},
                                   MenuIconId::DiskUsage, true));
    push_if(sub.children, make_cmd(registry, context, CommandId::ToggleCommandBar, 0, {},
                                   MenuIconId::View, true));
    push_sep_if_needed(sub.children);
    push_if(sub.children, make_cmd(registry, context, CommandId::ToggleColumnSize, 0, {},
                                   MenuIconId::View, true));
    push_if(sub.children, make_cmd(registry, context, CommandId::ToggleColumnType, 0, {},
                                   MenuIconId::View, true));
    push_if(sub.children, make_cmd(registry, context, CommandId::ToggleColumnModified, 0, {},
                                   MenuIconId::View, true));
    push_sep_if_needed(sub.children);
    push_if(sub.children,
            make_cmd(registry, context, CommandId::ToggleSidebar, 0, {}, MenuIconId::View, true));
    push_if(sub.children,
            make_cmd(registry, context, CommandId::Inspect, 0, {}, MenuIconId::View, true));
    return sub;
}

void push_hide_sidebar(std::vector<Item>& items, const CommandRegistry& registry,
                       const CommandContext& context) {
    push_sep_if_needed(items);
    push_if(items, make_cmd(registry, context, CommandId::ToggleSidebar, 0, "menu.hide_sidebar",
                            MenuIconId::Close));
}

Item build_sort_submenu(const CommandRegistry& registry, const CommandContext& context) {
    Item sub = make_submenu(kSubmenuSort, "menu.submenu.sort", MenuIconId::Sort);
    push_if(sub.children,
            make_cmd(registry, context, CommandId::SortByName, 0, {}, MenuIconId::Sort, true));
    push_if(sub.children,
            make_cmd(registry, context, CommandId::SortBySize, 0, {}, MenuIconId::Sort, true));
    push_if(sub.children,
            make_cmd(registry, context, CommandId::SortByModified, 0, {}, MenuIconId::Sort, true));
    push_if(sub.children,
            make_cmd(registry, context, CommandId::SortByExtension, 0, {}, MenuIconId::Sort, true));
    push_sep_if_needed(sub.children);
    push_if(sub.children, make_cmd(registry, context, CommandId::SortToggleDirection, 0, {},
                                   MenuIconId::Sort, true));
    push_if(sub.children, make_cmd(registry, context, CommandId::SortToggleFoldersFirst, 0, {},
                                   MenuIconId::Open, true));
    return sub;
}

Item build_group_submenu(const CommandRegistry& registry, const CommandContext& context) {
    Item sub = make_submenu(kSubmenuGroup, "menu.submenu.group", MenuIconId::Group);
    push_if(sub.children,
            make_cmd(registry, context, CommandId::GroupByNone, 0, {}, MenuIconId::Group, true));
    push_if(sub.children,
            make_cmd(registry, context, CommandId::GroupByDate, 0, {}, MenuIconId::Group, true));
    push_if(sub.children,
            make_cmd(registry, context, CommandId::GroupByType, 0, {}, MenuIconId::Group, true));
    push_if(sub.children,
            make_cmd(registry, context, CommandId::GroupBySize, 0, {}, MenuIconId::Group, true));
    return sub;
}

void apply_shortcuts_rec(std::vector<Item>& items, ShortcutLookup lookup, void* user) {
    for (Item& item : items) {
        if (item.kind == Item::Kind::Command && lookup != nullptr) {
            const std::string_view name = to_string(item.command.id);
            item.shortcut = lookup(user, name, item.command.arg);
        } else if (item.kind == Item::Kind::Submenu) {
            apply_shortcuts_rec(item.children, lookup, user);
        }
    }
}

struct ScoredRow {
    Row row;
    std::size_t order = 0;
};

void collect_matches(const std::vector<Item>& items, search::Matcher& matcher,
                     std::string_view parent_label, std::vector<ScoredRow>& safe_out,
                     std::vector<ScoredRow>& destructive_out, std::size_t& order_counter) {
    for (const Item& item : items) {
        if (item.kind == Item::Kind::Separator || item.kind == Item::Kind::Note || !item.enabled) {
            continue;
        }
        if (item.kind == Item::Kind::Submenu) {
            const std::string_view sub_label = item.label.empty() ? std::string_view(item.label_key)
                                                                  : std::string_view(item.label);
            collect_matches(item.children, matcher, sub_label, safe_out, destructive_out,
                            order_counter);
            continue;
        }
        const std::string_view text =
            item.label.empty() ? std::string_view(item.label_key) : std::string_view(item.label);
        std::optional<std::int32_t> best_score;
        std::vector<search::HighlightRange> highlights;
        if (const auto m = matcher.match(text)) {
            best_score = m->score;
            highlights = m->highlights;
        }
        if (item.kind == Item::Kind::Command) {
            const std::string_view cmd_name = to_string(item.command.id);
            if (const auto s = matcher.score(cmd_name)) {
                const std::int32_t discounted = *s - kMenuCommandNameDiscount;
                if (!best_score || discounted > *best_score) {
                    best_score = discounted;
                    highlights.clear();
                }
            }
        }
        if (!best_score) {
            continue;
        }
        std::int32_t final_score = *best_score;
        if (item.pinned && item.danger != Danger::Destructive) {
            final_score += kPinnedBoost;
        }
        Row row;
        row.item = item;
        row.parent_label = std::string(parent_label);
        row.score = final_score;
        row.highlights = std::move(highlights);
        ScoredRow sr{std::move(row), order_counter++};
        if (item.danger == Danger::Destructive) {
            destructive_out.push_back(std::move(sr));
        } else {
            safe_out.push_back(std::move(sr));
        }
    }
}

} // namespace

std::string_view to_string(MenuKind kind) noexcept {
    switch (kind) {
    case MenuKind::ListRow: return "list_row";
    case MenuKind::ListBackground: return "list_background";
    case MenuKind::Tab: return "tab";
    case MenuKind::TabBar: return "tab_bar";
    case MenuKind::SidebarPlace: return "sidebar_place";
    case MenuKind::SidebarBookmark: return "sidebar_bookmark";
    case MenuKind::SidebarRecents: return "sidebar_recents";
    case MenuKind::TrashRow: return "trash_row";
    case MenuKind::TrashBackground: return "trash_background";
    case MenuKind::Breadcrumb: return "breadcrumb";
    case MenuKind::SidebarTag: return "sidebar_tag";
    case MenuKind::ShelfItem: return "shelf_item";
    case MenuKind::Chrome: return "chrome";
    }
    return "list_row";
}

std::vector<Item> build(MenuKind kind, const CommandRegistry& registry,
                        const CommandContext& context, const Target& target) {
    std::vector<Item> items;
    const bool cursor_folder = has(context.flags, ContextFlags::CursorOnFolder);
    const bool has_selection = has(context.flags, ContextFlags::HasSelection);
    const bool closed_tabs = has(context.flags, ContextFlags::ClosedTabsAvailable);

    switch (kind) {
    case MenuKind::ListRow:
        push_if(items, make_cmd(registry, context, CommandId::Activate, 0, {}, MenuIconId::Open));
        if (cursor_folder) {
            push_if(items, make_cmd(registry, context, CommandId::OpenInNewTab, 0, {},
                                    MenuIconId::NewTab));
        }
        items.push_back(make_submenu(kSubmenuOpenWith, "cmd.open_with.show", MenuIconId::OpenWith));
        push_sep_if_needed(items);
        push_if(items, make_cmd(registry, context, CommandId::Cut, 0, {}, MenuIconId::Cut));
        push_if(items, make_cmd(registry, context, CommandId::Copy, 0, {}, MenuIconId::Copy));
        if (cursor_folder) {
            push_if(items, make_cmd(registry, context, CommandId::Paste, PasteArg::IntoCursorFolder,
                                    "cmd.edit.paste.into_folder", MenuIconId::Paste));
        }
        push_if(items,
                make_cmd(registry, context, CommandId::Duplicate, 0, {}, MenuIconId::Duplicate));
        push_if(items,
                make_cmd(registry, context, CommandId::CopyPath, 0, {}, MenuIconId::CopyPath));
        push_sep_if_needed(items);
        push_if(items, make_cmd(registry, context, CommandId::Rename, 0, {}, MenuIconId::Rename));
        if (has_selection) {
            push_if(items, make_cmd(registry, context, CommandId::BatchRename, 0, {},
                                    MenuIconId::BatchRename));
            push_if(items, make_cmd(registry, context, CommandId::FolderWithSelection, 0, {},
                                    MenuIconId::NewFolder));
        }
        push_if(items,
                make_cmd(registry, context, CommandId::CreateSymlink, 0, {}, MenuIconId::Symlink));
        push_if(items, make_cmd(registry, context, CommandId::ShelfAddSelection, 0, {},
                                MenuIconId::Shelf));
        items.push_back(build_tags_submenu(registry, context));
        items.push_back(build_compress_submenu(registry, context));
        if (!cursor_folder) {
            push_if(items, make_cmd(registry, context, CommandId::RotateImageCw, 0, {},
                                    MenuIconId::RotateRight));
            push_if(items, make_cmd(registry, context, CommandId::RotateImageCcw, 0, {},
                                    MenuIconId::RotateLeft));
            push_if(items, make_cmd(registry, context, CommandId::SetAsWallpaper, 0, {},
                                    MenuIconId::Wallpaper));
        }
        push_sep_if_needed(items);
        push_if(items, make_cmd(registry, context, CommandId::OpenTerminalHere, 0, {},
                                MenuIconId::Terminal));
        push_if(items, make_cmd(registry, context, CommandId::ShowProperties, 0, {},
                                MenuIconId::Properties));
        push_sep_if_needed(items);
        items.push_back(build_view_submenu(registry, context));
        push_sep_if_needed(items);
        push_if(items,
                make_cmd(registry, context, CommandId::MoveToTrash, 0, {}, MenuIconId::Trash));
        push_sep_if_needed(items);
        push_if(items, make_cmd(registry, context, CommandId::DeletePermanently, 0, {},
                                MenuIconId::DeletePermanently));
        break;

    case MenuKind::ListBackground:
        items.push_back(build_new_submenu(registry, context));
        push_if(items,
                make_cmd(registry, context, CommandId::NewFolder, 0, {}, MenuIconId::NewFolder));
        push_if(items, make_cmd(registry, context, CommandId::Paste, 0, {}, MenuIconId::Paste));
        push_if(items, make_cmd(registry, context, CommandId::PasteClipboardAsFile, 0, {},
                                MenuIconId::NewFile));
        push_sep_if_needed(items);
        items.push_back(build_view_submenu(registry, context));
        items.push_back(build_sort_submenu(registry, context));
        items.push_back(build_group_submenu(registry, context));
        push_if(items, make_cmd(registry, context, CommandId::Refresh, 0, {}, MenuIconId::Refresh));
        push_if(items,
                make_cmd(registry, context, CommandId::SelectAll, 0, {}, MenuIconId::SelectAll));
        push_if(items,
                make_cmd(registry, context, CommandId::ToggleHidden, 0, {}, MenuIconId::Eye, true));
        push_if(items, make_cmd(registry, context, CommandId::CopyPath, CopyPathArg::CurrentFolder,
                                "cmd.edit.copy_path.folder", MenuIconId::CopyPath));
        push_sep_if_needed(items);
        push_if(items, make_cmd(registry, context, CommandId::OpenTerminalHere, 0, {},
                                MenuIconId::Terminal));
        push_if(items, make_cmd(registry, context, CommandId::OpenDiskUsage, 0, {},
                                MenuIconId::DiskUsage));
        push_if(items, make_cmd(registry, context, CommandId::OpenOrganizer, 0, {},
                                MenuIconId::Organizer));
        push_if(items, make_cmd(registry, context, CommandId::ShowProperties, 0, {},
                                MenuIconId::Properties));
        push_if(items, make_cmd(registry, context, CommandId::OpenTrash, 0, {}, MenuIconId::Trash));
        break;

    case MenuKind::Tab:
        push_if(items, make_cmd(registry, context, CommandId::NewTab, 0, {}, MenuIconId::NewTab));
        push_if(items, make_cmd(registry, context, CommandId::DuplicateTab, target.tab, {},
                                MenuIconId::Duplicate));
        push_sep_if_needed(items);
        push_if(items, make_cmd(registry, context, CommandId::SplitRight, 0, {}, MenuIconId::View));
        push_if(items, make_cmd(registry, context, CommandId::SplitDown, 0, {}, MenuIconId::View));
        push_if(items, make_cmd(registry, context, CommandId::CopyPath, CopyPathArg::CurrentFolder,
                                "cmd.edit.copy_path.folder", MenuIconId::CopyPath));
        push_sep_if_needed(items);
        push_if(items, make_cmd(registry, context, CommandId::CloseTab, target.tab, {},
                                MenuIconId::Close));
        push_if(items, make_cmd(registry, context, CommandId::CloseLeftTabs, target.tab, {},
                                MenuIconId::Close));
        if (closed_tabs) {
            push_if(items, make_cmd(registry, context, CommandId::ReopenClosedTab, 0, {},
                                    MenuIconId::Restore));
        }
        break;

    case MenuKind::TabBar:
        push_if(items, make_cmd(registry, context, CommandId::NewTab, 0, {}, MenuIconId::NewTab));
        if (closed_tabs) {
            push_if(items, make_cmd(registry, context, CommandId::ReopenClosedTab, 0, {},
                                    MenuIconId::Restore));
        }
        push_if(items,
                make_cmd(registry, context, CommandId::SearchTabs, 0, {}, MenuIconId::Search));
        push_sep_if_needed(items);
        push_if(items, make_cmd(registry, context, CommandId::ToggleCommandBar, 0, {},
                                MenuIconId::View, true));
        break;

    case MenuKind::SidebarPlace:
        push_if(items,
                make_cmd(registry, context, CommandId::Activate, 0, "menu.open", MenuIconId::Open));
        push_if(items, make_cmd(registry, context, CommandId::OpenInNewTab, 0,
                                "menu.open_in_new_tab", MenuIconId::NewTab));
        push_if(items, make_cmd(registry, context, CommandId::CopyPath, CopyPathArg::CurrentFolder,
                                "menu.copy_path", MenuIconId::CopyPath));
        push_sep_if_needed(items);
        push_if(items, make_cmd(registry, context, CommandId::OpenTerminalHere, 0, {},
                                MenuIconId::Terminal));
        push_if(items, make_cmd(registry, context, CommandId::OpenDiskUsage, 0, {},
                                MenuIconId::DiskUsage));
        push_if(items,
                make_cmd(registry, context, CommandId::UnmountVolume, 0, {}, MenuIconId::Unmount));
        push_hide_sidebar(items, registry, context);
        break;

    case MenuKind::SidebarBookmark:
        push_if(items,
                make_cmd(registry, context, CommandId::Activate, 0, "menu.open", MenuIconId::Open));
        push_if(items, make_cmd(registry, context, CommandId::OpenInNewTab, 0,
                                "menu.open_in_new_tab", MenuIconId::NewTab));
        push_if(items, make_cmd(registry, context, CommandId::CopyPath, CopyPathArg::CurrentFolder,
                                "menu.copy_path", MenuIconId::CopyPath));
        push_sep_if_needed(items);
        push_if(items, make_cmd(registry, context, CommandId::RenameBookmark, target.bookmark,
                                "menu.rename", MenuIconId::Rename));
        push_if(items, make_cmd(registry, context, CommandId::MoveBookmarkUp, target.bookmark,
                                "menu.move_up", MenuIconId::Sort));
        push_if(items, make_cmd(registry, context, CommandId::MoveBookmarkDown, target.bookmark,
                                "menu.move_down", MenuIconId::Sort));
        push_sep_if_needed(items);
        push_if(items, make_cmd(registry, context, CommandId::ToggleBookmark, target.bookmark,
                                "menu.remove_bookmark", MenuIconId::Bookmark));
        push_hide_sidebar(items, registry, context);
        break;

    case MenuKind::SidebarRecents:
        push_if(items,
                make_cmd(registry, context, CommandId::Activate, 0, "menu.open", MenuIconId::Open));
        push_if(items, make_cmd(registry, context, CommandId::OpenInNewTab, 0,
                                "menu.open_in_new_tab", MenuIconId::NewTab));
        push_if(items, make_cmd(registry, context, CommandId::CopyPath, CopyPathArg::CurrentFolder,
                                "menu.copy_path", MenuIconId::CopyPath));
        push_sep_if_needed(items);
        push_if(items, make_cmd(registry, context, CommandId::ClearRecents, 0, "menu.clear_recents",
                                MenuIconId::Trash));
        push_if(items, make_cmd(registry, context, CommandId::ToggleRecentsTracking, 0, {},
                                MenuIconId::Eye, true));
        push_hide_sidebar(items, registry, context);
        break;

    case MenuKind::TrashRow:
        push_if(items, make_cmd(registry, context, CommandId::RestoreFromTrash, 0, {},
                                MenuIconId::Restore));
        push_sep_if_needed(items);
        push_if(items, make_cmd(registry, context, CommandId::DeletePermanently, 0, {},
                                MenuIconId::DeletePermanently));
        push_if(items,
                make_cmd(registry, context, CommandId::EmptyTrash, 0, {}, MenuIconId::Trash));
        break;

    case MenuKind::TrashBackground:
        if (has(context.flags, ContextFlags::TrashView)) {
            push_if(items,
                    make_cmd(registry, context, CommandId::Refresh, 0, {}, MenuIconId::Refresh));
            push_if(items, make_cmd(registry, context, CommandId::SelectAll, 0, {},
                                    MenuIconId::SelectAll));
        } else {
            push_if(items,
                    make_cmd(registry, context, CommandId::OpenTrash, 0, {}, MenuIconId::Open));
        }
        push_sep_if_needed(items);
        push_if(items,
                make_cmd(registry, context, CommandId::EmptyTrash, 0, {}, MenuIconId::Trash));
        break;

    case MenuKind::Breadcrumb:
        push_if(items,
                make_cmd(registry, context, CommandId::OpenInNewTab, 0, {}, MenuIconId::NewTab));
        push_if(items, make_cmd(registry, context, CommandId::CopyPath, CopyPathArg::CurrentFolder,
                                "cmd.edit.copy_path.folder", MenuIconId::CopyPath));
        push_sep_if_needed(items);
        push_if(items, make_cmd(registry, context, CommandId::OpenTerminalHere, 0, {},
                                MenuIconId::Terminal));
        push_if(items, make_cmd(registry, context, CommandId::OpenDiskUsage, 0, {},
                                MenuIconId::DiskUsage));
        push_if(items, make_cmd(registry, context, CommandId::ToggleBookmark, 0,
                                "menu.bookmark_folder", MenuIconId::Bookmark));
        push_hide_sidebar(items, registry, context);
        break;

    case MenuKind::SidebarTag:
        push_if(items, make_cmd(registry, context, CommandId::ManageTags, 0, {}, MenuIconId::Edit));
        push_if(items,
                make_cmd(registry, context, CommandId::ClearTagFilter, 0, {}, MenuIconId::Close));
        break;

    case MenuKind::ShelfItem:
        push_if(items,
                make_cmd(registry, context, CommandId::ShelfCopyHere, 0, {}, MenuIconId::Copy));
        push_if(items,
                make_cmd(registry, context, CommandId::ShelfMoveHere, 0, {}, MenuIconId::Cut));
        push_if(items, make_cmd(registry, context, CommandId::ShelfCompressHere, 0, {},
                                MenuIconId::Archive));
        push_sep_if_needed(items);
        push_if(items,
                make_cmd(registry, context, CommandId::ShelfClear, 0, {}, MenuIconId::Trash));
        break;

    case MenuKind::Chrome:
        push_if(items, make_cmd(registry, context, CommandId::ToggleColumnSize, 0, {},
                                MenuIconId::View, true));
        push_if(items, make_cmd(registry, context, CommandId::ToggleColumnType, 0, {},
                                MenuIconId::View, true));
        push_if(items, make_cmd(registry, context, CommandId::ToggleColumnModified, 0, {},
                                MenuIconId::View, true));
        push_sep_if_needed(items);
        push_if(items, make_cmd(registry, context, CommandId::ToggleSidebar, 0, {},
                                MenuIconId::View, true));
        push_if(items,
                make_cmd(registry, context, CommandId::Inspect, 0, {}, MenuIconId::View, true));
        push_if(items, make_cmd(registry, context, CommandId::ToggleCommandBar, 0, {},
                                MenuIconId::View, true));
        break;
    }

    trim_separators(items);
    return items;
}

std::vector<QuickAction> build_quick_actions(MenuKind kind, const CommandRegistry& registry,
                                             const CommandContext& context, const Target& target) {
    (void)target;
    std::vector<QuickAction> out;
    const bool cursor_folder = has(context.flags, ContextFlags::CursorOnFolder);

    switch (kind) {
    case MenuKind::ListRow:
        push_quick_if(out, make_quick(registry, context, CommandId::Cut, MenuIconId::Cut));
        push_quick_if(out, make_quick(registry, context, CommandId::Copy, MenuIconId::Copy));
        if (cursor_folder) {
            push_quick_if(out,
                          make_quick(registry, context, CommandId::Paste, MenuIconId::Paste,
                                     PasteArg::IntoCursorFolder, "cmd.edit.paste.into_folder"));
        }
        push_quick_if(out, make_quick(registry, context, CommandId::Rename, MenuIconId::Rename));
        push_quick_if(out,
                      make_quick(registry, context, CommandId::Duplicate, MenuIconId::Duplicate));
        push_quick_if(out,
                      make_quick(registry, context, CommandId::MoveToTrash, MenuIconId::Trash));
        push_quick_if(
            out, make_quick(registry, context, CommandId::ShowProperties, MenuIconId::Properties));
        break;

    case MenuKind::ListBackground:
        push_quick_if(out,
                      make_quick(registry, context, CommandId::NewFolder, MenuIconId::NewFolder));
        push_quick_if(out, make_quick(registry, context, CommandId::Paste, MenuIconId::Paste));
        push_quick_if(out, make_quick(registry, context, CommandId::Refresh, MenuIconId::Refresh));
        push_quick_if(out,
                      make_quick(registry, context, CommandId::SelectAll, MenuIconId::SelectAll));
        push_quick_if(
            out, make_quick(registry, context, CommandId::OpenTerminalHere, MenuIconId::Terminal));
        push_quick_if(
            out, make_quick(registry, context, CommandId::ShowProperties, MenuIconId::Properties));
        break;

    case MenuKind::TrashRow:
        push_quick_if(
            out, make_quick(registry, context, CommandId::RestoreFromTrash, MenuIconId::Restore));
        push_quick_if(out, make_quick(registry, context, CommandId::DeletePermanently,
                                      MenuIconId::DeletePermanently));
        break;

    default: break;
    }
    return out;
}

void apply_shortcuts(std::vector<Item>& items, ShortcutLookup lookup, void* user) {
    apply_shortcuts_rec(items, lookup, user);
}

std::vector<Item> arrange(std::vector<Item> items, const Pins& pins) {
    // Separate destructive items (M2) and pinnable pinned items (M1).
    std::vector<Item> destructive;
    std::vector<Item> remaining;
    remaining.reserve(items.size());
    for (Item& item : items) {
        item.pinned = false;
        if (item.danger == Danger::Destructive) {
            item.pinnable = false;
            destructive.push_back(std::move(item));
        } else {
            remaining.push_back(std::move(item));
        }
    }

    // Extract pinned items in pin order (M1: moved, not duplicated; ignores non-pinnable).
    std::vector<Item> pinned_group;
    for (const std::string& pin_id : pins.ids()) {
        const auto it = std::find_if(remaining.begin(), remaining.end(), [&](const Item& item) {
            return item.pinnable && item.kind == Item::Kind::Command && item.id == pin_id;
        });
        if (it != remaining.end()) {
            it->pinned = true;
            pinned_group.push_back(std::move(*it));
            remaining.erase(it);
        }
    }

    trim_separators(remaining);

    std::vector<Item> out;
    out.reserve(pinned_group.size() + remaining.size() + destructive.size() + 2U);
    if (!pinned_group.empty()) {
        for (Item& item : pinned_group) {
            out.push_back(std::move(item));
        }
    }
    if (!remaining.empty()) {
        if (!out.empty()) {
            out.push_back(make_separator());
        }
        for (Item& item : remaining) {
            out.push_back(std::move(item));
        }
    }
    if (!destructive.empty()) {
        if (!out.empty()) {
            out.push_back(make_separator());
        }
        for (Item& item : destructive) {
            out.push_back(std::move(item));
        }
    }
    trim_separators(out);
    return out;
}

FilterResult filter(const std::vector<Item>& arranged, std::string_view query) {
    FilterResult result;
    const std::string_view trimmed = trim_ascii(query);
    if (trimmed.empty()) {
        result.active = false;
        return result;
    }
    result.active = true;

    search::Matcher matcher(search::compile_query(trimmed, search::MatchMode::Fuzzy));
    std::vector<ScoredRow> safe_rows;
    std::vector<ScoredRow> destructive_rows;
    std::size_t order_counter = 0;
    collect_matches(arranged, matcher, {}, safe_rows, destructive_rows, order_counter);

    const auto cmp = [](const ScoredRow& a, const ScoredRow& b) {
        if (a.row.score != b.row.score) {
            return a.row.score > b.row.score;
        }
        return a.order < b.order;
    };
    std::stable_sort(safe_rows.begin(), safe_rows.end(), cmp);
    std::stable_sort(destructive_rows.begin(), destructive_rows.end(), cmp);

    result.rows.reserve(safe_rows.size() + destructive_rows.size());
    for (ScoredRow& sr : safe_rows) {
        result.rows.push_back(std::move(sr.row));
    }
    const bool had_safe = !result.rows.empty();
    for (std::size_t i = 0; i < destructive_rows.size(); ++i) {
        if (i == 0 && had_safe) {
            destructive_rows[i].row.separated_before = true;
        }
        result.rows.push_back(std::move(destructive_rows[i].row));
    }
    if (had_safe) {
        result.default_row = std::size_t{0};
    }
    return result;
}

} // namespace navigator::menu

// src/ui/menu/context_menu_view.cpp — Unified Fluent + Searchable Context Menu widget.
#include "menu/context_menu_view.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

#include <navigator/i18n.hpp>

#include "input/shortcut_text.hpp"
#include "widgets/icons.hpp"
#include "widgets/text_field.hpp"
#include "widgets/text_fit.hpp"

namespace navigator::ui {
namespace {

constexpr float kMenuWidth = 308.0F;
constexpr float kSubmenuWidth = 252.0F;
constexpr float kQuickBarHeight = 38.0F;
constexpr float kQuickBtnSize = 30.0F;
constexpr float kSearchHeight = 34.0F;
constexpr float kRowHeight = 30.0F;
constexpr float kSepHeight = 9.0F;
constexpr float kPinButtonWidth = 24.0F;
constexpr float kIconGutter = 26.0F;

[[nodiscard]] std::optional<LineIcon> to_line_icon(menu::MenuIconId icon) noexcept {
    switch (icon) {
    case menu::MenuIconId::None: return std::nullopt;
    case menu::MenuIconId::Open: return LineIcon::Folder;
    case menu::MenuIconId::NewTab: return LineIcon::Plus;
    case menu::MenuIconId::OpenWith: return LineIcon::OpenExternal;
    case menu::MenuIconId::Cut: return LineIcon::Cut;
    case menu::MenuIconId::Copy:
    case menu::MenuIconId::CopyPath: return LineIcon::Copy;
    case menu::MenuIconId::Paste: return LineIcon::Paste;
    case menu::MenuIconId::Rename:
    case menu::MenuIconId::BatchRename:
    case menu::MenuIconId::Edit: return LineIcon::Rename;
    case menu::MenuIconId::Duplicate: return LineIcon::Duplicate;
    case menu::MenuIconId::Trash:
    case menu::MenuIconId::DeletePermanently: return LineIcon::Trash;
    case menu::MenuIconId::Restore:
    case menu::MenuIconId::Refresh: return LineIcon::Refresh;
    case menu::MenuIconId::NewFolder: return LineIcon::NewFolder;
    case menu::MenuIconId::NewFile: return LineIcon::NewFile;
    case menu::MenuIconId::Symlink: return LineIcon::Symlink;
    case menu::MenuIconId::Properties: return LineIcon::Properties;
    case menu::MenuIconId::Terminal: return LineIcon::Terminal;
    case menu::MenuIconId::SelectAll: return LineIcon::SelectAll;
    case menu::MenuIconId::Eye: return LineIcon::Eye;
    case menu::MenuIconId::View: return LineIcon::ViewGrid;
    case menu::MenuIconId::Sort: return LineIcon::Sort;
    case menu::MenuIconId::Group: return LineIcon::Group;
    case menu::MenuIconId::Tag: return LineIcon::Tag;
    case menu::MenuIconId::Shelf: return LineIcon::Shelf;
    case menu::MenuIconId::Archive: return LineIcon::Archive;
    case menu::MenuIconId::Extract: return LineIcon::Extract;
    case menu::MenuIconId::DiskUsage: return LineIcon::DiskUsage;
    case menu::MenuIconId::Organizer: return LineIcon::Organizer;
    case menu::MenuIconId::RotateLeft: return LineIcon::RotateCcw;
    case menu::MenuIconId::RotateRight: return LineIcon::RotateCw;
    case menu::MenuIconId::Wallpaper: return LineIcon::Wallpaper;
    case menu::MenuIconId::Bookmark: return LineIcon::Star;
    case menu::MenuIconId::Close: return LineIcon::Close;
    case menu::MenuIconId::Pin: return LineIcon::Pin;
    case menu::MenuIconId::Check: return LineIcon::Check;
    case menu::MenuIconId::Search: return LineIcon::Search;
    case menu::MenuIconId::Unmount: return LineIcon::Unmount;
    }
    return std::nullopt;
}

[[nodiscard]] Color rgba8_to_color(appearance::Rgba8 c) noexcept {
    return Color{static_cast<float>(c.r) / 255.0F, static_cast<float>(c.g) / 255.0F,
                 static_cast<float>(c.b) / 255.0F, static_cast<float>(c.a) / 255.0F};
}

void localize_items(std::vector<menu::Item>& items) {
    for (menu::Item& item : items) {
        if (item.label.empty() && !item.label_key.empty()) {
            item.label = std::string(tr(item.label_key));
        }
        if (item.kind == menu::Item::Kind::Submenu) {
            localize_items(item.children);
        }
    }
}

std::string lookup_shortcut_cb(void* user, std::string_view command, std::uint64_t arg) {
    const auto* km = static_cast<const Keymap*>(user);
    if (km == nullptr) {
        return {};
    }
    return primary_shortcut_text(*km, command, arg, arg == 0);
}

bool is_selectable_item(const menu::Item& item) noexcept {
    return item.enabled && item.kind != menu::Item::Kind::Separator &&
           item.kind != menu::Item::Kind::Note;
}

MenuAction make_item_action(const menu::Item& item) {
    MenuAction act;
    if (item.kind == menu::Item::Kind::OpenWith) {
        act.kind = MenuAction::Kind::OpenWith;
        act.handler_id = item.handler_id;
    } else if (item.kind == menu::Item::Kind::TagToggle) {
        act.kind = MenuAction::Kind::ToggleTag;
        act.tag_id = item.payload;
    } else {
        act.kind = MenuAction::Kind::Command;
        act.command = item.command;
    }
    return act;
}

template <typename Fn>
void visit_items_by_id(std::vector<menu::Item>& items, std::string_view id, Fn&& fn) {
    for (menu::Item& item : items) {
        if (item.id == id) {
            fn(item);
        }
        if (item.kind == menu::Item::Kind::Submenu) {
            visit_items_by_id(item.children, id, fn);
        }
    }
}

void trim_seps_local(std::vector<menu::Item>& items) {
    std::vector<menu::Item> clean;
    clean.reserve(items.size());
    for (menu::Item& item : items) {
        if (item.kind == menu::Item::Kind::Separator) {
            if (clean.empty() || clean.back().kind == menu::Item::Kind::Separator) {
                continue;
            }
        }
        clean.push_back(std::move(item));
    }
    while (!clean.empty() && clean.back().kind == menu::Item::Kind::Separator) {
        clean.pop_back();
    }
    items = std::move(clean);
}

} // namespace

void ContextMenuOverlay::open(menu::MenuKind kind, const CommandRegistry& registry,
                              const Keymap& keymap, const CommandContext& context,
                              const menu::Target& target, const menu::Pins& pins, float anchor_x,
                              float anchor_y, bool has_open_with_targets) {
    open_ = true;
    kind_ = kind;
    anchor_x_ = anchor_x;
    anchor_y_ = anchor_y;
    pins_ = pins;
    submenu_open_ = false;
    sub_highlighted_.reset();
    scroll_y_ = 0.0F;
    sub_scroll_y_ = 0.0F;
    last_box_ = RectF{};
    last_sub_box_ = RectF{};
    query_.set({});
    field_scroll_ = 0.0F;

    quick_actions_ = menu::build_quick_actions(kind, registry, context, target);
    for (menu::QuickAction& qa : quick_actions_) {
        if (qa.label.empty() && !qa.label_key.empty()) {
            qa.label = std::string(tr(qa.label_key));
        }
        const std::string_view cmd_name = to_string(qa.command.id);
        qa.shortcut = primary_shortcut_text(keymap, cmd_name, qa.command.arg, qa.command.arg == 0);
    }

    raw_ = menu::build(kind, registry, context, target);
    for (menu::Item& item : raw_) {
        if (item.kind == menu::Item::Kind::Submenu && item.id == menu::kSubmenuOpenWith) {
            menu::Item note;
            note.kind = menu::Item::Kind::Note;
            note.label_key = has_open_with_targets ? "menu.loading" : "menu.no_apps";
            note.enabled = false;
            note.pinnable = false;
            item.children.push_back(std::move(note));
        }
    }
    localize_items(raw_);
    menu::apply_shortcuts(raw_, &lookup_shortcut_cb, const_cast<Keymap*>(&keymap));
    rebuild_arranged();
}

void ContextMenuOverlay::close() noexcept {
    open_ = false;
    submenu_open_ = false;
    highlighted_.reset();
    sub_highlighted_.reset();
    last_box_ = RectF{};
    last_sub_box_ = RectF{};
}

bool ContextMenuOverlay::hit_test(float x, float y) const noexcept {
    if (!open_) {
        return false;
    }
    if (last_box_.w > 0.0F && contains(last_box_, x, y)) {
        return true;
    }
    if (submenu_open_ && last_sub_box_.w > 0.0F && contains(last_sub_box_, x, y)) {
        return true;
    }
    return false;
}

void ContextMenuOverlay::set_open_with_handlers(const std::vector<openwith::Handler>& handlers) {
    if (!open_) {
        return;
    }
    auto update_sub = [&](std::vector<menu::Item>& list) {
        for (menu::Item& item : list) {
            if (item.kind != menu::Item::Kind::Submenu || item.id != menu::kSubmenuOpenWith) {
                continue;
            }
            item.children.clear();
            if (handlers.empty()) {
                menu::Item note;
                note.kind = menu::Item::Kind::Note;
                note.label = std::string(tr("menu.no_apps"));
                note.enabled = false;
                note.pinnable = false;
                item.children.push_back(std::move(note));
            } else {
                for (const openwith::Handler& h : handlers) {
                    menu::Item child;
                    child.kind = menu::Item::Kind::OpenWith;
                    child.id = "open_with:" + h.desktop_id;
                    child.label = h.name;
                    if (h.is_default) {
                        child.label += " (";
                        child.label += tr("openwith.default_badge");
                        child.label += ")";
                    }
                    child.handler_id = h.desktop_id;
                    child.pinnable = false;
                    child.icon = menu::MenuIconId::OpenWith;
                    item.children.push_back(std::move(child));
                }
            }
        }
    };
    update_sub(raw_);
    update_sub(arranged_);
    if (filtered_.active) {
        rebuild_filter();
    }
}

void ContextMenuOverlay::set_tag_items(const std::vector<TagMenuEntry>& tags) {
    if (!open_) {
        return;
    }
    auto update_tags = [&](std::vector<menu::Item>& list) {
        for (menu::Item& item : list) {
            if (item.kind != menu::Item::Kind::Submenu || item.id != menu::kSubmenuTags) {
                continue;
            }
            std::vector<menu::Item> tail;
            bool past_tags = false;
            for (menu::Item& existing : item.children) {
                if (existing.kind != menu::Item::Kind::TagToggle) {
                    past_tags = true;
                }
                if (past_tags) {
                    tail.push_back(std::move(existing));
                }
            }
            item.children.clear();
            if (tags.empty()) {
                menu::Item note;
                note.kind = menu::Item::Kind::Note;
                note.label = std::string(tr("menu.no_tags"));
                note.enabled = false;
                note.pinnable = false;
                item.children.push_back(std::move(note));
            } else {
                for (const TagMenuEntry& t : tags) {
                    menu::Item child;
                    child.kind = menu::Item::Kind::TagToggle;
                    child.id = "tag:" + t.id;
                    child.label = t.label;
                    child.pinnable = false;
                    child.checkable = true;
                    child.checked = t.checked;
                    child.swatch = t.color;
                    child.payload = t.id;
                    child.icon = menu::MenuIconId::Tag;
                    item.children.push_back(std::move(child));
                }
            }
            for (menu::Item& tl : tail) {
                item.children.push_back(std::move(tl));
            }
            trim_seps_local(item.children);
        }
    };
    update_tags(raw_);
    update_tags(arranged_);
    if (filtered_.active) {
        rebuild_filter();
    }
}

void ContextMenuOverlay::set_item_enabled(std::string_view id, bool enabled) {
    if (!open_) {
        return;
    }
    visit_items_by_id(raw_, id, [enabled](menu::Item& it) { it.enabled = enabled; });
    visit_items_by_id(arranged_, id, [enabled](menu::Item& it) { it.enabled = enabled; });
    for (menu::QuickAction& qa : quick_actions_) {
        if (qa.id == id) {
            qa.enabled = enabled;
        }
    }
    rebuild_filter();
}

void ContextMenuOverlay::set_item_checked(std::string_view id, bool checked) {
    if (!open_) {
        return;
    }
    visit_items_by_id(raw_, id, [checked](menu::Item& it) {
        it.checkable = true;
        it.checked = checked;
    });
    visit_items_by_id(arranged_, id, [checked](menu::Item& it) {
        it.checkable = true;
        it.checked = checked;
    });
    if (filtered_.active) {
        rebuild_filter();
    }
}

void ContextMenuOverlay::set_item_label(std::string_view id, std::string_view label) {
    if (!open_) {
        return;
    }
    visit_items_by_id(raw_, id, [label](menu::Item& it) { it.label = std::string(label); });
    visit_items_by_id(arranged_, id, [label](menu::Item& it) { it.label = std::string(label); });
    if (filtered_.active) {
        rebuild_filter();
    }
}

void ContextMenuOverlay::remove_item(std::string_view id) {
    if (!open_) {
        return;
    }
    auto erase_rec = [&](auto& self, std::vector<menu::Item>& items) -> void {
        std::erase_if(items, [id](const menu::Item& it) { return it.id == id; });
        for (menu::Item& it : items) {
            if (it.kind == menu::Item::Kind::Submenu) {
                self(self, it.children);
            }
        }
        trim_seps_local(items);
    };
    erase_rec(erase_rec, raw_);
    std::erase_if(quick_actions_, [id](const menu::QuickAction& qa) { return qa.id == id; });
    rebuild_arranged();
}

void ContextMenuOverlay::reapply_pins(const menu::Pins& pins) {
    if (!open_) {
        return;
    }
    pins_ = pins;
    rebuild_arranged();
}

void ContextMenuOverlay::rebuild_arranged() {
    arranged_ = menu::arrange(raw_, pins_);
    rebuild_filter();
}

void ContextMenuOverlay::query_changed() { rebuild_filter(); }

void ContextMenuOverlay::set_query(std::string_view text) {
    query_.set(text);
    rebuild_filter();
}

void ContextMenuOverlay::rebuild_filter() {
    submenu_open_ = false;
    sub_highlighted_.reset();
    scroll_y_ = 0.0F;
    sub_scroll_y_ = 0.0F;
    filtered_ = menu::filter(arranged_, query_.text());
    if (filtered_.active) {
        highlighted_ = filtered_.default_row;
    } else {
        highlighted_.reset();
        for (std::size_t i = 0; i < arranged_.size(); ++i) {
            if (is_selectable_item(arranged_[i]) && arranged_[i].danger != Danger::Destructive) {
                highlighted_ = i;
                break;
            }
        }
    }
}

void ContextMenuOverlay::move_highlight(int delta) {
    if (filtered_.active) {
        const std::size_t n = filtered_.rows.size();
        if (n == 0) {
            return;
        }
        if (!highlighted_) {
            highlighted_ = delta > 0 ? 0 : n - 1;
        } else {
            highlighted_ = (*highlighted_ + n + static_cast<std::size_t>(delta > 0 ? 1 : -1)) % n;
        }
        return;
    }
    const std::size_t n = arranged_.size();
    if (n == 0) {
        return;
    }
    std::size_t cur = highlighted_.value_or(delta > 0 ? n - 1 : 0);
    for (std::size_t step = 0; step < n; ++step) {
        cur = (cur + n + static_cast<std::size_t>(delta > 0 ? 1 : -1)) % n;
        if (is_selectable_item(arranged_[cur])) {
            highlighted_ = cur;
            return;
        }
    }
}

std::optional<MenuAction> ContextMenuOverlay::activate_highlighted() {
    if (!highlighted_) {
        return std::nullopt;
    }
    if (filtered_.active) {
        if (*highlighted_ >= filtered_.rows.size()) {
            return std::nullopt;
        }
        const menu::Item& item = filtered_.rows[*highlighted_].item;
        MenuAction act = make_item_action(item);
        close();
        return act;
    }
    if (*highlighted_ >= arranged_.size()) {
        return std::nullopt;
    }
    const menu::Item& item = arranged_[*highlighted_];
    if (item.kind == menu::Item::Kind::Submenu) {
        submenu_open_ = true;
        submenu_index_ = *highlighted_;
        sub_scroll_y_ = 0.0F;
        sub_highlighted_.reset();
        for (std::size_t i = 0; i < item.children.size(); ++i) {
            if (is_selectable_item(item.children[i]) &&
                item.children[i].danger != Danger::Destructive) {
                sub_highlighted_ = i;
                break;
            }
        }
        return std::nullopt;
    }
    if (!is_selectable_item(item)) {
        return std::nullopt;
    }
    MenuAction act = make_item_action(item);
    close();
    return act;
}

std::optional<MenuAction> ContextMenuOverlay::handle_key(KeyChord chord) {
    if (!open_) {
        return std::nullopt;
    }
    if (chord.key == Key::Escape && chord.mods == Modifiers::None) {
        if (submenu_open_) {
            submenu_open_ = false;
            sub_highlighted_.reset();
        } else if (!query_.text().empty()) {
            query_.set({});
            rebuild_filter();
        } else {
            close();
        }
        return std::nullopt;
    }
    if (submenu_open_ && submenu_index_ < arranged_.size()) {
        const auto& kids = arranged_[submenu_index_].children;
        if (chord.key == Key::Left && chord.mods == Modifiers::None) {
            submenu_open_ = false;
            sub_highlighted_.reset();
            return std::nullopt;
        }
        if ((chord.key == Key::Down || chord.key == Key::Up) && chord.mods == Modifiers::None &&
            !kids.empty()) {
            const int d = chord.key == Key::Down ? 1 : -1;
            std::size_t cur = sub_highlighted_.value_or(d > 0 ? kids.size() - 1 : 0);
            for (std::size_t s = 0; s < kids.size(); ++s) {
                cur = (cur + kids.size() + static_cast<std::size_t>(d > 0 ? 1 : -1)) % kids.size();
                if (is_selectable_item(kids[cur])) {
                    sub_highlighted_ = cur;
                    break;
                }
            }
            return std::nullopt;
        }
        if ((chord.key == Key::Enter || chord.key == Key::KeypadEnter) &&
            chord.mods == Modifiers::None && sub_highlighted_ && *sub_highlighted_ < kids.size()) {
            const menu::Item& c = kids[*sub_highlighted_];
            if (is_selectable_item(c)) {
                MenuAction act = make_item_action(c);
                close();
                return act;
            }
        }
        return std::nullopt;
    }
    if (chord.key == Key::Down && chord.mods == Modifiers::None) {
        move_highlight(1);
        return std::nullopt;
    }
    if (chord.key == Key::Up && chord.mods == Modifiers::None) {
        move_highlight(-1);
        return std::nullopt;
    }
    if (chord.key == Key::Right && chord.mods == Modifiers::None && !filtered_.active &&
        highlighted_ && *highlighted_ < arranged_.size() &&
        arranged_[*highlighted_].kind == menu::Item::Kind::Submenu) {
        return activate_highlighted();
    }
    if ((chord.key == Key::Enter || chord.key == Key::KeypadEnter) &&
        chord.mods == Modifiers::None) {
        return activate_highlighted();
    }
    return std::nullopt;
}

std::optional<MenuAction> ContextMenuOverlay::draw(const Painter& p, const Palette& pal,
                                                   const RectF& viewport,
                                                   const PointerInput& pointer) {
    if (!open_) {
        return std::nullopt;
    }
    Renderer& r = p.renderer();

    const float menu_w = std::round(p.px(kMenuWidth));
    const bool show_quick = !quick_actions_.empty() && !filtered_.active;
    const float quick_h = show_quick ? std::round(p.px(kQuickBarHeight)) : 0.0F;
    const float search_h = std::round(p.px(kSearchHeight));
    const float top_chrome_h = quick_h + search_h;
    const float row_h = std::round(p.px(kRowHeight));
    const float sep_h = std::round(p.px(kSepHeight));
    const float pad_v = std::round(p.px(6.0F));
    const float hair = std::max(1.0F, std::round(p.px(1.0F)));
    const float icon_sz = std::round(p.px(15.0F));
    const float icon_stroke = std::max(1.2F, p.px(1.4F));
    const float gutter_w = std::round(p.px(kIconGutter));

    float content_h = pad_v * 2.0F;
    if (filtered_.active) {
        if (filtered_.rows.empty()) {
            content_h += row_h;
        } else {
            for (const menu::Row& row : filtered_.rows) {
                if (row.separated_before) {
                    content_h += sep_h;
                }
                content_h += row_h;
            }
        }
    } else {
        for (const menu::Item& item : arranged_) {
            content_h += (item.kind == menu::Item::Kind::Separator) ? sep_h : row_h;
        }
    }

    const float max_menu_h = std::max(top_chrome_h + row_h * 3.0F, viewport.h - p.px(16.0F));
    const float menu_h = std::min(top_chrome_h + content_h, max_menu_h);
    const float body_h = std::max(0.0F, menu_h - top_chrome_h);
    const float max_scroll = std::max(0.0F, content_h - body_h);

    const float mx = std::clamp(
        anchor_x_, viewport.x + p.px(8.0F),
        std::max(viewport.x + p.px(8.0F), viewport.x + viewport.w - menu_w - p.px(8.0F)));
    const float my = std::clamp(
        anchor_y_, viewport.y + p.px(8.0F),
        std::max(viewport.y + p.px(8.0F), viewport.y + viewport.h - menu_h - p.px(8.0F)));
    const RectF box{std::floor(mx), std::floor(my), menu_w, menu_h};
    last_box_ = box;

    // Submenu geometry if open.
    RectF sub_box{0.0F, 0.0F, 0.0F, 0.0F};
    float sub_content_h = 0.0F;
    float sub_max_scroll = 0.0F;
    if (submenu_open_ && !filtered_.active && submenu_index_ < arranged_.size()) {
        float item_y = pad_v;
        for (std::size_t i = 0; i < submenu_index_; ++i) {
            item_y += (arranged_[i].kind == menu::Item::Kind::Separator) ? sep_h : row_h;
        }
        const float submenu_anchor_y = box.y + top_chrome_h + item_y - scroll_y_ - pad_v;
        const auto& kids = arranged_[submenu_index_].children;
        const float sw = std::round(p.px(kSubmenuWidth));
        sub_content_h = pad_v * 2.0F;
        if (kids.empty()) {
            sub_content_h += row_h;
        } else {
            for (const menu::Item& c : kids) {
                sub_content_h += (c.kind == menu::Item::Kind::Separator) ? sep_h : row_h;
            }
        }
        const float sh = std::min(sub_content_h, std::max(row_h * 3.0F, viewport.h - p.px(16.0F)));
        sub_max_scroll = std::max(0.0F, sub_content_h - sh);
        float sx = box.x + box.w + p.px(3.0F);
        if (sx + sw > viewport.x + viewport.w - p.px(8.0F)) {
            sx = std::max(viewport.x + p.px(8.0F), box.x - sw - p.px(3.0F));
        }
        const float sy = std::clamp(
            submenu_anchor_y, viewport.y + p.px(8.0F),
            std::max(viewport.y + p.px(8.0F), viewport.y + viewport.h - sh - p.px(8.0F)));
        sub_box = RectF{std::floor(sx), std::floor(sy), sw, sh};
    }
    last_sub_box_ = sub_box;

    const bool in_sub =
        submenu_open_ && sub_box.w > 0.0F && contains(sub_box, pointer.x, pointer.y);
    const bool in_main = contains(box, pointer.x, pointer.y);

    // Click outside both main menu and submenu closes.
    if ((pointer.pressed || pointer.right_pressed) && !in_main && !in_sub) {
        close();
        return std::nullopt;
    }

    // Mouse wheel scrolling on main menu or open submenu.
    if (pointer.wheel_y != 0.0F) {
        if (in_sub) {
            sub_scroll_y_ =
                std::clamp(sub_scroll_y_ - (pointer.wheel_y * row_h * 2.5F), 0.0F, sub_max_scroll);
        } else if (in_main) {
            scroll_y_ = std::clamp(scroll_y_ - (pointer.wheel_y * row_h * 2.5F), 0.0F, max_scroll);
        }
    }
    scroll_y_ = std::clamp(scroll_y_, 0.0F, max_scroll);
    sub_scroll_y_ = std::clamp(sub_scroll_y_, 0.0F, sub_max_scroll);

    // Keep keyboard-highlighted row visible when scrolling is active.
    if (highlighted_ && max_scroll > 0.0F && !in_main) {
        float hy = pad_v;
        if (filtered_.active) {
            for (std::size_t i = 0; i < *highlighted_ && i < filtered_.rows.size(); ++i) {
                if (filtered_.rows[i].separated_before) {
                    hy += sep_h;
                }
                hy += row_h;
            }
            if (*highlighted_ < filtered_.rows.size() &&
                filtered_.rows[*highlighted_].separated_before) {
                hy += sep_h;
            }
        } else {
            for (std::size_t i = 0; i < *highlighted_ && i < arranged_.size(); ++i) {
                hy += (arranged_[i].kind == menu::Item::Kind::Separator) ? sep_h : row_h;
            }
        }
        if (hy < scroll_y_) {
            scroll_y_ = hy;
        } else if (hy + row_h > scroll_y_ + body_h) {
            scroll_y_ = std::min(max_scroll, hy + row_h - body_h);
        }
    }

    // Draw main menu card (Fluent soft-glass highlight + crisp border).
    const float rad = std::round(p.px(radius::lg));
    r.drop_shadow(box, rad, p.px(16.0F), p.px(4.0F), pal.shadow.with_alpha(0.36F));
    r.fill_rounded_rect(box, rad, pal.surface_raised);
    if (pal.glass_highlight.a > 0.0F) {
        r.fill_rounded_rect(RectF{box.x + hair, box.y + hair, box.w - 2.0F * hair, p.px(2.0F)}, rad,
                            pal.glass_highlight);
    }
    r.stroke_rounded_rect(box, rad, hair, pal.border);

    std::optional<MenuAction> action;
    std::string quick_tooltip;
    RectF quick_tooltip_anchor{};

    // 1. Top Quick Action icon strip.
    if (show_quick) {
        const float btn_sz = std::round(p.px(kQuickBtnSize));
        const auto n = static_cast<float>(quick_actions_.size());
        const float pad_x = std::round(p.px(8.0F));
        const float avail_w = box.w - (2.0F * pad_x);
        const float gap = n > 1.0F ? std::clamp(std::floor((avail_w - n * btn_sz) / (n - 1.0F)),
                                                p.px(2.0F), p.px(10.0F))
                                   : 0.0F;
        float qx = box.x + pad_x;
        const float qy = std::round(box.y + (quick_h - btn_sz) * 0.5F);
        const float q_icon = std::round(p.px(16.0F));

        for (const menu::QuickAction& qa : quick_actions_) {
            const RectF br{qx, qy, btn_sz, btn_sz};
            const bool hov = qa.enabled && contains(br, pointer.x, pointer.y);
            const bool is_danger =
                qa.danger == Danger::Destructive || qa.icon == menu::MenuIconId::Trash;
            if (hov) {
                r.fill_rounded_rect(br, p.px(radius::sm + 1.0F),
                                    is_danger ? pal.danger_surface : pal.control_hover);
                if (submenu_open_ && !in_sub) {
                    submenu_open_ = false;
                }
                quick_tooltip = qa.label;
                if (!qa.shortcut.empty()) {
                    quick_tooltip += "  (";
                    quick_tooltip += qa.shortcut;
                    quick_tooltip += ")";
                }
                quick_tooltip_anchor = br;
                if (pointer.pressed) {
                    MenuAction qact;
                    qact.kind = MenuAction::Kind::Command;
                    qact.command = qa.command;
                    close();
                    return qact;
                }
            }
            const Color ic = !qa.enabled          ? pal.text_muted
                             : (hov && is_danger) ? pal.danger
                                                  : (hov ? pal.text_primary : pal.text_secondary);
            if (const auto li = to_line_icon(qa.icon)) {
                draw_line_icon(r, *li, std::round(br.center_x() - q_icon * 0.5F),
                               std::round(br.center_y() - q_icon * 0.5F), q_icon, icon_stroke, ic,
                               pal.surface_raised);
            }
            qx += btn_sz + gap;
        }
        r.fill_rect(RectF{box.x + p.px(8.0F), box.y + quick_h - hair, box.w - p.px(16.0F), hair},
                    pal.divider.a > 0.0F ? pal.divider : pal.border);
    }

    // 2. Live search field.
    const float search_y = box.y + quick_h;
    const RectF search_box{box.x + p.px(10.0F), search_y + p.px(3.0F), box.w - p.px(20.0F),
                           search_h - p.px(6.0F)};
    TextFieldStyle fs;
    fs.text = &type::body;
    fs.caret_height_dp = 14.0F;
    draw_text_field(p, pal, query_, search_box, tr("menu.search_placeholder"), field_scroll_, fs);
    r.fill_rect(RectF{box.x, search_y + search_h - hair, box.w, hair}, pal.border);

    // Helper to draw left gutter (swatch, checkmark, or LineIcon) for any menu or submenu row.
    auto draw_row_gutter = [&](const menu::Item& item, const RectF& row_rect, const Color& fg,
                               bool hovered) {
        const float gx = std::round(row_rect.x + p.px(7.0F));
        const float gy = std::round(row_rect.center_y() - icon_sz * 0.5F);
        const Color bg = hovered ? pal.selection : pal.surface_raised;
        if (item.swatch.has_value()) {
            const float cx = std::round(gx + icon_sz * 0.5F);
            const float cy = std::round(row_rect.center_y());
            const float dot_r = std::round(p.px(5.0F));
            r.fill_circle(cx, cy, dot_r + hair,
                          pal.tag_dot_border.a > 0.0F ? pal.tag_dot_border : pal.border);
            r.fill_circle(cx, cy, dot_r, rgba8_to_color(*item.swatch));
            return;
        }
        if (item.checkable && item.checked) {
            draw_line_icon(r, LineIcon::Check, gx, gy, icon_sz, std::max(1.5F, p.px(1.7F)),
                           item.enabled ? pal.accent : pal.text_muted, bg);
            return;
        }
        if (const auto li = to_line_icon(item.icon)) {
            const Color ic = !item.enabled ? pal.text_muted
                             : item.danger == Danger::Destructive
                                 ? pal.danger
                                 : (hovered ? fg : pal.text_secondary);
            draw_line_icon(r, *li, gx, gy, icon_sz, icon_stroke, ic, bg);
        }
    };

    // 3. Main menu scrollable body.
    const RectF body_clip{box.x + hair, box.y + top_chrome_h, box.w - 2.0F * hair,
                          std::max(0.0F, box.h - top_chrome_h - hair)};
    r.set_clip(body_clip);

    float y = box.y + top_chrome_h + pad_v - scroll_y_;

    auto draw_item_row = [&](const menu::Item& item, std::size_t idx, bool is_filtered,
                             std::string_view parent_label,
                             const std::vector<search::HighlightRange>& hl) {
        const RectF row_rect{box.x + p.px(4.0F), y, box.w - p.px(8.0F), row_h};
        if (row_rect.bottom() < body_clip.y || row_rect.y > body_clip.bottom()) {
            y += row_h;
            return;
        }
        const bool sel = is_selectable_item(item);
        const bool hov = sel && contains(body_clip, pointer.x, pointer.y) &&
                         contains(row_rect, pointer.x, pointer.y);
        if (hov) {
            highlighted_ = idx;
            if (!is_filtered && item.kind == menu::Item::Kind::Submenu) {
                if (!submenu_open_ || submenu_index_ != idx) {
                    submenu_open_ = true;
                    submenu_index_ = idx;
                    sub_scroll_y_ = 0.0F;
                    sub_highlighted_.reset();
                }
            } else if (!is_filtered && !in_sub) {
                submenu_open_ = false;
            }
        }
        const bool hi = highlighted_.has_value() && *highlighted_ == idx;
        if (hi && sel) {
            r.fill_rounded_rect(row_rect, p.px(radius::sm), pal.selection);
        }

        // Pin toggle button on the right for pinnable rows.
        float right_edge = row_rect.x + row_rect.w - p.px(8.0F);
        bool clicked_pin = false;
        if (item.pinnable && item.kind == menu::Item::Kind::Command && (item.pinned || hov)) {
            const float pw = std::round(p.px(kPinButtonWidth));
            const RectF pin_rect{right_edge - pw + p.px(2.0F), row_rect.y + p.px(3.0F),
                                 pw - p.px(2.0F), row_rect.h - p.px(6.0F)};
            if (contains(pin_rect, pointer.x, pointer.y)) {
                r.fill_rounded_rect(pin_rect, p.px(4.0F), pal.control_hover);
                if (pointer.pressed) {
                    clicked_pin = true;
                    MenuAction pin_act;
                    pin_act.kind = MenuAction::Kind::TogglePin;
                    pin_act.pin_id = item.id;
                    action = std::move(pin_act);
                }
            }
            const ShapedText star = p.shape(type::caption, item.pinned ? "★" : "☆");
            p.draw(star, pin_rect.x + (pin_rect.w - star.width()) * 0.5F,
                   row_rect.y + row_h * 0.66F, item.pinned ? pal.accent : pal.text_muted);
            right_edge = pin_rect.x - p.px(6.0F);
        }

        // Right-aligned checkmark for checked swatch rows, submenu chevron, or shortcut.
        if (item.swatch.has_value() && item.checked) {
            const float csz = std::round(p.px(13.0F));
            draw_line_icon(r, LineIcon::Check, right_edge - csz,
                           std::round(row_rect.center_y() - csz * 0.5F), csz,
                           std::max(1.5F, p.px(1.7F)), pal.accent,
                           hi ? pal.selection : pal.surface_raised);
            right_edge -= csz + p.px(8.0F);
        } else if (item.kind == menu::Item::Kind::Submenu) {
            draw_chevron(r, right_edge - p.px(4.0F), row_rect.center_y(), p.px(4.2F),
                         Direction::Right, std::max(1.2F, p.px(1.4F)), pal.text_muted);
            right_edge -= p.px(12.0F);
        } else if (!item.shortcut.empty()) {
            const ShapedText sc = p.shape(type::caption, item.shortcut);
            p.draw(sc, right_edge - sc.width(), row_rect.y + row_h * 0.66F, pal.text_muted);
            right_edge -= sc.width() + p.px(10.0F);
        }

        const Color fg = !item.enabled
                             ? pal.text_muted
                             : (item.danger == Danger::Destructive ? pal.danger : pal.text_primary);
        draw_row_gutter(item, row_rect, fg, hi && sel);

        float lx = row_rect.x + gutter_w + p.px(4.0F);
        const float baseline = std::round(row_rect.y + row_h * 0.66F);
        if (!parent_label.empty()) {
            const std::string pre = std::string(parent_label) + " › ";
            const ShapedText pt = p.shape(type::caption, pre);
            p.draw(pt, lx, baseline, pal.text_muted);
            lx += pt.width();
        }
        const float avail = std::max(0.0F, right_edge - lx);
        const std::string fitted =
            TextFitter::elide(p, type::body, item.label, avail, Elide::Middle);
        const ShapedText lt = p.shape(type::body, fitted);
        if (!hl.empty() && fitted == item.label) {
            std::vector<std::pair<std::uint32_t, std::uint32_t>> ranges;
            ranges.reserve(hl.size());
            for (const search::HighlightRange& hr : hl) {
                ranges.emplace_back(hr.begin, hr.end);
            }
            p.draw_highlighted(lt, lx, baseline, fg, pal.match, pal.match, ranges,
                               item.label.size());
        } else {
            p.draw(lt, lx, baseline, fg);
        }

        if (hov && pointer.pressed && !clicked_pin && item.kind != menu::Item::Kind::Submenu) {
            highlighted_ = idx;
            action = activate_highlighted();
        }
        y += row_h;
    };

    if (filtered_.active) {
        if (filtered_.rows.empty()) {
            const ShapedText et = p.shape(type::body, tr("menu.empty"));
            p.draw(et, box.x + gutter_w + p.px(4.0F), y + row_h * 0.66F, pal.text_muted);
        } else {
            for (std::size_t i = 0; i < filtered_.rows.size(); ++i) {
                const menu::Row& row = filtered_.rows[i];
                if (row.separated_before) {
                    r.fill_rect(RectF{box.x + p.px(8.0F), std::round(y + sep_h * 0.5F),
                                      box.w - p.px(16.0F), hair},
                                pal.divider.a > 0.0F ? pal.divider : pal.border);
                    y += sep_h;
                }
                draw_item_row(row.item, i, true, row.parent_label, row.highlights);
            }
        }
    } else {
        for (std::size_t i = 0; i < arranged_.size(); ++i) {
            const menu::Item& item = arranged_[i];
            if (item.kind == menu::Item::Kind::Separator) {
                r.fill_rect(RectF{box.x + p.px(8.0F), std::round(y + sep_h * 0.5F),
                                  box.w - p.px(16.0F), hair},
                            pal.divider.a > 0.0F ? pal.divider : pal.border);
                y += sep_h;
                continue;
            }
            draw_item_row(item, i, false, {}, {});
        }
    }
    r.set_clip(std::nullopt);

    // 4. Draw cascading submenu when expanded.
    if (submenu_open_ && !filtered_.active && submenu_index_ < arranged_.size() &&
        sub_box.w > 0.0F) {
        r.drop_shadow(sub_box, rad, p.px(14.0F), p.px(4.0F), pal.shadow.with_alpha(0.34F));
        r.fill_rounded_rect(sub_box, rad, pal.surface_raised);
        r.stroke_rounded_rect(sub_box, rad, hair, pal.border);

        const RectF sub_clip{sub_box.x + hair, sub_box.y + hair, sub_box.w - 2.0F * hair,
                             std::max(0.0F, sub_box.h - 2.0F * hair)};
        r.set_clip(sub_clip);
        float sy = sub_box.y + pad_v - sub_scroll_y_;
        const auto& kids = arranged_[submenu_index_].children;
        for (std::size_t i = 0; i < kids.size(); ++i) {
            const menu::Item& c = kids[i];
            if (c.kind == menu::Item::Kind::Separator) {
                r.fill_rect(RectF{sub_box.x + p.px(8.0F), std::round(sy + sep_h * 0.5F),
                                  sub_box.w - p.px(16.0F), hair},
                            pal.divider.a > 0.0F ? pal.divider : pal.border);
                sy += sep_h;
                continue;
            }
            const RectF cr{sub_box.x + p.px(4.0F), sy, sub_box.w - p.px(8.0F), row_h};
            if (cr.bottom() < sub_clip.y || cr.y > sub_clip.bottom()) {
                sy += row_h;
                continue;
            }
            const bool sel = is_selectable_item(c);
            const bool hov = sel && contains(sub_clip, pointer.x, pointer.y) &&
                             contains(cr, pointer.x, pointer.y);
            if (hov) {
                sub_highlighted_ = i;
            }
            const bool hi = sel && sub_highlighted_ && *sub_highlighted_ == i;
            if (hi) {
                r.fill_rounded_rect(cr, p.px(radius::sm), pal.selection);
            }
            float s_right = cr.right() - p.px(8.0F);
            if (c.swatch.has_value() && c.checked) {
                const float csz = std::round(p.px(13.0F));
                draw_line_icon(r, LineIcon::Check, s_right - csz,
                               std::round(cr.center_y() - csz * 0.5F), csz,
                               std::max(1.5F, p.px(1.7F)), pal.accent,
                               hi ? pal.selection : pal.surface_raised);
                s_right -= csz + p.px(8.0F);
            } else if (!c.shortcut.empty()) {
                const ShapedText sc = p.shape(type::caption, c.shortcut);
                p.draw(sc, s_right - sc.width(), cr.y + row_h * 0.66F, pal.text_muted);
                s_right -= sc.width() + p.px(8.0F);
            }
            const Color fg =
                !sel ? pal.text_muted
                     : (c.danger == Danger::Destructive ? pal.danger : pal.text_primary);
            draw_row_gutter(c, cr, fg, hi);

            const float slx = cr.x + gutter_w + p.px(4.0F);
            const std::string fitted = TextFitter::elide(
                p, type::body, c.label, std::max(0.0F, s_right - slx), Elide::Middle);
            const ShapedText ct = p.shape(type::body, fitted);
            p.draw(ct, slx, std::round(cr.y + row_h * 0.66F), fg);
            if (hov && pointer.pressed) {
                MenuAction act = make_item_action(c);
                close();
                action = std::move(act);
            }
            sy += row_h;
        }
        r.set_clip(std::nullopt);
    }

    // 5. Floating tooltip pill for hovered Quick Action icon.
    if (!quick_tooltip.empty()) {
        const ShapedText tt = p.shape(type::caption, quick_tooltip);
        const float tw = std::round(tt.width() + p.px(14.0F));
        const float th = std::round(p.px(22.0F));
        float tx = std::round(quick_tooltip_anchor.center_x() - tw * 0.5F);
        tx = std::clamp(tx, viewport.x + p.px(6.0F),
                        std::max(viewport.x + p.px(6.0F), viewport.right() - tw - p.px(6.0F)));
        float ty = quick_tooltip_anchor.y - th - p.px(6.0F);
        if (ty < viewport.y + p.px(4.0F)) {
            ty = quick_tooltip_anchor.bottom() + p.px(6.0F);
        }
        const RectF tip_rect{tx, ty, tw, th};
        r.drop_shadow(tip_rect, p.px(5.0F), p.px(8.0F), p.px(2.0F), pal.shadow.with_alpha(0.30F));
        r.fill_rounded_rect(tip_rect, p.px(5.0F), pal.surface_raised);
        r.stroke_rounded_rect(tip_rect, p.px(5.0F), hair, pal.border);
        p.draw(tt, std::round(tip_rect.x + p.px(7.0F)),
               std::round(tip_rect.center_y() + tt.cap_height() * 0.5F), pal.text_primary);
    }

    return action;
}

} // namespace navigator::ui

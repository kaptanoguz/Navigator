# Wave 1 Integration Note — `feat/gemini-context-menu` (Gemini)

## Summary of Delivered Changes

1. **Fluent + Searchable Unified Context Menu (`src/ui/menu/`):**
   - Implemented `menu::build_quick_actions()` for top Fluent Quick Action icon strips (`ListRow`: Cut, Copy, Paste into Folder, Rename, Duplicate, Move to Trash, Properties; `ListBackground`: New Folder, Paste, Refresh, Select All, Open Terminal, Properties; `TrashRow`: Restore, Delete Permanently).
   - Expanded `menu::build()` across all 12 `MenuKind`s (`ListRow`, `ListBackground`, `Tab`, `TabBar`, `SidebarPlace`, `SidebarBookmark`, `SidebarRecents`, `TrashRow`, `TrashBackground`, `Breadcrumb`, `SidebarTag`, `ShelfItem`) with `MenuIconId` icons, `checkable` toggles, and 7 cascading submenus (`submenu.open_with`, `submenu.new`, `submenu.view`, `submenu.sort`, `submenu.group`, `submenu.tags`, `submenu.compress`).
   - Upgraded `ContextMenuOverlay` (`context_menu_view.hpp` / `context_menu_view.cpp`):
     - Top Quick Action icon strip with hover tooltips (label + live shortcut) and danger tinting.
     - Crisp `LineIcon` left gutter, `LineIcon::Check` checkmarks for active toggles/radios, and colored circle swatches (`Rgba8`) for `TagToggle` items.
     - Full submenu separator, shortcut, icon, swatch, and `Command` / `OpenWith` / `ToggleTag` activation support, plus vertical scroll clamping (`scroll_y_` / `sub_scroll_y_`) and `hit_test(x, y)`.
     - Preserved all Phase 8 guarantees: type-ahead live search (`menu::filter` flattening all submenus), pin/unpin (`★`), right-aligned live shortcuts, and `M1`–`M7` destructive safety rules.

2. **Mouse Right-Click Wired Everywhere:**
   - `src/ui/browser/browser_view.cpp`: Smart-selects unselected Details rows or preserves multi-selection on `ptr.right_pressed`, emitting `Intent::Kind::OpenContextMenu` (`ListRow` / `ListBackground`, including empty folders in all view modes).
   - `src/ui/browser/browser_modes_view.cpp`: Wired smart-selection + `ListRow` / `ListBackground` / Miller ancestor `Breadcrumb` right-clicks across Grouped Details, Icon Grid, List Columns, Tree (including expanded child nodes), and Miller Columns.
   - `src/ui/browser/browser_chrome.cpp`: Wired `MenuKind::Breadcrumb` on breadcrumb segments and empty breadcrumb bar space.
   - `src/ui/trash/trash_view.cpp`: Wired smart-selection + `TrashRow` / `TrashBackground` right-clicks.
   - `src/ui/workspace/workspace_view.cpp` & `src/ui/sidebar/sidebar_view.cpp`: Replaced legacy `open_tab_menu` and legacy `sidebar_menu` popup calls with unified `ContextMenuOverlay` routing (`Tab`, `TabBar`, `SidebarPlace`, `SidebarBookmark`, `SidebarRecents`, `TrashBackground`, `Breadcrumb`).

3. **Shell Menu Routing & Fixes (`src/ui/shell/app.cpp` — Menu Scope Only):**
   - Wired `Intent::Kind::OpenContextMenu` and unified `sidebar_menu()` with `menu_target_path` support so path-specific menus (`Breadcrumb`, `Sidebar*`, expanded `Tree` rows) act on the clicked path.
   - Populated live checkmarks (`ViewMode`, `SortOptions`, `GroupBy`, `show_hidden`, `show_command_bar`, `recents_tracking`), context-aware archive extract / image action visibility, and tab close enablement.
   - Wired immediate `SortBy*`, `SortToggleDirection`, `SortToggleFoldersFirst`, and `ToggleCommandBar` commands.
   - Fixed two pre-existing Phase 8 shell bugs: `SDL_EVENT_TEXT_INPUT` now routes into `phase8_overlay_open()` fields instead of leaking to folder type-to-filter, and `draw_frame` masks background views when `overlay_open` is active (while allowing an outside right-click to switch context menu targets in one click).

## Hooks Ready for Wave 3 (`integrate/v0.2-release`)

- **Live `TagStore` population:** When `TagStore` (`src/core/tags.cpp`) is wired into `App::Impl` in Wave 3, call `context_menu.set_tag_items(...)` inside `open_context_menu_at()` with the user's `TagDef` list and checked states for `openwith_targets`, and handle `Intent::Kind::ToggleTagOnSelection` (`in.text` = `tag_id`) in `apply_intents()`.
- **Folder Sizes checkmark:** Call `context_menu.set_item_checked("view.toggle_folder_sizes", ...)` once Wave 2/3 folder-size state is connected.
- **Shelf & Tag Sidebar rows:** `MenuKind::ShelfItem` and `MenuKind::SidebarTag` are already built in `menu_model.cpp` and ready to be triggered by `ShelfView` and `SidebarView` in Wave 3.

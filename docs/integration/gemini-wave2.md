# Gemini Wave 2 Integration Note (`feat/gemini-browser-enhancements`)

## Summary of Wave 2 Deliverables

1. **Color Tags & On-Demand Recursive Folder Sizes in `BrowserModel` & All 5 Browser Views:**
   - Added `src/ui/browser/folder_size_worker.hpp` / `src/ui/browser/folder_size_worker.cpp` (registered in `src/ui/cmake/sources_menu.cmake`): cancellable `std::jthread` worker with `std::stop_token`, POSIX `(st_dev, st_ino)` hardlink deduplication, and symlink non-following.
   - Extended `BrowserModel` (`src/ui/browser/browser_model.hpp`, `browser_model.cpp`, `browser_model_search.cpp`):
     - `set_tag_store(const tags::TagStore*)`, `set_tag_filter(std::string_view)`, `clear_tag_filter()`, `tag_filter()`, `row_tags(row)`, `path_tags(path)`, live `TagStore::revision()` tracking in `frame_start()`, thread-safe `SearchWorker` + inline tag filtering, `Escape` step, and `CommandId::ClearTagFilter`.
     - `show_folder_sizes()`, `set_show_folder_sizes(bool)`, `toggle_folder_sizes()`, `folder_size(row)`, `folder_size_for_path(path)`, `folder_sizes_busy()`, `wait_folder_sizes(timeout)`, `selected_bytes()` inclusion for selected folders, and `CommandId::ToggleFolderSizes`.
   - Rendered crisp colored tag dots (`pal.tag_dot_border` ring + tag color fill) and computed folder sizes (or `"…"` while computing) across **Details** (`browser_view.cpp`), **Grouped Details**, **Icon Grid**, **List Columns**, **Tree**, and **Miller Columns** (`browser_modes_view.cpp`).

2. **Sidebar Color Tags Section & Tag Filtering (`src/ui/sidebar/`):**
   - Added `SidebarRowKind::Tag` and `SidebarTags` (`const tags::TagStore* store`, `active_tag_id`, `collapsed`) to `build_sidebar_rows(...)` (`sidebar_model.hpp`, `sidebar_model.cpp`). Default argument `{}` emits no Tags section so all Phase 4 tests remain unchanged.
   - Updated `SidebarView` (`sidebar_view.cpp`) to render colored tag dots, localized built-in tag names (`menu.tag.*`) / custom tag names, item counts, `"Manage"` header button (`CommandId::ManageTags`), narrow icon-only tag dots, left-click `Intent::Kind::FilterByTag` toggle, Tags header `Intent::Kind::SidebarToggleSection` (`index = layout::kSidebarSectionCount`), and right-click `Intent::Kind::SidebarTagMenu`.

3. **Folder Aliases (`@alias`) & Address-Bar Commands/URIs (`src/ui/path/`, `src/ui/workspace/`):**
   - Extended `PathEntry` (`path_entry.hpp`, `path_entry.cpp`) with `set_aliases(const aliases::AliasStore*)`, `set_commands_enabled(bool)`, `PathItem::Section::Aliases`, `@alias` prefix completions, `@alias/subpath` directory completions with `Tab` `@alias/` prefix preservation, `Enter` resolution, URI outcomes (`PathOutcome::is_uri` / `uri`), and safe path-first command disambiguation (`PathOutcome::is_command` / `command_argv` / `working_dir`) without modifying `PathOutcome::Kind` so `src/ui/shell/app.cpp` builds cleanly under `-Werror=switch`.
   - Updated `GotoPopup` (`goto_popup.cpp`) to render `Section::Aliases`, `@alias` link icons and target detail paths in both GoTo and the Address Bar dropdown, and `"Run command"` / `"Open location"` preview rows.

4. **Translations & Unit Tests:**
   - Added EN + TR translation keys in `src/ui/i18n/strings_menu.inc`.
   - Added unit tests in `tests/ui/wave2_browser_enhancements_test.cpp` (registered in `tests/ui/cmake/tests_menu.cmake`).

---

## Wave 3 (`integrate/v0.2-release`) Wiring Checklist for `app.cpp` & `workspace_view.hpp`

1. **Attach `TagStore` to Every `BrowserModel` Tab:**
   - Load `tags::load_tags(tags::tags_file(config_root))` into `App::Impl::tag_store` on startup and persist via `tags::save_tags(...)` on tag mutations / shutdown.
   - Whenever `Workspace` creates or restores a `BrowserModel` (or in `App::Impl::frame_start()` across live/all tabs), call `tab_model.set_tag_store(&tag_store)`.
   - Wire context-menu `MenuAction::tag_id` (`ToggleTag` / `AssignTag`) in `App::Impl::apply_menu_action` to `tag_store.toggle(p, act.tag_id)` for each target path and schedule atomic save.
   - Note: `CommandId::ToggleFolderSizes` and `CommandId::ClearTagFilter` are already handled inside `BrowserModel::execute()`, and `ContextMenuOverlay` checkmarks can read `active_browser()->show_folder_sizes()` and `tag_store.definitions()` / `tag_store.has_tag(...)`.

2. **Pass `SidebarTags` to `build_sidebar_rows` & Handle Tag Intents in `App::Impl`:**
   - Maintain `bool tags_section_collapsed = false;` in `App::Impl`.
   - Pass `SidebarTags{&tag_store, std::string(active_model.tag_filter()), tags_section_collapsed}` as the 6th argument of `build_sidebar_rows(...)`.
   - In `Intent::Kind::SidebarToggleSection`: if `in.index == layout::kSidebarSectionCount`, toggle `tags_section_collapsed = !tags_section_collapsed;`.
   - In `Intent::Kind::FilterByTag`: call `active_model.set_tag_filter(in.text)` (an empty `in.text` clears the tag filter).
   - In `Intent::Kind::SidebarTagMenu`: open `ContextMenuOverlay` or Cursor's `TagsPopup` for `in.text`.

3. **Attach `AliasStore` & `address_bar_commands` to `WorkspaceView`'s `PathEntry` Controllers:**
   - Load `aliases::load_aliases(aliases::aliases_file(config_root))` into `App::Impl::alias_store`.
   - Add a small forwarding method on `WorkspaceView`:
     ```cpp
     void set_path_options(const aliases::AliasStore* aliases, bool commands_enabled) noexcept {
         goto_.set_aliases(aliases);
         goto_.set_commands_enabled(commands_enabled);
         address_.set_aliases(aliases);
         address_.set_commands_enabled(commands_enabled);
     }
     ```
     and call `view.set_path_options(&alias_store, appearance_settings.address_bar_commands);` whenever appearance or aliases change.
   - In `App::Impl::apply_outcomes(const std::vector<PathOutcome>& outcomes)`:
     - Check `if (o.is_command)` first -> invoke Claude Wave 2's safe `fork/execvp` desktop command runner (`platform::spawn_address_command(o.command_argv, o.working_dir)`).
     - Check `if (o.is_uri)` -> mount/open GVfs URI or pass to `platform::open_uri(o.uri)`.
     - Otherwise fall through to existing `switch (o.kind)`.

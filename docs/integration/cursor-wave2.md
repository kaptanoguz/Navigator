# Cursor Wave 2 — Feature Views Integration Notes

Branch: `feat/cursor-feature-views`  
Owner: Cursor (Wave 2 Agent 3)  
Consumers: Wave 3 / Antigravity final integrator (`integrate/v0.2-release`)

This PR **does not** edit `src/ui/shell/app.cpp`, `src/app/main.cpp`, or root/UI CMake lists.
Wire the pieces below during Wave 3. All views use pure `…Frame` data + `Intent` / `CommandQueue`
outputs and Wave 0 headers only (no link to `src/ops` or `src/platform` implementations).

---

## What landed

| Area | Files |
|------|-------|
| Staging Shelf | `src/ui/shelf/shelf_view.hpp` / `.cpp` — collapsible strip, item list, drop-add, Copy/Move/Compress/Remove/Clear |
| Disk Usage | `src/ui/diskusage/disk_usage_view.hpp` / `.cpp` — squarified treemap (hover tip, drill-in), breadcrumb/up, largest list |
| Properties | `src/ui/properties/properties_view.*`, `hash_panel.*` — General / Permissions / Hashes tabs |
| Organizer | `src/ui/organizer/organizer_view.*` — rules list + mandatory dry-run table + Preview/Apply/Undo/Save |
| Tags popup | `src/ui/tags/tags_popup.*` — create / rename / recolor / delete |
| Slots | `src/ui/cmake/sources_views.cmake`, `src/ui/i18n/strings_views.inc`, `tests/ui/feature_views_test.cpp`, `tests/ui/cmake/tests_views.cmake` |

---

## 1. Members on `App::Impl`

```cpp
#include "shelf/shelf_view.hpp"
#include "diskusage/disk_usage_view.hpp"
#include "properties/properties_view.hpp"
#include "organizer/organizer_view.hpp"
#include "tags/tags_popup.hpp"

ui::ShelfView shelf_view_;
ui::DiskUsageView disk_usage_view_;
ui::PropertiesView properties_view_;
ui::OrganizerView organizer_view_;
ui::TagsPopup tags_popup_;

shelf::Shelf shelf_;                    // core model (already from Claude Wave 1)
tags::TagStore tag_store_;              // core model
std::vector<organizer::OrganizerRule> organizer_rules_;
std::optional<organizer::OrganizerPlan> organizer_plan_;
std::optional<properties::FileProperties> properties_;
std::vector<properties::LockerProcess> lockers_;
std::optional<properties::HashResult> hash_result_;
properties::HashProgress hash_progress_;
bool hashing_ = false;
std::optional<disk_usage::DiskNode> disk_root_;       // full scan tree
std::vector<const disk_usage::DiskNode*> disk_stack_; // drill-down path
std::vector<std::string> disk_crumbs_;
std::vector<disk_usage::FlatEntry> disk_largest_;
disk_usage::ScanProgress disk_progress_;
bool disk_scanning_ = false;
bool show_shelf_ = false;
bool show_disk_usage_ = false;
bool show_properties_ = false;
bool show_organizer_ = false;
bool show_tags_popup_ = false;
```

Heavy I/O (scan, hash, lockers, apply plan, chmod) must run on workers with `std::stop_token`;
poll results onto these fields each frame before `draw`.

---

## 2. Shelf strip

Reserve height under the browser (or above the status bar) when `show_shelf_` / appearance toggle:

```cpp
const float shelf_h = show_shelf_ ? shelf_view_.preferred_height(painter, /*expanded=*/true) : 0.F;
// subtract shelf_h from browser body; shelf bounds = full-width strip at bottom of content

ui::ShelfFrame sf{
    .painter = painter,
    .palette = pal,
    .pointer = pointer,
    .queue = queue,
    .intents = intents,
    .bounds = shelf_rect,
    .items = shelf_.items(),
    .visible = show_shelf_,
    .enabled = !modal_overlay,
    .expanded = true,
    .selected_index = shelf_selected_,
    .icon_pack = icon_pack_.empty() ? nullptr : &icon_pack_,
    .drop_hover = dnd_over_shelf_,
};
shelf_view_.draw(sf);
```

| Intent / Command | Wave 3 action |
|------------------|---------------|
| `CommandId::ToggleShelf` | flip `show_shelf_` |
| `CommandId::ShelfAddSelection` / `Intent::ShelfAddPaths` | `shelf_.add` / `add_paths` from selection or DnD paths |
| `Intent::ShelfRemoveAt` | `shelf_.remove_at(index)` |
| `Intent::ShelfReorder` | `shelf_.move_item(row, row_last)` |
| `Intent::ShelfOpenItem` | navigate / new tab to `shelf_.items()[index].path` |
| `Intent::ShelfItemMenu` | open context menu at (x,y) for that item |
| `CommandId::ShelfCopyHere` / `MoveHere` / `CompressHere` | enqueue ops into active folder from `shelf_.paths()` |
| `CommandId::ShelfClear` | `shelf_.clear()` |

---

## 3. Disk Usage overlay / tab

On `CommandId::OpenDiskUsage`, show the panel and start `disk_usage::scan_disk_usage` off-thread.

```cpp
const disk_usage::DiskNode* node =
    disk_stack_.empty() ? (disk_root_ ? &*disk_root_ : nullptr) : disk_stack_.back();

ui::DiskUsageFrame df{
    .painter = painter,
    .palette = pal,
    .pointer = pointer,
    .intents = intents,
    .body = overlay_body,
    .node = node,
    .breadcrumbs = disk_crumbs_,
    .largest = disk_largest_,
    .progress = disk_scanning_ ? &disk_progress_ : nullptr,
    .scanning = disk_scanning_,
    .enabled = true,
    .use_disk_bytes = true,
};
disk_usage_view_.draw(df);
```

| Intent | Wave 3 action |
|--------|---------------|
| `DiskUsageDrillDown` | push child node for `intent.path` onto `disk_stack_`, refresh crumbs + `flatten_largest` |
| `DiskUsageUp` | pop stack (or jump to crumb `index`); refresh list |
| `DiskUsageRescan` | restart worker scan on root |
| `DiskUsageCancel` | request stop on scan `stop_source` |
| `DiskUsageOpenPath` | navigate browser to `intent.path` |
| `DiskUsageClose` | hide overlay / cancel scan |

Use `disk_usage::squarify_children` only inside the view (already done). Wave 3 fills `largest` via
`disk_usage::flatten_largest(*node, 100, /*include_directories=*/true)`.

---

## 4. Properties panel (`Alt+Enter` / `CommandId::ShowProperties`)

Load `properties::read_file_properties` + tags + optional lockers on a worker; set `show_properties_`.

```cpp
ui::PropertiesFrame pf{
    .painter = painter,
    .palette = pal,
    .pointer = pointer,
    .intents = intents,
    .bounds = props_rect,
    .props = properties_ ? &*properties_ : nullptr,
    .available_tags = tag_store_.definitions(),
    .assigned_tag_ids = assigned_ids_for_path, // from tag_store_.tag_ids_for(path)
    .lockers = lockers_,
    .hash_result = hash_result_ ? &*hash_result_ : nullptr,
    .hash_progress = hash_progress_,
    .hashing = hashing_,
    .enabled = true,
    .now = clock_now(),
};
properties_view_.draw(pf);
```

| Intent | Wave 3 action |
|--------|---------------|
| `PropertiesSelectTab` | optional: persist last tab |
| `PropertiesApplyMode` | `properties::apply_posix_mode(path, PosixMode{intent.index}, intent.additive)` off-thread |
| `PropertiesStartHash` | `properties::compute_hashes` off-thread; stream `HashProgress` |
| `PropertiesCancelHash` | stop hash `stop_source` |
| `PropertiesRefreshLockers` | `properties::find_locking_processes` off-thread |
| `PropertiesToggleTag` | `tag_store_.toggle(path, intent.text)` + persist |
| `PropertiesClose` | hide panel; cancel hash |
| `CopyText` (from hash Copy) | SDL clipboard |

Route keyboard into `properties_view_.hash_panel().compare_edit()` while the Hashes tab / compare
field is focused (`WidgetId::PropsCompareField`).

---

## 5. Folder Organizer (`CommandId::OpenOrganizer`)

```cpp
ui::OrganizerFrame of{
    .painter = painter,
    .palette = pal,
    .pointer = pointer,
    .intents = intents,
    .body = organizer_rect,
    .rules = organizer_rules_,
    .plan = organizer_plan_ ? &*organizer_plan_ : nullptr,
    .enabled = true,
    .can_undo = ops_engine.can_undo(),
    .selected_rule = organizer_view_.selected_rule(),
};
organizer_view_.draw(of);
```

| Intent | Wave 3 action |
|--------|---------------|
| `OrganizerPreview` | `organizer_plan_ = organizer::dry_run_plan(root, entries, rules, now)` (**required** before Apply) |
| `OrganizerApply` | only if `plan->can_apply()`; `organizer::apply_organizer_plan` via ops queue |
| `OrganizerUndo` | ops undo of last organizer batch |
| `OrganizerSaveRules` | persist via `organizer::save_rules`; if `additive && index == npos`, open “new rule” editor |
| `OrganizerClose` | hide view |

Do **not** enable Apply until a successful Preview produced `ready_count > 0` and `invalid_count == 0`
(the view already disables the button via `plan->can_apply()`).

---

## 6. Tags popup (`CommandId::ManageTags`)

```cpp
ui::TagsPopupFrame tf{
    .painter = painter,
    .palette = pal,
    .pointer = pointer,
    .intents = intents,
    .bounds = centered_popup_rect, // ~360×420
    .tags = tag_store_.definitions(),
    .visible = show_tags_popup_,
    .enabled = true,
};
tags_popup_.draw(tf);
```

| Intent | Wave 3 action |
|--------|---------------|
| `CreateTag` | `tag_store_.create_tag(text, unpack_rgba8(index))` + save |
| `UpdateTag` | `rename_tag` + `recolor_tag` from `text` / `text2` / `index` |
| `DeleteTag` | `tag_store_.delete_tag(text)` (built-ins rejected by core) |
| `CloseTagsPopup` | `show_tags_popup_ = false`; `tags_popup_.reset_editor()` |

Focus keyboard into `tags_popup_.name_edit()` while the popup is open.

---

## 7. i18n

All feature-view strings live in `src/ui/i18n/strings_views.inc` (already `#include`d from
`i18n.cpp`). Plural bases: `shelf.items`, `organizer.ready`, `organizer.collisions` (`.one` / `.other`).

---

## 8. Verification already done on this branch

- `bash scripts/check-format.sh`
- `cmake --preset dev && cmake --build --preset dev && ctest --preset dev`
- `clang-18` configure/build + `bash scripts/run-tidy.sh build/clang`
- `SDL_VIDEODRIVER=x11 xvfb-run -a ./build/dev/src/app/navigator --frames 120`

(Run the same gates after Wave 3 wiring.)

---

## Deferred to Wave 3

- All `app.cpp` / `main.cpp` layout reservation and intent routing above.
- Worker orchestration for disk scan, hashes, lockers, chmod, organizer apply.
- Full rule editor UI for Organizer “Add Rule” (view emits a SaveRules sentinel; editor TBD).
- Shelf DnD path list plumbing from the existing file-drag pipeline into `drop_hover` + `ShelfAddPaths`.
- Optional: persist Properties last tab and Shelf expanded state in session.

# Claude Code — Wave 1 integration note (`feat/claude-core-features`)

Scope: pure C++20/23 engines in `src/core/` for the frozen Wave 0 contracts, plus Catch2 tests in
`tests/core/`. No SDL, GIO, UI, `src/platform` or `src/ops` dependency. No header was changed;
the only build files touched are `src/core/CMakeLists.txt` and `tests/core/CMakeLists.txt`.

## What landed

| Contract | Implementation | Tests |
|---|---|---|
| `navigator/tags.hpp` | `src/core/tags.cpp` | `tests/core/tags_test.cpp` |
| `navigator/shelf.hpp` | `src/core/shelf.cpp` | `tests/core/shelf_test.cpp` |
| `navigator/disk_usage.hpp` (pure part) | `src/core/treemap.cpp` | `tests/core/treemap_test.cpp` |
| `navigator/organizer.hpp` (planner + JSON) | `src/core/organizer.cpp` | `tests/core/organizer_test.cpp` |
| `navigator/aliases.hpp` (store + JSON) | `src/core/aliases.cpp` | `tests/core/aliases_test.cpp` |
| `navigator/aliases.hpp` (address bar) | `src/core/path_input.cpp` (`tokenize_command`, `classify_address_input`) | `tests/core/aliases_test.cpp` |
| `navigator/appearance.hpp` (v0.2.0 fields) | `src/core/appearance.cpp` | `tests/core/appearance_test.cpp` |

Not in this wave (owned by `src/ops`, Wave 2): `scan_disk_usage`, `measure_folder_size`,
`apply_organizer_plan`. Until they land, linking a caller of those three symbols fails.

## Behaviour decisions the UI should know

### Tags (`tags.json`)
- Built-in ids: `red orange yellow green blue purple gray`; English names `Red`…`Gray` are stored
  in the definition. The UI may show a translated label for built-ins whose name is unchanged.
- `create_tag`: name is trimmed; empty, > 64 bytes, or a duplicate name (case-insensitive via
  `fs::fold_name`) is rejected (`InvalidArgument` / `AlreadyExists`). Without `preferred_id` the id
  is an ASCII slug of the name (`"Work Stuff!"` → `work-stuff`, collisions get `-2`, `-3`, a name
  with no ASCII letters gives `tag`).
- Built-in tags can be renamed, recolored and deleted.
- Assigned ids per path are kept in definition order, so `tag_ids_for()` / `tags_for()` order is
  stable everywhere.
- Keys are `path_input::normalize_absolute()` for absolute paths. `relocate(old, new)` moves the
  path and everything beneath it and merges with tags already at the destination;
  `remove_missing()` also drops descendants of a removed folder.
- JSON: `{"version":1,"tags":[{id,name,color,builtin}],"assignments":[{path,tags}]}`, paths in the
  shared `<bytes>` form (non-UTF-8 → `{"hex": …}`). Without a `tags` array the defaults are kept;
  an explicit array is authoritative (built-ins missing from it are deleted). Unknown tag ids in
  assignments are dropped. `load_tags` returns `NotFound` for a missing file (start from
  `TagStore()`), and moves a corrupt file to `tags.json.bad`.

### Shelf
- Paths are normalized the same way; duplicates (after normalization) are ignored, capacity
  `kMaxShelfItems`. `display_name` defaults to the file name.
- `relocate` updates items at or beneath the old path and dedupes (first occurrence keeps its
  slot). `prune_missing()` uses `lstat` semantics (a dangling symlink stays) and only drops on
  `ENOENT`/`ENOTDIR`; it blocks, so call it on a worker.
- The shelf has no persistence contract in Wave 0 (in-memory per session).

### Treemap
- `squarify()` returns rectangles in descending-weight order (ties: input order), covering the
  bounds exactly; `child_index` maps back to the input. Zero weights are omitted.
- `flatten_largest()` excludes the root itself; `fraction` is relative to the root's bytes.

### Organizer
- `match_glob`: `*` / `?` over code points, ASCII case-insensitive.
- `Extension` and `FileKind` patterns accept a list (`"jpg, png;webp"`), leading dots ignored.
- `matches_rule` is false for a rule with no conditions, a disabled rule, entries with
  `metadata_error`, hidden entries (unless `include_hidden`) and folders (unless
  `include_directories`). Age conditions never match an unknown mtime.
- Templates: `{name}` is the stem for files (whole name for folders), `{ext}` has no dot,
  `{year}/{month}/{day}` are the **UTC** date of mtime (zero-padded; `unknown` when mtime is
  unknown). Unknown placeholders stay literal.
- `dry_run_plan`: first enabled matching rule wins. `MoveToFolder` targets must be relative with
  no `..` component and no NUL (else `InvalidTarget`); the final destination must stay strictly
  inside `root`; moving a folder into itself is `InvalidTarget`. `Rename` targets must be a plain
  file name. Destination == source is `NoChange` (counted in no counter). `Collision` is set when
  two steps share a destination, or a rename target is the name of another entry in `entries`
  (the planner is pure: it only knows the listing it was given; `apply_organizer_plan` must still
  resolve on-disk conflicts). `skipped_count` = entries no rule matched.
- JSON `organizer_rules.json`: enums are snake_case tokens (`name_glob`, `file_kind`,
  `older_than_days`, `move_to_folder`, `rename`, `move_to_trash`, …). A rule with an unreadable
  condition or action is dropped entirely (never silently broadened); duplicate ids keep the first.

### Aliases and address bar
- Alias names: optional leading `@`, trimmed, ≤ 64 bytes, no `/`, whitespace or NUL; case-sensitive
  lookup; stored sorted by name. Targets must be absolute and are normalized.
- `resolve_alias_path("@proj/a/../b")` normalizes lexically (may leave the alias folder, like `~`).
- `complete()` matches prefixes case-insensitively (`fs::fold_name`); `max_results == 0` acts as 1.
- `tokenize_command`: POSIX-like quoting (single quotes literal; in double quotes `\` escapes only
  `$`, the backtick, `"`, `\` and newline; outside quotes `\` escapes any byte; backslash-newline is a
  continuation; a trailing lone `\` is literal). No expansion or globbing.
- `classify_address_input`: URI = `scheme://` with an RFC 3986 scheme. An unknown `@alias` falls
  through to the normal rules (so with commands enabled `@foo` is a Command). `raw` is the
  untrimmed input. **Executing** a Command (spawn, cwd, confirmation) is Wave 2
  (`desktop_actions.cpp`).

### Appearance
- New JSON keys: `backdrop` (`solid|soft_tint|glass_wash`), `accent_override` (`"#RRGGBB"` or
  `null`), `follow_system_accent`, `icon_pack`, `show_command_bar`, `address_bar_commands`. Old
  files without them load with the defaults.
- Extra normalization on load/save (beyond the header's inline `normalize()`): `theme_id` is
  trimmed; `accent_override` is forced opaque; `icon_pack` must be a single path component (`""`,
  `.`, `..`, anything with `/` or NUL → built-in icons), so `theme_icons_dir()` cannot escape
  `themes/`.
- `list_custom_themes()` now skips files whose id is any built-in id (previously only
  `dark`/`light`), so a user `nord.json` does not duplicate the built-in Nord. The existing test
  was updated to use a non-built-in id (`frost`).

## Wiring for the integrator (`src/ui`, `src/app` — not touched here)
1. Load at startup / save at quit: `tags::load_tags(tags::tags_file(cfg))`,
   `aliases::load_aliases(aliases::aliases_file(cfg))`,
   `organizer::load_rules(organizer::rules_file(cfg))`; treat `NotFound` as "use defaults".
2. Call `TagStore::relocate` / `Shelf::relocate` from the ops completion handler for
   moves/renames, and `remove_missing` after deletes/trash.
3. Address bar Enter: `classify_address_input(text, aliases, settings.address_bar_commands,
   exists)`; `Path` with `alias_expanded_path` navigates there, other `Path` goes through
   `path_input::resolve_input`; `Uri` to the GVfs/mount layer; `Command` to Wave 2.
4. Treemap view: `sort_tree_by_size` once after a scan, then `squarify_children` per drawn level.

## Contract notes (no header change made)
- `TagStore::empty()` is declared `noexcept` but can only be built through `TagStore()`, which
  allocates the 7 defaults before clearing them; an allocation failure there terminates. Harmless
  in practice; a private non-allocating constructor would make it truly `noexcept`.
- `aliases::classify_address_input` returns a plain value, so an allocation failure cannot be
  reported as `Result` (it would throw `std::bad_alloc`).
- There is no `kMaxAliasNameBytes` in the header; 64 bytes is used (same as tags).

None of these block Wave 1; no header gap required stopping.

# Claude Code — Wave 2 integration note (`feat/claude-ops-platform`)

Scope: `src/ops/` and `src/platform/` implementations of the frozen Wave 0 contracts, with Catch2
tests in `tests/ops/` and `tests/platform/`. No public header was changed. Build files touched:
`src/ops/CMakeLists.txt`, `src/platform/CMakeLists.txt`, `tests/ops/CMakeLists.txt`,
`tests/platform/CMakeLists.txt`. No new system dependency: hashes are pure C++20 (no OpenSSL);
archives use the existing libarchive; image rotation links the libpng / libjpeg targets that
`src/preview` already requires (`PNG::PNG`, `JPEG::JPEG`, both in CI's `APT_BUILD_DEPS`).

## What landed

| Contract | Implementation | Tests |
|---|---|---|
| `properties.hpp` hashes (`compute_hashes`, `compute_hashes_memory`) | `src/ops/hash.cpp` | `tests/ops/hash_test.cpp` |
| `disk_usage.hpp` scanner (`scan_disk_usage`, `measure_folder_size`) | `src/ops/disk_scanner.cpp` | `tests/ops/disk_scanner_test.cpp` |
| `archive.hpp` (`create_archive`, `extract_smart`) | `src/ops/archive.cpp` (bottom) | `tests/ops/archive_create_test.cpp` |
| `ops.hpp` quick ops (`duplicate_items`, `create_new_file`, `create_folder_with_selection`, `paste_clipboard_as_file`, `rotate_image_file`) | `src/ops/simple_ops.cpp` (bottom), `src/ops/image_rotate.{hpp,cpp}` | `tests/ops/simple_ops_extra_test.cpp` |
| `organizer.hpp` `apply_organizer_plan` | `src/ops/simple_ops.cpp` (bottom) | `tests/ops/simple_ops_extra_test.cpp` |
| `ops.hpp` `IOperationQueue::submit_custom` | `src/ops/queue.cpp` | `tests/ops/simple_ops_extra_test.cpp` |
| merged undo records | `detail::append_result` (`src/ops/engine.cpp`, `internal.hpp`) | via the composite tests |
| `properties.hpp` metadata / chmod / lockers | `src/platform/file_props.cpp` | `tests/platform/file_props_test.cpp` |
| `platform.hpp` desktop actions (wallpaper, address commands) | `src/platform/desktop_actions.cpp` | `tests/platform/desktop_actions_test.cpp` |

`CreateSymlink` already existed as `OpKind::CreateSymlink` (Phase 7); it is covered again by the
new quick-ops tests (create + undo to the trash).

With this branch the three symbols Wave 1 left unresolved (`scan_disk_usage`,
`measure_folder_size`, `apply_organizer_plan`) now link.

## Wiring for the Wave 3 integration pass (`app.cpp`, not touched here)

All of these block: run them off the UI thread. The natural way is `IOperationQueue::submit_custom`
so they share the queue's path-overlap scheduling, progress events, conflict sheet and
`Finished` → `UndoStack::record_done` flow:

```cpp
queue->submit_custom(ops::OpKind::Move, selection, parent,
    [=](const ops::EngineOptions& eo, const ops::ConflictResolver& res,
        const ops::ProgressSink& ps, const std::stop_token& st) {
        return ops::create_folder_with_selection(parent, name, selection, eo, res, ps, st);
    });
```

- `submit_custom` validates (runner set, at least one path, absolute paths), stamps the op id /
  display kind into every progress event, and turns a runner error into a failed `OpResult` like
  `submit`. Pause is not supported for custom operations (cancel is).
- Hashes, disk scans, `find_locking_processes`, `read_file_properties` and wallpaper calls do not
  touch user data; run them on any worker (`std::jthread` + `std::stop_token`), not the queue.

## Behaviour decisions the UI should know

### Hashes
- One streaming pass feeds all requested algorithms; empty span = all five, output in enum order,
  duplicates dropped. Read unit 1 MiB (cancel granularity); progress is reported after every chunk
  (plus once at 0). Only regular files (`InvalidArgument` otherwise); FIFOs are opened
  `O_NONBLOCK` so they can never hang the worker.

### Disk usage
- Worker pool (`max_threads` 0 → hardware concurrency, capped at 16); one task per folder;
  `O_NOFOLLOW` + `AT_SYMLINK_NOFOLLOW`: symlinks are counted as links (their own size), never
  followed. A root given as a symlink is resolved once and the tree is reported under the path the
  caller passed.
- Hard links (`st_nlink > 1`) count once per `(st_dev, st_ino)`; later sightings stay in the tree
  with 0 bytes. Which sighting wins depends on scan order (totals are deterministic).
- `stay_on_filesystem`: a mount point inside the tree is listed as an empty folder. `max_depth`:
  folders deeper than the limit are listed but not entered. Unreadable folders/entries are
  skipped and counted in `skipped_errors`.
- Children are sorted largest first by **allocated** bytes (`sort_tree_by_size(…, true)`).
- `DiskNode::color_bucket`: 0 folder, 1 image, 2 video, 3 audio, 4 document, 5 archive, 6 code,
  7 program, 8 other (the organizer's `classify_kind` tokens).
- A cancelled scan returns `ErrorCode::Cancelled` (no partial tree).

### Archives
- `create_archive` never overwrites: an existing target is `AlreadyExists`. Output goes to
  `.<name>.navigator-XXXXXXXX.part` (0600) next to the target and is published with
  `renameat2(RENAME_NOREPLACE)`; on cancel/failure the temp file is removed and nothing is left.
  The final file gets `0666 & ~umask`.
- Entry names: each source's own name at the top (two sources with the same name are refused).
  Symlinks are stored as links; FIFOs/sockets/devices are skipped. `include_hidden = false` drops
  dot-entries *below* the top level (an explicitly selected hidden item is still archived).
- Formats: zip, tar.zst / tar.gz (pax restricted), 7z. `compression_level` 0..9 is passed as the
  backend's `compression-level` option (best effort).
- `extract_smart`: exactly one top-level folder → extracted straight into `dest_dir`
  (`output_root == dest_dir`, `created_subfolder == false`). Several roots, a lone file, **or a
  single top-level folder whose name already exists in `dest_dir`** → a new folder named after
  the archive stem (`photos.tar.gz` → `photos`, then `photos (2)`, …). Existing files are never
  overwritten (`O_EXCL | O_NOFOLLOW`).
- Zip Slip: `..` entries are skipped; absolute entry names are re-rooted inside the output;
  symlinks are recreated only when relative and resolving inside the output root, and any entry
  whose path passes through a symlink entry is skipped; hard links only to files of the same run;
  devices/FIFOs never; setuid/setgid dropped. Corrupt archives → `IoError`.
- A cancelled extraction keeps what it already wrote and returns `Cancelled` (nothing is deleted).

### Quick operations
- **Duplicate**: one Copy per parent folder with KeepBoth naming (`a (2).txt`); one merged undo
  record (undo = copies to the trash).
- **NewFile** / **PasteClipboardAsFile**: written to a temp file, published with
  `RENAME_NOREPLACE` under the first free name (`notes (2).txt`). Empty name → English default
  (`New File`, `New Text File.txt`, `New Document.md`, `new-script.sh`, `Pasted text.txt`,
  `Pasted image.png`) — **the UI should pass a translated name**. Templates: Markdown
  `# <stem>\n\n`, shell `#!/usr/bin/env bash` + `set -euo pipefail` with mode 0755, others empty
  with `0666 & ~umask`. PNG payloads must carry the PNG signature; `.png` is appended when missing.
  Undo moves the new file to the trash; Redo of these records is not possible (item `Failed`).
- **FolderWithSelection**: MakeDirectory (KeepBoth: `Group (2)`) + Move in one undo record
  (`kind == Move`, steps `[MakeDirectory, Move…]`); undo moves the items back and removes the
  folder while it is empty. If the move is rejected as a whole, the just-made empty folder is
  removed again.
- **RotateImage**: PNG is rotated losslessly (16-bit stays 16-bit, palette → RGB(A)); JPEG is
  re-encoded once at quality 95 (libjpeg has no public lossless-transform API); ICC (APP2) and
  comments are kept, EXIF (APP1) is dropped (its orientation/thumbnail would be wrong). The file
  is replaced by atomic rename only if it is unchanged since it was read; permission bits kept.
  **No undo record** — the UI should offer the opposite rotation. Other formats → `Unsupported`.
- **apply_organizer_plan**: only `Ready` steps whose source is inside `plan.root` are executed.
  Order: missing folders (MakeDirectory), moves grouped per destination folder, in-place renames,
  then one Trash request (never a permanent fallback). On-disk conflicts go through the resolver
  (empty resolver = Skip). Everything is one merged undo record (`kind == Move`,
  `destination == plan.root`).

### Undo change (normative note for contracts)
Undo of a `MakeDirectory` step now checks the folder's identity (kind + FileId) but **not its
mtime**: in merged records the later steps move items into the new folder and their undo moves
them out again, which always changes its mtime. `rmdir` still refuses a non-empty folder (S1c),
so nothing the user put there is touched. The `ops.hpp` S12 wording ("FileId, size, mtime, kind")
could mention this exception in the next contracts pass.

### File properties
- `read_file_properties` uses `statx` (birth time when the filesystem reports it, else
  `Timestamp{}`); `FileId::device` uses `makedev` like `stat(2)`. Owner/group names fall back to
  the numeric id. `can_chmod` = owner or root, and false for a symlink itself.
- `apply_posix_mode` follows a top-level symlink (like `chmod(1)`); with `recursive`, links inside
  the tree are never followed or changed, and children are changed before their folder, so
  removing `x`/`r` from folders still reaches every child. It stops at the first error.
- `find_locking_processes` scans `/proc/*/fd` (unreadable PIDs skipped). A folder matches open
  files at or below it. `writable` comes from `/proc/<pid>/fdinfo/<fd>` flags; `user` from the
  owner of `/proc/<pid>`. Sorted by pid, then fd.

### Desktop actions
- Wallpaper argv per desktop: GNOME `org.gnome.desktop.background picture-uri` (+
  `picture-uri-dark`, ignored when missing), Cinnamon `org.cinnamon.desktop.background
  picture-uri`, MATE `org.mate.background picture-filename`, KDE `plasma-apply-wallpaperimage`
  then `qdbus`/`qdbus6`/`qdbus-qt5 … evaluateScript` (path as an escaped JS string), XFCE: every
  `/backdrop/…/last-image` property from `xfconf-query -l` (or the monitor0/workspace0 default).
  Unknown desktops try GNOME's keys and report `Unsupported` if that fails. A tool exiting
  non-zero → `PlatformError` with its stderr (first 512 bytes; log it, do not show it raw).
- `run_address_command(argv, dir)` hands argv verbatim to `IAppLauncher` (fork + execvp, detached,
  stdio → /dev/null). Turning typed text into argv is `aliases::tokenize_command`
  (`navigator/aliases.hpp`, src/core, Wave 1). No shell is ever involved; a user who wants shell syntax must type
  `sh -c '…'` themselves.

## Gates run locally

- `bash scripts/check-format.sh`
- `cmake --preset dev && cmake --build --preset dev && ctest --preset dev`
- `cmake --preset dev -B build/clang -DCMAKE_C_COMPILER=clang-18 -DCMAKE_CXX_COMPILER=clang++-18 && cmake --build build/clang && bash scripts/run-tidy.sh build/clang`

## Deferred

- Translated default names for new files / pasted files (UI strings; the UI passes the name).
- Lossless JPEG rotation (would need `jpegtran`-style DCT transforms not exposed by libjpeg's API).
- Pause for `submit_custom` operations.

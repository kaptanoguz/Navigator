# Changelog

## [0.3.0] - 2026-12-02

### Highlights
- **Fluent + Soft-Glass Visual Theme (Cursor Wave 1)**: Refined Dark & Light palettes; built-in **OLED Black**, **Nord**, **Catppuccin Mocha**, and **Warm Slate** themes; custom accent override & desktop accent detection; backdrop styles (`Solid` / `Soft Tint` / `Glass Wash`); Lucide-inspired vector icons & theme icon-pack loading; collapsible top **Command Bar**; Settings › Appearance theme cards; built-in **Speed Test** view.
- **Feature Views (Cursor Wave 2)**: Staging **Shelf** strip; interactive squarified **Disk Usage Treemap** + largest-first list; tabbed **Properties** (General / Permissions / Hashes with CRC32–SHA-512); **Folder Organizer** rule editor + dry-run preview; **Tags** create/rename/recolor popup.
- **Chrome Polish (since 0.2.1)**: Collapsible idle filter under tabs; hideable Details columns (except Name); toggles to hide Sidebar, Inspector, and Command Bar from context menus; Inspector close button.

### Also on main (v0.2 stack)
Fluent searchable context menus everywhere, color tags + sidebar filter, folder aliases (`@alias`) & address-bar commands, archive create/smart extract, duplicate/new-file/symlink/wallpaper/rotate quick actions, and pure C++20 hash / disk-scan / file-props engines.

## [0.2.1] - 2026-11-30

### Fixed & Polished
- **List Bottom Clipping & Status Bar Gap**: Quantized visible row clip height (`rows_clip`) to whole row steps with clean bottom padding and added a `6dp` visual gap between the file list panel and the status bar so the last visible row never slices in half.
- **Command Bar Layout & Overflow Menu**: Docked the right Preview/Inspector panel below the full-width top Command Bar and added a `"…"` overflow dropdown menu when narrowed so actions (`View`, `Shelf`, `Organizer`) never disappear.
- **Neutral Classic Dark Theme**: Replaced the blue-purple accent and blue-cast dark neutrals in the default Dark theme with neutral graphite surfaces (`#121213` / `#19191B`) and a warm stone accent (`#D4AE7A`) without glow or backdrop wash, applied consistently across sidebar selection, folder icons, storage bars, active view button, and selected rows.
- **Sidebar Tags & Scrolling**: Changed the `TAGS` / `ETİKETLER` header to normal sentence case (`Tags` / `Etiketler`), removed the bottom fade gradient that washed out lower tags, fixed `SDL_EVENT_MOUSE_WHEEL` coordinates and Tags section collapse toggle, and added an always-visible draggable scrollbar when sidebar content overflows.
- **Storage Volume Truncation & Tooltip**: Switched volume labels from middle ellipsis to end ellipsis (`Elide::End`) and added full volume name, free space, and mount source hover tooltips clamped cleanly inside the window bounds.
- **Folder Size Placeholder**: Displayed a subtle `—` in the `Size` column for folders whose recursive size has not been computed.
- **Selected & Active Row Highlight**: Added a soft, readable background fill and left accent marker on selected and active cursor rows so they stand out clearly against zebra stripes.

## [0.2.0] - 2026-11-30

### Highlights
- **Fluent Context Menus Everywhere**: Searchable, pinnable right-click context menu wired to all 5 browser views, background, breadcrumbs, tab bar, tabs, sidebar, and Trash, featuring a top Quick Action icon strip, row icons, checked toggles, and nested submenus (`Open With`, `New`, `View`, `Sort`, `Group`, `Tags`, `Compress`).
- **Color Tags**: 7 built-in tags + custom tag creation/renaming/recoloring (`tags.json`), colored dots in all 5 browser views, sidebar Tags section & click-to-filter, and Properties/Context Menu integration.
- **Staging Shelf (Raf)**: Collapsible bottom staging strip for collecting items across folders with Copy Here, Move Here, Compress (`Shelf.zip`), Remove, and Clear actions.
- **Disk Usage & Treemap**: Multi-threaded, hardlink-deduplicated (`st_dev`/`st_ino`), cancellable disk scanner (`std::stop_token`) with interactive squarified Treemap drill-down and largest-first file list, plus optional on-demand folder size calculation.
- **Properties & Hashes (`Alt+Enter`)**: Tabbed Properties dialog with General (info, symlink target, tags), Permissions (`rwx` matrix + octal `chmod` + recursive option + `/proc/*/fd` locking process detection), and Hashes (pure C++20 CRC32, MD5, SHA-1, SHA-256, SHA-512 with streaming progress, cancel, copy, and paste-to-compare verification).
- **Archive Creation & Smart Extraction**: Create `.zip`, `.tar.zst`, `.tar.gz`, and `.7z` archives; smart extraction (`extract_smart`) avoids cluttering folders when multiple top-level entries exist.
- **Folder Aliases (`@alias`) & Address-Bar Commands**: `@alias/subpath` completion and resolution in GoTo and the address bar, plus shell-free `fork/execvp` command execution in the active folder.
- **Folder Organizer**: Rule-based file organization (`name`/`glob`/`ext`/`kind`/`size`/`age` -> Move/Template/Rename/Trash) with mandatory Dry-Run preview and 100% Undoable execution via `IOperationQueue`.
- **Quick Actions**: Duplicate (`Ctrl+Alt+D`), New File templates (Empty, `.txt`, `.md`, `.sh`), Folder with Selection, Create Symlink, Paste Clipboard as File, Image Rotate (90° CW/CCW), and Set as Desktop Wallpaper (GNOME/Cinnamon/MATE/KDE/XFCE).
- **Modern Fluent + Soft-Glass Visual Refresh**: Refined Dark & Light palettes, 4 new built-in themes (**OLED Black**, **Nord**, **Catppuccin Mocha**, **Warm Slate**), custom accent override & desktop accent detection, backdrop styles (`Solid`, `Soft Tint`, `Glass Wash`), Lucide-inspired vector icons & custom icon pack loading, collapsible top Command Bar, visual Settings › Appearance page, and built-in Speed Test view.

## [0.1.0] - 2026-11-24

Initial public `.deb` release for Linux (Ubuntu 24.04 / Linux Mint 22+, Wayland & X11).

### Highlights
- **Core & Platform**: Direct `getdents64` directory listing, `inotify` watching, `/proc/self/mountinfo` volume monitor, XDG user-dirs & Trash, `bwrap`-sandboxed external thumbnailers, optional `gio-2.0` GVfs (MTP/SMB/SFTP) backend, Unix socket single-instance IPC, `open_terminal` (`F4`).
- **Workspace & Views**: Drag-to-split panes, per-pane tabs, layout & session persistence, Details / Icons / List / Tree / Miller Columns (`Ctrl+1`–`Ctrl+5`), live zoom axis, grouping, column reordering, hierarchical View Lock.
- **Search & Previews**: Instant filter, recursive flatten (`Ctrl+E`), persistent volume name index, cancellable content search (`Ctrl+Shift+G`), docked Inspector (`Space`), Freedesktop thumbnails.
- **Operations & Editing**: Copy/Move/Trash/Delete/Undo/Redo engine, interactive Batch Rename (`Shift+F2`) with cyclic swap staging, `libarchive` virtual archive browsing & extraction.
- **Customization & Extensibility**: Command Palette (`Ctrl+Shift+P`), searchable context menu, remappable keymap & sequences, custom JSON themes, EN/TR UI translations, C11/C++ C ABI plugin loader (`include/navigator/plugin.h`).
- **Packaging**: CPack `.deb` package with `navigator.desktop` (`inode/directory`), scalable SVG icon, AppStream metainfo, and tag-triggered release CI.

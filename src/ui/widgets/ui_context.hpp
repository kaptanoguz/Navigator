// src/ui/widgets/ui_context.hpp
//
// Per-frame input snapshot and output channels for immediate-mode widgets.
//   - PointerInput: mouse state in physical pixels, gathered from SDL events by the App before
//     the frame is built (press/release/click flags last one frame).
//   - Intent: a pointer gesture that carries a row, a rectangle or a path, recorded while
//     drawing and applied by the App at frame end BEFORE the command queue is drained
//     (docs/architecture.md). Gestures with a command equivalent enqueue the command instead.
// Widgets never mutate program state: they read the model, write intents / commands, and keep
// only their own view state (hover, pressed widget, scroll animation).
// Thread-safety: UI thread only.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <navigator/commands.hpp>
#include <navigator/fs.hpp>
#include <navigator/layout.hpp>
#include <navigator/types.hpp>

#include "workspace/drag_drop.hpp"

namespace navigator::ui {

struct PointerInput {
    float x = -1.0F; // px, window coordinates
    float y = -1.0F;
    bool inside = false;              // pointer is over the window
    bool down = false;                // left button held
    bool pressed = false;             // left button went down this frame
    bool released = false;            // left button went up this frame
    int clicks = 0;                   // SDL click count of this frame's press (2 = double-click)
    Modifiers mods = Modifiers::None; // modifiers held at the last button/key event
    float wheel_y = 0.0F;             // wheel notches this frame (positive = away from the user)
    float wheel_x = 0.0F;             // horizontal wheel notches (positive = right)
    // Phase 3: middle and right buttons (tab strip, middle-click on rows, context menus).
    bool middle_pressed = false;
    bool middle_released = false;
    bool right_pressed = false;
};

struct Intent {
    enum class Kind : std::uint8_t {
        ClickRow,   // row, mods
        BandBegin,  // additive
        BandUpdate, // row..row_last (row > row_last: none)
        BandEnd,
        ClearSelection, // click on empty space
        SortBy,         // sort_key
        NavigateTo,     // path (breadcrumb segment)
        DismissNotice,
        // Phase 3 (workspace level unless noted).
        CursorTo,      // row (tab's model): middle-click, selection unchanged
        ActivatePane,  // pane
        ActivateTab,   // tab
        DropTab,       // tab, drop
        MoveSplitter,  // split, index, position, min_fraction
        EqualizeSplit, // split
        ReopenClosed,  // index into ClosedTabs::entries()
        SaveLayout,    // text (name)
        LoadLayout,    // text
        DeleteLayout,  // text
        // Phase 4 (sidebar; applied by the App).
        SidebarOpen,          // row (index into the frame's rows), additive = new tab
        SidebarToggleSection, // index = layout::SidebarSection
        SidebarResize,        // position = width in dp
        SidebarMenu,          // row, x / y (px): context menu of that row
        SidebarFocusRow,      // row: keyboard focus moves into the sidebar, on that row
        RenameBookmark,       // index = BookmarkId value, text = new name
        MoveBookmark,         // index = BookmarkId value, row = destination index
        BookmarkTab,          // tab = dragged tab, row = insertion index among bookmarks
        OpenPath,             // path, additive = new tab (context menus)
        CopyText,             // text: put on the clipboard (context menus, "Copy path")
        // Phase 5 (types popup; applied by the App to the tab's model).
        SetTypeVisible, // tab, index = search::TypeKind, text = extension, additive = visible
        ToggleAllTypes, // tab
        // Phase 7 (file operations; applied by the App at frame end).
        DragBegin,        // tab, row: a press on a row moved past the threshold
        InlineCommit,     // a press outside the inline rename editor
        DismissOpsNotice, // the notice's close button
        SheetButton,      // index = button of the open sheet (0 = Cancel on confirm sheets)
        SheetApplyAll,    // conflict sheet: toggle "Apply to all"
        SheetEditName,    // conflict sheet: the name field was clicked
        TrashClickRow,    // row, mods (Trash view)
        TrashClearSelect, // click on empty space of the Trash view
        DropChoose,       // index = transfer::DropAction chosen in the drop menu (Alt drops)
        // Phase 9A (views, zoom, grouping, columns, tree).
        SetViewMode,    // tab, index = view::ViewMode
        SetZoomPercent, // tab, index = zoom percent [50..400], additive = switch to Icons if
                        // Details
        StepZoom,       // tab, position = delta steps (+1 / -1)
        ReorderColumn,  // tab, row = from index, row_last = to index
        ToggleGroup,    // tab, index = bucket id
        TreeToggle,     // tab, path = folder path
        TreeClickRow,   // tab, row = tree row index, mods, additive = activate/double-click
        // Phase 12 (v0.2.0): context menu, tags, shelf, disk usage, properties, organizer, theme.
        OpenContextMenu,          // tab, index = menu::MenuKind, x/y = anchor, text = payload
        ToggleTagOnSelection,     // text = tag_id
        FilterByTag,              // text = tag_id (empty clears filter)
        SidebarTagMenu,           // text = tag_id, x/y = anchor
        CreateTag,                // text = tag_name, index = packed RGBA8 color
        UpdateTag,                // text = tag_id, text2 = new_name, index = packed RGBA8 color
        DeleteTag,                // text = tag_id
        CloseTagsPopup,           // closes tags management popup
        ShelfAddPaths,            // adds paths from active selection / path
        ShelfRemoveAt,            // index = shelf item index
        ShelfReorder,             // row = from index, row_last = to index
        ShelfOpenItem,            // index = shelf item index, additive = new tab
        ShelfItemMenu,            // index = shelf item index, x/y = anchor
        DiskUsageDrillDown,       // path = child folder path
        DiskUsageUp,              // navigate up inside treemap hierarchy
        DiskUsageRescan,          // restart scan on current root
        DiskUsageCancel,          // stop running disk scan
        DiskUsageOpenPath,        // path = open folder/file in browser
        DiskUsageClose,           // close disk usage tab/overlay
        PropertiesSelectTab,      // index = 0 (General), 1 (Permissions), 2 (Hashes)
        PropertiesApplyMode,      // index = octal bits (07777), additive = recursive
        PropertiesStartHash,      // start async hash computation
        PropertiesCancelHash,     // cancel running hash computation
        PropertiesRefreshLockers, // rescan /proc/*/fd for locking processes
        PropertiesToggleTag,      // text = tag_id
        PropertiesClose,          // close properties panel
        OrganizerPreview,         // compute dry-run organizer preview
        OrganizerApply,           // apply previewed organizer plan
        OrganizerUndo,            // undo last organizer batch
        OrganizerSaveRules,       // persist edited organizer rules
        OrganizerClose,           // close folder organizer view
        SetThemeId,               // text = theme_id
        SetBackdropStyle,         // index = appearance::BackdropStyle
        SetAccentColor,           // index = packed RGBA8, additive = clear override when false
        SetFollowSystemAccent,    // additive = follow desktop accent
        SetIconPack,              // text = icon pack name (empty = built-in)
        SetShowCommandBar,        // additive = visible
        SetAddressBarCommands,    // additive = enabled
        SpeedTestStart,           // path = target dir
        SpeedTestCancel,          // cancel speed test
        SpeedTestClose,           // close speed test view
    };
    Kind kind = Kind::ClickRow;
    // The tab whose model a list intent applies to (layout::TabId value); set by the view.
    std::uint32_t tab = 0;
    layout::PaneId pane;
    layout::SplitId split;
    std::size_t index = 0;
    double position = 0.0;
    double min_fraction = 0.0;
    DropTarget drop;
    std::string text;
    std::string text2;
    std::size_t row = 0;
    std::size_t row_last = 0;
    Modifiers mods = Modifiers::None;
    bool additive = false;
    fs::SortKey sort_key = fs::SortKey::Name;
    Path path;
    float x = 0.0F; // px (Phase 4 menus)
    float y = 0.0F;
};

// Identifies the widget that owns a press until release ("active" in IMGUI terms).
enum class WidgetId : std::uint16_t {
    None,
    Back,
    Forward,
    Up,
    Theme,
    Crumb, // + crumb index in UiState::active_index
    Header,
    Rows,
    Band,
    Scrollbar,
    DismissNotice,
    // Phase 3 (workspace view).
    Tab,
    TabClose,
    TabPlus,
    TabMore,
    Splitter,
    PopupRow,
    PopupButton,
    PopupDelete,
    // Phase 4.
    Sidebar,       // + row
    SidebarSplit,  // the sidebar's resize edge
    SidebarButton, // + button index
    Star,          // address bar bookmark button
    AddressField,  // click inside the address bar text
    // Phase 5.
    FilterField, // the pane's filter field (or its collapsed button)
    FilterClear, // the count chip's clear button
    FilterMode,  // substring / fuzzy toggle in the field
    Flatten,     // flatten toggle (title bar)
    Types,       // types popup button (title bar)
    StopSearch,  // stop button in the status bar
    TypesRow,    // a row of the types popup
    // Phase 7.
    OpsWidget, // + index: chip, panel buttons, notice buttons, sheet buttons
    TrashRows, // a press on a Trash view row
    // Phase 9A.
    ViewLock,    // address-bar view settings lock button
    ViewModeBtn, // + index: footer view-mode switcher
    ZoomSlider,  // footer zoom % slider
    HeaderDrag,  // column header drag-to-reorder
    GroupHeader, // + index: collapsible group header
    TreeChevron, // + index: tree disclosure chevron
    // Phase 12 (v0.2.0).
    CommandBarBtn,       // + index: top command bar button
    ShelfToggle,         // shelf strip toggle
    ShelfRow,            // + index: item on shelf
    ShelfAction,         // + index: Copy Here / Move Here / Compress / Clear
    TreemapTile,         // + index: treemap tile
    TreemapListRow,      // + index: largest-items list row
    TreemapCrumb,        // + index: treemap breadcrumb
    PropsTab,            // + index: Properties tab
    PropsPermCheck,      // + index: POSIX permission bit checkbox
    PropsHashBtn,        // + index: hash copy/compute/cancel button
    PropsCompareField,   // hash paste-to-compare input
    OrganizerRule,       // + index: rule row
    OrganizerPreviewRow, // + index: dry-run preview row
    OrganizerBtn,        // + index: organizer action button
    TagRow,              // + index: tag item in popup/sidebar
    TagColorSwatch,      // + index: color swatch picker
    TagNameField,        // tag rename/create text field
    TagActionBtn,        // + index: create/save/delete tag button
    ThemeCard,           // + index: appearance theme card
    AccentSwatch,        // + index: appearance accent swatch
    BackdropBtn,         // + index: backdrop style selector
    SpeedTestBtn,        // + index: speed test start/cancel button
};

} // namespace navigator::ui

// src/ops/simple_ops.cpp: MakeDirectory, CreateSymlink, Trash (S2), Restore and the confirmed
// DeletePermanently (S1a, S3, S4, S5); v0.2.0 quick operations (Duplicate, NewFile,
// FolderWithSelection, PasteClipboardAsFile, RotateImage) and organizer::apply_organizer_plan
// at the bottom of the file.
#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <navigator/ops.hpp>
#include <navigator/organizer.hpp>

#include "conflict.hpp"
#include "context.hpp"
#include "copy.hpp"
#include "image_rotate.hpp"
#include "internal.hpp"
#include "kinds.hpp"
#include "move.hpp"
#include "sys.hpp"
#include "tree.hpp"

namespace navigator::ops::detail {
namespace {

constexpr int kMaxAttempts = 6;

[[nodiscard]] PlaceOne failed_one(const Path& src, Error e) {
    PlaceOne p;
    p.outcome.source = src;
    p.outcome.status = ItemStatus::Failed;
    p.outcome.error = std::move(e);
    return p;
}

[[nodiscard]] PlaceOne status_one(const Path& src, ItemStatus s) {
    PlaceOne p;
    p.outcome.source = src;
    p.outcome.status = s;
    if (s == ItemStatus::Cancelled) {
        p.outcome.error = make_error(ErrorCode::Cancelled, "cancelled");
    }
    return p;
}

[[nodiscard]] ItemGuard guard_of(const Path& path) {
    struct stat st {};
    if (lstat_path(path, st) == 0) {
        return guard_from(path, st);
    }
    ItemGuard g;
    g.path = path;
    return g;
}

// Removes exactly the scanned entries of `tree`, bottom up, never following links and never
// entering another filesystem (S1a, S4, S5). Returns the outcome of the top-level item.
ItemOutcome remove_tree(Context& ctx, Tree& tree, const Path& shown) {
    ItemOutcome out;
    out.source = shown;
    Fd root(open_dir_path(tree.parent));
    struct stat rst {};
    if (!root.valid() || ::fstat(root.get(), &rst) != 0 || !same_inode(rst, tree.parent_id)) {
        out.status = ItemStatus::Failed;
        out.error = errno_error(root.valid() ? ESTALE : errno, "cannot open folder", tree.parent);
        return out;
    }
    TreeCursor cur(std::move(root), tree.parent_id, tree, TreeCursor::Side::Source);
    std::optional<Error> first;
    bool removed_any = false;
    bool top_removed = false;
    bool cancelled = false;
    const auto count = static_cast<std::uint32_t>(tree.nodes.size());
    for (std::uint32_t k = count; k-- > 0;) {
        Node& n = tree.nodes[k];
        auto keep = [&](std::optional<Error> why) {
            if (n.parent != kNoParent) {
                tree.nodes[n.parent].kept_child = true;
            }
            if (why) {
                ctx.count_failure();
                if (!first) {
                    first = std::move(why);
                }
            }
        };
        if (!ctx.checkpoint()) {
            cancelled = true;
            break;
        }
        const Path p = node_path(tree, k);
        ctx.set_current(p);
        if (n.kept_child) {
            keep(std::nullopt);
            continue;
        }
        if (ctx.inject(p)) {
            keep(make_error(ErrorCode::IoError, "injected: " + p.native()));
            continue;
        }
        if (n.mount_point) {
            keep(make_error(ErrorCode::Unsupported, "mount point inside: " + p.native()));
            continue;
        }
        if (const int rc = cur.go_to(n.parent); rc != 0) {
            keep(errno_error(rc, "folder changed", p.parent_path()));
            continue;
        }
        struct stat now {};
        const int rc = lstat_at(cur.fd(), n.name, now);
        if (rc == ENOENT) {
            top_removed = top_removed || k == 0; // already gone
            continue;
        }
        if (rc != 0 || !same_inode(now, n.st) ||
            (now.st_mode & S_IFMT) != (n.st.st_mode & S_IFMT)) {
            keep(make_error(ErrorCode::IoError, "changed since the scan: " + p.native()));
            continue;
        }
        if (const int f = io_fault(IoSite::Unlink, p); f != 0) {
            keep(errno_error(f, "cannot delete", p));
            continue;
        }
        const bool dir = S_ISDIR(now.st_mode);
        if (::unlinkat(cur.fd(), n.name.c_str(), dir ? AT_REMOVEDIR : 0) != 0) {
            const int err = errno;
            keep(errno_error(err, n.scan_errno != 0 ? "cannot read" : "cannot delete", p));
            continue;
        }
        removed_any = true;
        ctx.add_items(1);
        if (k == 0) {
            top_removed = true;
        }
    }
    (void)cur.unwind([](std::uint32_t, int) {});
    if (top_removed) {
        out.status = ItemStatus::Done;
    } else if (cancelled) {
        out.status = ItemStatus::Cancelled;
        out.partial = removed_any;
        out.error = make_error(ErrorCode::Cancelled, "cancelled");
        return out;
    } else {
        out.status = ItemStatus::Failed;
        out.partial = removed_any;
    }
    out.error = first;
    return out;
}

} // namespace

Result<std::vector<ItemGuard>> ensure_parents(const Path& dir) {
    std::vector<Path> missing;
    Path cur = dir;
    while (!cur.empty()) {
        struct stat st {};
        const int rc = lstat_path(cur, st);
        if (rc == 0) {
            if (!S_ISDIR(st.st_mode)) {
                return fail(ErrorCode::NotFound, "not a folder: " + cur.native());
            }
            break;
        }
        if (rc != ENOENT) {
            return Unexpected<Error>(errno_error(rc, "cannot stat", cur));
        }
        missing.push_back(cur);
        if (cur == cur.parent_path()) {
            break;
        }
        cur = cur.parent_path();
    }
    std::vector<ItemGuard> created;
    for (const Path& dir_path : std::views::reverse(missing)) {
        if (::mkdir(dir_path.c_str(), 0777) != 0 && errno != EEXIST) {
            return Unexpected<Error>(errno_error(errno, "cannot create folder", dir_path));
        }
        created.push_back(guard_of(dir_path));
    }
    return created;
}

PlaceOne make_directory_at(Context& ctx, const Path& dir, const std::string& name_in) {
    std::string name = name_in;
    Fd dfd(open_dir_path(dir));
    if (!dfd.valid()) {
        return failed_one(dir / name, errno_error(errno, "cannot open folder", dir));
    }
    for (int attempt = 0; attempt < kMaxAttempts; ++attempt) {
        const Path target = dir / name;
        if (const int f = io_fault(IoSite::Mkdir, target); f != 0) {
            return failed_one(target, errno_error(f, "cannot create folder", target));
        }
        if (::mkdirat(dfd.get(), name.c_str(), 0777) == 0) {
            PlaceOne p;
            p.outcome.source = target;
            p.outcome.destination = target;
            UndoStep step;
            step.kind = OpKind::MakeDirectory;
            step.after = guard_of(target);
            p.steps.push_back(std::move(step));
            ctx.add_items(1);
            return p;
        }
        const int err = errno;
        if (err != EEXIST) {
            return failed_one(target, errno_error(err, "cannot create folder", target));
        }
        struct stat ex {};
        if (lstat_at(dfd.get(), name, ex) != 0) {
            continue;
        }
        ConflictInput in;
        in.source_path = target;
        in.source = nullptr; // a new empty folder
        in.dst_dirfd = dfd.get();
        in.dst_dir = dir;
        in.name = name;
        in.existing = ex;
        in.merge_supported = false;
        in.replace_supported = false;
        const Placement pl = resolve_placement(ctx, in);
        switch (pl.action) {
        case Placement::Action::KeepBoth: name = pl.name; continue;
        case Placement::Action::Cancel: return status_one(target, ItemStatus::Cancelled);
        case Placement::Action::Fail: return failed_one(target, pl.error);
        case Placement::Action::Skip:
        case Placement::Action::Merge:
        case Placement::Action::Replace: return status_one(target, ItemStatus::Skipped);
        }
    }
    return failed_one(dir / name, make_error(ErrorCode::AlreadyExists, "name keeps being taken"));
}

PlaceOne create_symlink_at(Context& ctx, const Path& target, const Path& dir,
                           const std::string& name_in, bool permanent_replace_ok) {
    std::string name = name_in;
    Fd dfd(open_dir_path(dir));
    if (!dfd.valid()) {
        return failed_one(target, errno_error(errno, "cannot open folder", dir));
    }
    struct stat src_st {};
    const bool have_src = lstat_path(target, src_st) == 0;
    std::optional<trash::TrashedItem> replaced;
    for (int attempt = 0; attempt < kMaxAttempts; ++attempt) {
        const Path link = dir / name;
        if (const int f = io_fault(IoSite::CreateTemp, link); f != 0) {
            return failed_one(target, errno_error(f, "cannot create link", link));
        }
        if (::symlinkat(target.c_str(), dfd.get(), name.c_str()) == 0) {
            PlaceOne p;
            p.outcome.source = target;
            p.outcome.destination = link;
            UndoStep step;
            step.kind = OpKind::CreateSymlink;
            step.before = target; // the link's target, needed by Redo
            step.after = guard_of(link);
            step.replaced = std::move(replaced);
            p.steps.push_back(std::move(step));
            ctx.add_items(1);
            return p;
        }
        const int err = errno;
        if (err != EEXIST) {
            if (replaced && ctx.trash() != nullptr) {
                (void)ctx.trash()->restore(*replaced, link);
            }
            return failed_one(target, errno_error(err, "cannot create link", link));
        }
        struct stat ex {};
        if (lstat_at(dfd.get(), name, ex) != 0) {
            continue;
        }
        ConflictInput in;
        in.source_path = target;
        in.dst_dirfd = dfd.get();
        in.dst_dir = dir;
        in.name = name;
        in.existing = ex;
        in.merge_supported = false;
        in.permanent_replace_ok = permanent_replace_ok;
        // The new item is a link (never a folder, whatever it points to; never the same inode).
        struct stat as_link {};
        as_link.st_mode = S_IFLNK | 0777;
        if (have_src) {
            as_link.st_mtim = src_st.st_mtim;
        }
        in.source = &as_link;
        const Placement pl = resolve_placement(ctx, in);
        switch (pl.action) {
        case Placement::Action::KeepBoth: name = pl.name; continue;
        case Placement::Action::Cancel: return status_one(target, ItemStatus::Cancelled);
        case Placement::Action::Fail: return failed_one(target, pl.error);
        case Placement::Action::Skip:
        case Placement::Action::Merge: return status_one(target, ItemStatus::Skipped);
        case Placement::Action::Replace:
            if (!pl.permanent) {
                auto item = trash_existing(ctx, dfd.get(), dir, name, pl.existing);
                if (!item) {
                    return failed_one(target, item.error());
                }
                replaced = std::move(*item);
                continue;
            }
            {
                const std::string tmp = temp_name_for(name);
                if (::symlinkat(target.c_str(), dfd.get(), tmp.c_str()) != 0) {
                    return failed_one(target, errno_error(errno, "cannot create link", link));
                }
                if (::renameat(dfd.get(), tmp.c_str(), dfd.get(), name.c_str()) != 0) {
                    const int rerr = errno;
                    ::unlinkat(dfd.get(), tmp.c_str(), 0);
                    return failed_one(target, errno_error(rerr, "cannot create link", link));
                }
                PlaceOne p;
                p.outcome.source = target;
                p.outcome.destination = link;
                UndoStep step;
                step.kind = OpKind::CreateSymlink;
                step.before = target;
                step.after = guard_of(link);
                step.replaced_permanently = true;
                p.steps.push_back(std::move(step));
                ctx.add_items(1);
                return p;
            }
        }
    }
    return failed_one(target, make_error(ErrorCode::AlreadyExists, "name keeps being taken"));
}

PlaceOne trash_one(Context& ctx, const Path& src) {
    if (ctx.trash() == nullptr) {
        ctx.add_untrashable(src);
        return failed_one(src, make_error(ErrorCode::Unsupported, "no trash available"));
    }
    auto item = ctx.trash()->trash(src);
    if (!item) {
        if (item.error().code == ErrorCode::Unsupported) {
            ctx.add_untrashable(src); // S2: never a permanent fallback
        }
        return failed_one(src, item.error());
    }
    PlaceOne p;
    p.outcome.source = src;
    p.outcome.destination = item->files_path();
    UndoStep step;
    step.kind = OpKind::Trash;
    step.before = src;
    struct stat st {};
    if (lstat_path(item->files_path(), st) == 0) {
        step.after = guard_from(item->files_path(), st);
    } else {
        step.after.path = item->files_path();
        step.after.kind = item->kind;
        step.after.id = item->id;
        step.after.size = item->size;
        step.after.mtime = item->mtime;
    }
    step.trashed = std::move(*item);
    p.steps.push_back(std::move(step));
    ctx.add_items(1);
    return p;
}

PlaceOne restore_one(Context& ctx, const trash::TrashedItem& item, const Path& dest,
                     const std::optional<FileId>& auto_replace) {
    const Path files = item.files_path();
    if (ctx.trash() == nullptr) {
        return failed_one(files, make_error(ErrorCode::Unsupported, "no trash available"));
    }
    auto parents = ensure_parents(dest.parent_path());
    if (!parents) {
        return failed_one(files, parents.error());
    }
    const Path dir = dest.parent_path();
    std::string name = dest.filename().native();
    std::optional<trash::TrashedItem> replaced;
    auto created_parent_steps = [&](PlaceOne& p) {
        // The restore did not happen: the folders made for it stay recorded so undo can rmdir
        // them while empty (S1c).
        for (const ItemGuard& g : *parents) {
            UndoStep s;
            s.kind = OpKind::MakeDirectory;
            s.after = g;
            p.steps.push_back(std::move(s));
        }
    };
    for (int attempt = 0; attempt < kMaxAttempts; ++attempt) {
        if (!ctx.checkpoint()) {
            PlaceOne p = status_one(files, ItemStatus::Cancelled);
            created_parent_steps(p);
            return p;
        }
        const Path target = dir / name;
        auto r = ctx.trash()->restore(item, target);
        if (r) {
            PlaceOne p;
            p.outcome.source = files;
            p.outcome.destination = target;
            UndoStep step;
            step.kind = OpKind::Restore;
            step.before = files;
            step.after = guard_of(target);
            step.trashed = item;
            step.replaced = std::move(replaced);
            step.created_parents = std::move(*parents);
            p.steps.push_back(std::move(step));
            ctx.add_items(1);
            return p;
        }
        const ErrorCode code = r.error().code;
        if (code == ErrorCode::CrossDevice) {
            // Copy out of the trash, verify, erase the trashed copy, forget its info (S7).
            auto tree = scan_tree(ctx, files, false);
            if (!tree) {
                PlaceOne p = failed_one(files, tree.error());
                created_parent_steps(p);
                return p;
            }
            if (const auto avail = available_bytes(dir); avail && *avail < tree->space) {
                PlaceOne p = failed_one(
                    files, make_error(ErrorCode::NoSpace, "not enough space in " + dir.native()));
                created_parent_steps(p);
                return p;
            }
            TransferParams tp;
            tp.step_kind = OpKind::Restore;
            tp.move = true;
            tp.dst_dir = dir;
            tp.dst_name = name;
            tp.auto_replace = auto_replace;
            tp.permanent_replace_ok = false;
            tp.inject_top = false;
            TransferResult tr = transfer_tree(ctx, *tree, tp);
            PlaceOne p;
            p.outcome = std::move(tr.outcome);
            p.outcome.source = files;
            if (tr.source_removed) {
                (void)ctx.trash()->forget(item);
            }
            p.steps = std::move(tr.steps);
            if (!p.steps.empty()) {
                p.steps.front().trashed = item;
                p.steps.front().created_parents = std::move(*parents);
            } else {
                created_parent_steps(p);
            }
            return p;
        }
        if (code != ErrorCode::AlreadyExists) {
            if (replaced) {
                (void)ctx.trash()->restore(*replaced, target);
            }
            PlaceOne p = failed_one(files, r.error());
            created_parent_steps(p);
            return p;
        }
        Fd dfd(open_dir_path(dir));
        struct stat ex {};
        struct stat src_st {};
        if (!dfd.valid() || lstat_at(dfd.get(), name, ex) != 0) {
            continue;
        }
        if (lstat_path(files, src_st) != 0) {
            PlaceOne p = failed_one(files, errno_error(errno, "cannot stat", files));
            created_parent_steps(p);
            return p;
        }
        Placement pl;
        if (auto_replace && same_inode(ex, *auto_replace) && replace_can_trash(ctx, target)) {
            pl.action = Placement::Action::Replace;
            pl.existing = ex;
        } else {
            ConflictInput in;
            in.source_path = files;
            in.source = &src_st;
            in.dst_dirfd = dfd.get();
            in.dst_dir = dir;
            in.name = name;
            in.existing = ex;
            in.merge_supported = false;
            in.permanent_replace_ok = false;
            pl = resolve_placement(ctx, in);
        }
        switch (pl.action) {
        case Placement::Action::KeepBoth: name = pl.name; continue;
        case Placement::Action::Replace: {
            auto t = trash_existing(ctx, dfd.get(), dir, name, pl.existing);
            if (!t) {
                PlaceOne p = failed_one(files, t.error());
                created_parent_steps(p);
                return p;
            }
            replaced = std::move(*t);
            continue;
        }
        case Placement::Action::Cancel: {
            PlaceOne p = status_one(files, ItemStatus::Cancelled);
            created_parent_steps(p);
            return p;
        }
        case Placement::Action::Fail: {
            PlaceOne p = failed_one(files, pl.error);
            created_parent_steps(p);
            return p;
        }
        case Placement::Action::Skip:
        case Placement::Action::Merge: {
            PlaceOne p = status_one(files, ItemStatus::Skipped);
            created_parent_steps(p);
            return p;
        }
        }
    }
    PlaceOne p = failed_one(files, make_error(ErrorCode::AlreadyExists, "name keeps being taken"));
    created_parent_steps(p);
    return p;
}

// ---------------------------------------------------------------------------------------------
// Executors
// ---------------------------------------------------------------------------------------------

Result<void> run_make_directory(Context& ctx) {
    const OpRequest& r = ctx.request();
    ctx.set_top_level_total(1);
    ctx.add_total(1, 0);
    ctx.set_totals_final();
    ctx.add_touched(r.destination);
    PhaseScope working(ctx, OpPhase::Working);
    const Path target = r.destination / r.new_name;
    ctx.set_current(target);
    if (r.options.dry_run) {
        ItemOutcome o;
        o.source = target;
        o.destination = target;
        struct stat st {};
        if (lstat_path(target, st) == 0) {
            o.status = ItemStatus::Conflict;
        }
        ctx.finish_item(std::move(o));
        return ok();
    }
    if (ctx.inject(target)) {
        PlaceOne p =
            failed_one(target, make_error(ErrorCode::IoError, "injected: " + target.native()));
        ctx.finish_item(std::move(p.outcome));
        return ok();
    }
    PlaceOne p = make_directory_at(ctx, r.destination, r.new_name);
    ctx.add_steps(std::move(p.steps));
    ctx.finish_item(std::move(p.outcome));
    return ok();
}

Result<void> run_create_symlink(Context& ctx) {
    const OpRequest& r = ctx.request();
    std::vector<Path> sources;
    for (const Path& s : r.sources) {
        if (std::find(sources.begin(), sources.end(), s) == sources.end()) {
            sources.push_back(s);
        }
    }
    ctx.set_top_level_total(sources.size());
    ctx.add_total(sources.size(), 0);
    ctx.set_totals_final();
    ctx.add_touched(r.destination);
    PhaseScope working(ctx, OpPhase::Working);
    for (std::size_t i = 0; i < sources.size(); ++i) {
        const Path& s = sources[i];
        if (!ctx.checkpoint()) {
            for (std::size_t k = i; k < sources.size(); ++k) {
                ctx.finish_item(status_one(sources[k], ItemStatus::Cancelled).outcome);
            }
            break;
        }
        ctx.set_current(s);
        if (r.options.dry_run) {
            ItemOutcome o;
            o.source = s;
            o.destination = r.destination / s.filename();
            struct stat st {};
            if (lstat_path(o.destination, st) == 0) {
                o.status = ItemStatus::Conflict;
            }
            ctx.finish_item(std::move(o));
            continue;
        }
        if (ctx.inject(s)) {
            ctx.finish_item(
                failed_one(s, make_error(ErrorCode::IoError, "injected: " + s.native())).outcome);
            continue;
        }
        PlaceOne p = create_symlink_at(ctx, s, r.destination, s.filename().native(), true);
        ctx.add_steps(std::move(p.steps));
        ctx.finish_item(std::move(p.outcome));
    }
    return ok();
}

Result<void> run_trash(Context& ctx) {
    const OpRequest& r = ctx.request();
    std::vector<Path> sources;
    for (const Path& s : r.sources) {
        if (std::find(sources.begin(), sources.end(), s) == sources.end()) {
            sources.push_back(s);
        }
    }
    ctx.set_top_level_total(sources.size());
    ctx.add_total(sources.size(), 0);
    ctx.set_totals_final();
    PhaseScope working(ctx, OpPhase::Working);
    for (std::size_t i = 0; i < sources.size(); ++i) {
        const Path& s = sources[i];
        if (!ctx.checkpoint()) {
            for (std::size_t k = i; k < sources.size(); ++k) {
                ctx.finish_item(status_one(sources[k], ItemStatus::Cancelled).outcome);
            }
            break;
        }
        ctx.set_current(s);
        ctx.add_touched(s.parent_path());
        if (auto e = check_source(ctx, s, true, nullptr)) {
            ctx.finish_item(failed_one(s, *e).outcome);
            continue;
        }
        if (r.options.dry_run) {
            ItemOutcome o;
            o.source = s;
            if (ctx.trash() == nullptr) {
                o.status = ItemStatus::Failed;
                o.error = make_error(ErrorCode::Unsupported, "no trash available");
                ctx.add_untrashable(s);
            } else if (auto d = ctx.trash()->trash_dir_for(s); !d) {
                o.status = ItemStatus::Failed;
                o.error = d.error();
                if (d.error().code == ErrorCode::Unsupported) {
                    ctx.add_untrashable(s);
                }
            }
            ctx.finish_item(std::move(o));
            continue;
        }
        if (ctx.inject(s)) {
            ctx.finish_item(
                failed_one(s, make_error(ErrorCode::IoError, "injected: " + s.native())).outcome);
            continue;
        }
        PlaceOne p = trash_one(ctx, s);
        ctx.add_steps(std::move(p.steps));
        ctx.finish_item(std::move(p.outcome));
    }
    return ok();
}

Result<void> run_restore(Context& ctx) {
    const OpRequest& r = ctx.request();
    ctx.set_top_level_total(r.trashed.size());
    ctx.add_total(r.trashed.size(), 0);
    ctx.set_totals_final();
    PhaseScope working(ctx, OpPhase::Working);
    for (std::size_t i = 0; i < r.trashed.size(); ++i) {
        const trash::TrashedItem& item = r.trashed[i];
        const Path files = item.files_path();
        if (!ctx.checkpoint()) {
            for (std::size_t k = i; k < r.trashed.size(); ++k) {
                ctx.finish_item(
                    status_one(r.trashed[k].files_path(), ItemStatus::Cancelled).outcome);
            }
            break;
        }
        ctx.set_current(files);
        ctx.add_touched(item.original_path.parent_path());
        ctx.add_touched(item.dir.files_dir());
        if (r.options.dry_run) {
            ItemOutcome o;
            o.source = files;
            o.destination = item.original_path;
            struct stat st {};
            if (lstat_path(item.original_path, st) == 0) {
                o.status = ItemStatus::Conflict;
            }
            ctx.finish_item(std::move(o));
            continue;
        }
        if (ctx.inject(files)) {
            ctx.finish_item(
                failed_one(files, make_error(ErrorCode::IoError, "injected: " + files.native()))
                    .outcome);
            continue;
        }
        PlaceOne p = restore_one(ctx, item, item.original_path, std::nullopt);
        ctx.add_steps(std::move(p.steps));
        ctx.finish_item(std::move(p.outcome));
    }
    return ok();
}

Result<void> run_delete(Context& ctx) {
    const OpRequest& r = ctx.request();
    struct Entry {
        Path path;
        Path shown;
        const trash::TrashedItem* trashed = nullptr;
        std::optional<Tree> tree;
        std::optional<Error> pre;
    };
    std::vector<Entry> entries;
    for (const Path& s : r.sources) {
        bool dup = false;
        for (const Entry& e : entries) {
            dup = dup || e.path == s;
        }
        if (!dup) {
            entries.push_back(Entry{s, s, nullptr, std::nullopt, std::nullopt});
        }
    }
    for (const trash::TrashedItem& t : r.trashed) {
        entries.push_back(Entry{t.files_path(), t.files_path(), &t, std::nullopt, std::nullopt});
    }
    ctx.set_top_level_total(entries.size());
    {
        PhaseScope scanning(ctx, OpPhase::Scanning);
        for (Entry& e : entries) {
            if (!ctx.checkpoint()) {
                break;
            }
            if (e.trashed == nullptr) {
                if (auto err = check_source(ctx, e.path, true, nullptr)) {
                    e.pre = std::move(err);
                    continue;
                }
            } else {
                // S15: the trashed item is addressed by its TrashedItem; a stale listing never
                // deletes a different item.
                struct stat st {};
                if (const int rc = lstat_path(e.path, st); rc != 0) {
                    e.pre = errno_error(rc, "cannot stat", e.path);
                    continue;
                }
                const FileId want = e.trashed->id;
                if ((want.device != 0 || want.inode != 0) && !same_inode(st, want)) {
                    e.pre = make_error(ErrorCode::InvalidArgument,
                                       "trashed item changed since listing: " + e.path.native());
                    continue;
                }
            }
            auto t = scan_tree(ctx, e.path, false);
            if (!t) {
                e.pre = t.error();
                continue;
            }
            e.tree = std::move(*t);
        }
        ctx.set_totals_final();
    }
    PhaseScope working(ctx, OpPhase::Working);
    for (std::size_t i = 0; i < entries.size(); ++i) {
        Entry& e = entries[i];
        if (!ctx.checkpoint()) {
            for (std::size_t k = i; k < entries.size(); ++k) {
                ctx.finish_item(status_one(entries[k].shown, ItemStatus::Cancelled).outcome);
            }
            break;
        }
        ctx.add_touched(e.path.parent_path());
        if (e.pre) {
            ctx.finish_item(failed_one(e.shown, *e.pre).outcome);
            continue;
        }
        if (r.options.dry_run) {
            ItemOutcome o;
            o.source = e.shown;
            ctx.finish_item(std::move(o));
            continue;
        }
        ItemOutcome o = remove_tree(ctx, *e.tree, e.shown);
        if (e.trashed != nullptr && o.status == ItemStatus::Done && ctx.trash() != nullptr) {
            if (auto f = ctx.trash()->forget(*e.trashed);
                !f && f.error().code != ErrorCode::NotFound) {
                o.error = f.error();
            }
        }
        const bool stop = o.status == ItemStatus::Cancelled;
        ctx.finish_item(std::move(o));
        if (stop) {
            for (std::size_t k = i + 1; k < entries.size(); ++k) {
                ctx.finish_item(status_one(entries[k].shown, ItemStatus::Cancelled).outcome);
            }
            break;
        }
    }
    return ok();
}

} // namespace navigator::ops::detail

// =============================================================================================
// v0.2.0 quick file operations (navigator/ops.hpp "Quick File Operations") and
// organizer::apply_organizer_plan (navigator/organizer.hpp).
//
// Composite operations are built from ordinary run_operation() requests so every safety rule
// (S1..S16) and the undo machinery apply unchanged; their sub-results are merged into one
// OpResult with one UndoRecord (detail::append_result), so a single Undo reverts the whole batch.
// New files (NewFile, PasteClipboardAsFile) are written into a hidden temp file in the target
// folder and published with renameat2(RENAME_NOREPLACE) under the first free name, so an existing
// file is never overwritten; their undo step is a Copy step without `before` (undo moves the new
// file to the trash; redo is not possible and reports Failed). RotateImage replaces the image in
// place by an atomic rename after checking the original is unchanged; it produces no undo record
// (the ui offers the opposite rotation).
// =============================================================================================

namespace navigator::ops {
namespace {

constexpr unsigned kMaxNameAttempts = 10'000;

[[nodiscard]] Error sys_error(int err, std::string_view what, const Path& path) {
    return detail::errno_error(err, what, path);
}

// The process umask without changing it (umask(2) is not thread-safe to probe): the "Umask:"
// line of /proc/self/status (Linux >= 4.7), else the common 022.
[[nodiscard]] mode_t current_umask() noexcept {
    std::FILE* f = std::fopen("/proc/self/status", "re");
    if (f == nullptr) {
        return 022;
    }
    mode_t mask = 022;
    std::array<char, 256> line{};
    while (std::fgets(line.data(), static_cast<int>(line.size()), f) != nullptr) {
        unsigned value = 0;
        if (std::sscanf(line.data(), "Umask: %o", &value) == 1) { // NOLINT(cert-err34-c)
            mask = static_cast<mode_t>(value & 0777U);
            break;
        }
    }
    (void)std::fclose(f);
    return mask;
}

[[nodiscard]] Result<void> check_folder(const Path& dir) {
    if (dir.empty() || !dir.is_absolute()) {
        return fail(ErrorCode::InvalidArgument, "folder must be an absolute path");
    }
    struct stat st {};
    if (::stat(dir.c_str(), &st) != 0) {
        return Unexpected<Error>(sys_error(errno, "cannot open folder", dir));
    }
    if (!S_ISDIR(st.st_mode)) {
        return fail(ErrorCode::InvalidArgument, "not a folder: " + dir.native());
    }
    return ok();
}

[[nodiscard]] Result<void> write_all_fd(int fd, const std::uint8_t* data, std::size_t len,
                                        const Path& shown) {
    while (len > 0) {
        const ssize_t n = ::write(fd, data, len);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return Unexpected<Error>(sys_error(errno, "cannot write", shown));
        }
        data += n;
        len -= static_cast<std::size_t>(n);
    }
    return ok();
}

// Creates a temp file ".<name>.navigator-<n>.part" (O_EXCL, 0600) in `dir`.
[[nodiscard]] Result<std::pair<Path, int>> create_temp_in(const Path& dir,
                                                          const std::string& name) {
    for (unsigned attempt = 0; attempt < 64; ++attempt) {
        const Path tmp = dir / ("." + name + ".navigator-" + std::to_string(::getpid()) + "-" +
                                std::to_string(attempt) + ".part");
        const int fd =
            ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (fd >= 0) {
            return std::pair<Path, int>{tmp, fd};
        }
        if (errno != EEXIST) {
            return Unexpected<Error>(sys_error(errno, "cannot create file in", dir));
        }
    }
    return fail(ErrorCode::IoError, "no free temp name in " + dir.native());
}

// Writes `bytes` to a new file in `dir` under `name`, or "<stem> (n)<ext>" when taken; never
// replaces anything. Returns the final path.
[[nodiscard]] Result<Path> publish_new_file(const Path& dir, const std::string& name,
                                            Span<const std::uint8_t> bytes, mode_t mode,
                                            const std::stop_token& stop) {
    auto temp = create_temp_in(dir, name);
    if (!temp) {
        return Unexpected<Error>(temp.error());
    }
    const Path tmp = temp->first;
    const int fd = temp->second;
    auto discard = [&](Error e) -> Result<Path> {
        ::close(fd);
        (void)::unlink(tmp.c_str()); // our own temp file (S1d)
        return Unexpected<Error>(std::move(e));
    };
    if (stop.stop_requested()) {
        return discard(Error{ErrorCode::Cancelled, "cancelled"});
    }
    if (auto w = write_all_fd(fd, bytes.data(), bytes.size(), dir / name); !w) {
        return discard(w.error());
    }
    if (::fchmod(fd, mode) != 0) {
        return discard(sys_error(errno, "cannot set permissions", tmp));
    }
    if (::fdatasync(fd) != 0 && errno != EINVAL) {
        return discard(sys_error(errno, "cannot sync", tmp));
    }
    ::close(fd);
    std::string candidate = name;
    for (unsigned n = 1; n <= kMaxNameAttempts; ++n) {
        if (n > 1) {
            candidate = keep_both_name(name, n, false);
        }
        Path final_path = dir / candidate;
        if (::renameat2(AT_FDCWD, tmp.c_str(), AT_FDCWD, final_path.c_str(), RENAME_NOREPLACE) ==
            0) {
            return final_path;
        }
        int err = errno;
        if (err == EINVAL || err == ENOSYS) {
            if (::link(tmp.c_str(), final_path.c_str()) == 0) {
                (void)::unlink(tmp.c_str());
                return final_path;
            }
            err = errno;
        }
        if (err != EEXIST) {
            (void)::unlink(tmp.c_str());
            return Unexpected<Error>(sys_error(err, "cannot create", final_path));
        }
    }
    (void)::unlink(tmp.c_str());
    return fail(ErrorCode::AlreadyExists, "no free name for " + name);
}

// OpResult for one created file, with an undoable step (undo -> trash).
[[nodiscard]] OpResult created_file_result(const Path& dir, const Path& created) {
    OpResult r;
    r.kind = OpKind::Copy;
    ItemOutcome item;
    item.source = created;
    item.destination = created;
    item.status = ItemStatus::Done;
    r.items.push_back(item);
    r.done = 1;
    r.touched_folders.push_back(dir);
    struct stat st {};
    if (detail::lstat_path(created, st) == 0) {
        r.bytes_done = static_cast<std::uint64_t>(st.st_size);
        UndoStep step;
        step.kind = OpKind::Copy;
        step.after = detail::guard_from(created, st);
        UndoRecord rec;
        rec.kind = OpKind::Copy;
        rec.destination = dir;
        rec.steps.push_back(std::move(step));
        rec.finished_at = std::chrono::system_clock::now();
        r.record = std::move(rec);
    }
    return r;
}

[[nodiscard]] Result<std::string> checked_name(std::string_view name, std::string_view fallback) {
    std::string n(name.empty() ? fallback : name);
    if (validate_new_name(n) != NameError::None) {
        return fail(ErrorCode::InvalidArgument, "invalid file name");
    }
    return n;
}

[[nodiscard]] std::string template_text(NewFileTemplate tmpl, std::string_view name) {
    switch (tmpl) {
    case NewFileTemplate::Empty:
    case NewFileTemplate::Text: return {};
    case NewFileTemplate::Markdown: {
        std::string title(split_extension(name, false).stem);
        return "# " + title + "\n\n";
    }
    case NewFileTemplate::ShellScript: return "#!/usr/bin/env bash\nset -euo pipefail\n\n";
    }
    return {};
}

[[nodiscard]] std::string_view template_default_name(NewFileTemplate tmpl) noexcept {
    switch (tmpl) {
    case NewFileTemplate::Empty: return "New File";
    case NewFileTemplate::Text: return "New Text File.txt";
    case NewFileTemplate::Markdown: return "New Document.md";
    case NewFileTemplate::ShellScript: return "new-script.sh";
    }
    return "New File";
}

[[nodiscard]] bool ends_with_icase(std::string_view s, std::string_view suffix) noexcept {
    if (s.size() < suffix.size()) {
        return false;
    }
    for (std::size_t i = 0; i < suffix.size(); ++i) {
        const auto a = static_cast<unsigned char>(s[s.size() - suffix.size() + i]);
        const auto b = static_cast<unsigned char>(suffix[i]);
        if (std::tolower(a) != std::tolower(b)) {
            return false;
        }
    }
    return true;
}

} // namespace

Result<OpResult> duplicate_items(Span<const Path> sources, const EngineOptions& options,
                                 const ConflictResolver& resolve, const ProgressSink& progress,
                                 const std::stop_token& stop) {
    if (sources.empty()) {
        return fail(ErrorCode::InvalidArgument, "nothing to duplicate");
    }
    // One Copy per parent folder: the engine always uses KeepBoth for a copy into the sources'
    // own folder ("a (2).txt"), so nothing is ever replaced.
    std::vector<std::pair<Path, std::vector<Path>>> groups;
    for (const Path& src : sources) {
        if (src.empty() || !src.is_absolute()) {
            return fail(ErrorCode::InvalidArgument, "duplicate: paths must be absolute");
        }
        const Path norm = src.lexically_normal();
        const Path parent = norm.parent_path();
        auto it = std::find_if(groups.begin(), groups.end(),
                               [&](const auto& g) { return g.first == parent; });
        if (it == groups.end()) {
            groups.push_back({parent, {norm}});
        } else {
            it->second.push_back(norm);
        }
    }
    OpResult out;
    out.kind = OpKind::Copy;
    const Path record_dest = groups.front().first;
    for (auto& [parent, items] : groups) {
        if (stop.stop_requested()) {
            out.cancelled = true;
            break;
        }
        OpRequest req;
        req.kind = OpKind::Copy;
        req.sources = std::move(items);
        req.destination = parent;
        req.conflict = ConflictPolicy::KeepBoth;
        auto r = run_operation(req, options, resolve, progress, stop);
        if (!r) {
            if (out.items.empty()) {
                return Unexpected<Error>(r.error());
            }
            out.failed += req.sources.size();
            for (const Path& p : req.sources) {
                ItemOutcome o;
                o.source = p;
                o.status = ItemStatus::Failed;
                o.error = r.error();
                out.items.push_back(std::move(o));
            }
            continue;
        }
        detail::append_result(out, std::move(*r), OpKind::Copy, record_dest);
    }
    return out;
}

Result<OpResult> create_new_file(const Path& directory, std::string_view name, NewFileTemplate tmpl,
                                 const EngineOptions& options, const std::stop_token& stop) {
    (void)options;
    if (auto c = check_folder(directory); !c) {
        return Unexpected<Error>(c.error());
    }
    auto n = checked_name(name, template_default_name(tmpl));
    if (!n) {
        return Unexpected<Error>(n.error());
    }
    const std::string body = template_text(tmpl, *n);
    const mode_t mode =
        tmpl == NewFileTemplate::ShellScript ? mode_t{0755} : (0666U & ~current_umask());
    const auto* p = reinterpret_cast<const std::uint8_t*>(body.data()); // NOLINT
    const Path dir = directory.lexically_normal();
    auto created = publish_new_file(dir, *n, {p, body.size()}, mode, stop);
    if (!created) {
        return Unexpected<Error>(created.error());
    }
    return created_file_result(dir, *created);
}

Result<OpResult> paste_clipboard_as_file(const Path& directory, const ClipboardFilePayload& payload,
                                         const EngineOptions& options,
                                         const std::stop_token& stop) {
    (void)options;
    if (auto c = check_folder(directory); !c) {
        return Unexpected<Error>(c.error());
    }
    if (payload.bytes.empty()) {
        return fail(ErrorCode::InvalidArgument, "clipboard is empty");
    }
    if (payload.is_png) {
        static constexpr std::array<std::uint8_t, 8> kSig = {0x89, 'P',  'N',  'G',
                                                             '\r', '\n', 0x1A, '\n'};
        if (payload.bytes.size() < kSig.size() ||
            !std::equal(kSig.begin(), kSig.end(), payload.bytes.begin())) {
            return fail(ErrorCode::InvalidArgument, "clipboard image is not PNG data");
        }
    }
    auto n = checked_name(payload.suggested_name,
                          payload.is_png ? "Pasted image.png" : "Pasted text.txt");
    if (!n) {
        return Unexpected<Error>(n.error());
    }
    std::string name = std::move(*n);
    if (payload.is_png && !ends_with_icase(name, ".png")) {
        name += ".png";
        if (validate_new_name(name) != NameError::None) {
            return fail(ErrorCode::InvalidArgument, "invalid file name");
        }
    }
    const Path dir = directory.lexically_normal();
    auto created = publish_new_file(dir, name, payload.bytes, 0666U & ~current_umask(), stop);
    if (!created) {
        return Unexpected<Error>(created.error());
    }
    return created_file_result(dir, *created);
}

Result<OpResult> create_folder_with_selection(const Path& parent_dir, std::string_view folder_name,
                                              Span<const Path> sources,
                                              const EngineOptions& options,
                                              const ConflictResolver& resolve,
                                              const ProgressSink& progress,
                                              const std::stop_token& stop) {
    if (sources.empty()) {
        return fail(ErrorCode::InvalidArgument, "no items selected");
    }
    if (auto c = check_folder(parent_dir); !c) {
        return Unexpected<Error>(c.error());
    }
    auto n = checked_name(folder_name, "New Folder");
    if (!n) {
        return Unexpected<Error>(n.error());
    }
    OpRequest mk;
    mk.kind = OpKind::MakeDirectory;
    mk.destination = parent_dir.lexically_normal();
    mk.new_name = *n;
    mk.conflict = ConflictPolicy::KeepBoth; // "New Folder (2)" when taken
    auto made = run_operation(mk, options, {}, progress, stop);
    if (!made) {
        return Unexpected<Error>(made.error());
    }
    if (made->items.empty() || made->items.front().status != ItemStatus::Done) {
        return std::move(*made);
    }
    const Path folder = made->items.front().destination;

    OpRequest mv;
    mv.kind = OpKind::Move;
    mv.sources.assign(sources.begin(), sources.end());
    mv.destination = folder;
    mv.conflict = ConflictPolicy::Ask;
    auto moved = run_operation(mv, options, resolve, progress, stop);
    if (!moved) {
        (void)::rmdir(folder.c_str()); // S1c: the empty folder this call just made
        return Unexpected<Error>(moved.error());
    }
    OpResult out;
    out.kind = OpKind::Move;
    detail::append_result(out, std::move(*made), OpKind::Move, folder);
    detail::append_result(out, std::move(*moved), OpKind::Move, folder);
    return out;
}

Result<OpResult> rotate_image_file(const Path& image_path, ImageRotation rotation,
                                   const std::stop_token& stop) {
    if (image_path.empty() || !image_path.is_absolute()) {
        return fail(ErrorCode::InvalidArgument, "rotate: path must be absolute");
    }
    const Path path = image_path.lexically_normal();
    const int in_fd = ::open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NOCTTY);
    if (in_fd < 0) {
        return Unexpected<Error>(sys_error(errno, "rotate: cannot open", path));
    }
    struct stat before {};
    if (::fstat(in_fd, &before) != 0 || !S_ISREG(before.st_mode)) {
        ::close(in_fd);
        return fail(ErrorCode::InvalidArgument, "rotate: not a regular file: " + path.native());
    }
    const detail::ImageFormat format = detail::sniff_image_format(in_fd);
    if (format == detail::ImageFormat::Unknown) {
        ::close(in_fd);
        return fail(ErrorCode::Unsupported, "rotate: only PNG and JPEG images can be rotated");
    }
    std::FILE* in = ::fdopen(in_fd, "rb");
    if (in == nullptr) {
        ::close(in_fd);
        return fail(ErrorCode::OutOfMemory, "rotate: fdopen failed");
    }
    auto temp = create_temp_in(path.parent_path(), path.filename().native());
    if (!temp) {
        (void)std::fclose(in);
        return Unexpected<Error>(temp.error());
    }
    const Path tmp = temp->first;
    std::FILE* out = ::fdopen(temp->second, "wb");
    if (out == nullptr) {
        ::close(temp->second);
        (void)::unlink(tmp.c_str());
        (void)std::fclose(in);
        return fail(ErrorCode::OutOfMemory, "rotate: fdopen failed");
    }
    auto rotated =
        detail::rotate_image_stream(format, in, out, rotation == ImageRotation::Clockwise90, stop);
    (void)std::fclose(in);
    const bool flushed = std::fflush(out) == 0 && ::fsync(::fileno(out)) == 0;
    // Same permission bits as the original (setuid/setgid never kept on a rewritten file).
    (void)::fchmod(::fileno(out), before.st_mode & 01777U);
    const bool closed = std::fclose(out) == 0;
    if (!rotated || !flushed || !closed) {
        (void)::unlink(tmp.c_str());
        if (!rotated) {
            return Unexpected<Error>(rotated.error());
        }
        return fail(ErrorCode::IoError, "rotate: cannot write " + tmp.native());
    }
    if (stop.stop_requested()) {
        (void)::unlink(tmp.c_str());
        return fail(ErrorCode::Cancelled, "rotate: cancelled");
    }
    // The original must be the file we read (S12-style guard) before it is replaced.
    struct stat now {};
    if (::lstat(path.c_str(), &now) != 0 || !detail::same_inode(now, before) ||
        now.st_size != before.st_size || now.st_mtim.tv_sec != before.st_mtim.tv_sec ||
        now.st_mtim.tv_nsec != before.st_mtim.tv_nsec) {
        (void)::unlink(tmp.c_str());
        return fail(ErrorCode::InvalidArgument, "rotate: file changed meanwhile: " + path.native());
    }
    if (::rename(tmp.c_str(), path.c_str()) != 0) {
        const int err = errno;
        (void)::unlink(tmp.c_str());
        return Unexpected<Error>(sys_error(err, "rotate: cannot replace", path));
    }
    OpResult r;
    r.kind = OpKind::Rename;
    ItemOutcome item;
    item.source = path;
    item.destination = path;
    item.status = ItemStatus::Done;
    r.items.push_back(std::move(item));
    r.done = 1;
    r.touched_folders.push_back(path.parent_path());
    struct stat after {};
    if (::lstat(path.c_str(), &after) == 0) {
        r.bytes_done = static_cast<std::uint64_t>(after.st_size);
    }
    return r;
}

} // namespace navigator::ops

namespace navigator::organizer {

Result<ops::OpResult> apply_organizer_plan(const OrganizerPlan& plan,
                                           const ops::EngineOptions& options,
                                           const ops::ConflictResolver& resolve,
                                           const ops::ProgressSink& progress,
                                           const std::stop_token& stop) {
    using ops::OpKind;
    using ops::OpRequest;
    if (plan.root.empty() || !plan.root.is_absolute()) {
        return fail(ErrorCode::InvalidArgument, "organizer: plan root must be absolute");
    }
    const Path root = plan.root.lexically_normal();
    ops::OpResult out;
    out.kind = OpKind::Move;
    auto run_part = [&](const OpRequest& req) -> bool {
        if (stop.stop_requested()) {
            out.cancelled = true;
            return false;
        }
        auto r = ops::run_operation(req, options, resolve, progress, stop);
        if (!r) {
            for (const Path& p : req.sources.empty()
                                     ? std::vector<Path>{req.destination / req.new_name}
                                     : req.sources) {
                ops::ItemOutcome o;
                o.source = p;
                o.status = ops::ItemStatus::Failed;
                o.error = r.error();
                out.items.push_back(std::move(o));
                ++out.failed;
            }
            return !stop.stop_requested();
        }
        ops::detail::append_result(out, std::move(*r), OpKind::Move, root);
        return !out.cancelled;
    };

    std::vector<const PlanStep*> moves;
    std::vector<const PlanStep*> renames;
    std::vector<Path> trash;
    for (const PlanStep& s : plan.steps) {
        if (s.status != StepStatus::Ready) {
            continue;
        }
        if (s.source.empty() || !ops::is_same_or_inside(s.source, root) || s.source == root) {
            continue; // never act outside the planned folder
        }
        switch (s.action) {
        case ActionKind::MoveToFolder:
            if (!s.destination.empty() && ops::is_same_or_inside(s.destination, root)) {
                moves.push_back(&s);
            }
            break;
        case ActionKind::Rename:
            if (!s.destination.empty() && s.destination.parent_path() == s.source.parent_path()) {
                renames.push_back(&s);
            }
            break;
        case ActionKind::MoveToTrash: trash.push_back(s.source); break;
        }
    }

    // 1. Folders the moves need, outermost first (MakeDirectory steps: undo rmdirs them while
    //    empty, S1c).
    std::vector<Path> made;
    for (const PlanStep* s : moves) {
        const Path dir = s->destination.parent_path();
        std::vector<Path> chain;
        for (Path p = dir; p != root && ops::is_same_or_inside(p, root); p = p.parent_path()) {
            chain.push_back(p);
        }
        for (const Path& folder : std::views::reverse(chain)) {
            if (std::find(made.begin(), made.end(), folder) != made.end()) {
                continue;
            }
            struct stat st {};
            if (::lstat(folder.c_str(), &st) == 0) {
                continue; // exists (a non-folder makes the move fail item-wise below)
            }
            OpRequest mk;
            mk.kind = OpKind::MakeDirectory;
            mk.destination = folder.parent_path();
            mk.new_name = folder.filename().native();
            mk.conflict = ops::ConflictPolicy::Skip;
            if (!run_part(mk)) {
                return out;
            }
            made.push_back(folder);
        }
    }
    // 2. Moves, one request per destination folder (submission order kept).
    std::vector<std::pair<Path, std::vector<Path>>> by_dir;
    for (const PlanStep* s : moves) {
        const Path dir = s->destination.parent_path();
        auto it = std::find_if(by_dir.begin(), by_dir.end(),
                               [&](const auto& g) { return g.first == dir; });
        if (it == by_dir.end()) {
            by_dir.push_back({dir, {s->source}});
        } else {
            it->second.push_back(s->source);
        }
    }
    for (auto& [dir, sources] : by_dir) {
        OpRequest mv;
        mv.kind = OpKind::Move;
        mv.sources = std::move(sources);
        mv.destination = dir;
        mv.conflict = ops::ConflictPolicy::Ask;
        if (!run_part(mv)) {
            return out;
        }
    }
    // 3. Renames in place.
    for (const PlanStep* s : renames) {
        OpRequest rn;
        rn.kind = OpKind::Rename;
        rn.sources = {s->source};
        rn.new_name = s->destination.filename().native();
        rn.conflict = ops::ConflictPolicy::Ask;
        if (!run_part(rn)) {
            return out;
        }
    }
    // 4. Trash (S2: never a permanent fallback).
    if (!trash.empty()) {
        OpRequest tr;
        tr.kind = OpKind::Trash;
        tr.sources = std::move(trash);
        (void)run_part(tr);
    }
    return out;
}

} // namespace navigator::organizer

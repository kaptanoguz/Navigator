// src/ui/path/path_entry.cpp — see path_entry.hpp.
#include "path/path_entry.hpp"

#include <algorithm>
#include <cstdlib>
#include <set>

#include <navigator/i18n.hpp>
#include <navigator/platform.hpp>

#include "i18n/catalog.hpp"

namespace navigator::ui {
namespace {

constexpr std::size_t kNpos = static_cast<std::size_t>(-1);

// Request ids are unique across every PathEntry (they share one worker).
std::uint64_t g_next_request = 1;

std::optional<std::string> env_lookup(std::string_view name) {
    const std::string key(name);
    // NOLINTNEXTLINE(concurrency-mt-unsafe): nothing in Navigator calls setenv after startup.
    const char* v = std::getenv(key.c_str());
    if (v == nullptr) {
        return std::nullopt;
    }
    return std::string(v);
}

bool has_prefix(const Path& p, const Path& base) {
    auto pi = p.begin();
    for (auto bi = base.begin(); bi != base.end(); ++bi, ++pi) {
        if (bi->empty()) {
            continue;
        }
        if (pi == p.end() || *pi != *bi) {
            return false;
        }
    }
    return true;
}

bool contains_folded(std::string_view haystack, std::string_view needle) {
    if (needle.empty()) {
        return true;
    }
    return fs::fold_name(haystack).find(fs::fold_name(needle)) != std::string::npos;
}

PathItem::Kind item_kind(GotoSource::Kind k) {
    switch (k) {
    case GotoSource::Kind::Recent: return PathItem::Kind::Recent;
    case GotoSource::Kind::Bookmark: return PathItem::Kind::Bookmark;
    case GotoSource::Kind::Place: return PathItem::Kind::Place;
    }
    return PathItem::Kind::Place;
}

std::string_view trimmed_view(std::string_view text) noexcept {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) {
        text.remove_prefix(1);
    }
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) {
        text.remove_suffix(1);
    }
    return text;
}

struct ExpandedAliasInput {
    std::string alias_token; // e.g. "@proj"
    Path alias_target;       // e.g. "/home/user/proj"
    std::string expanded_input;
};

std::optional<ExpandedAliasInput> expand_alias_subpath(std::string_view text,
                                                       const aliases::AliasStore* store) {
    const std::string_view t = trimmed_view(text);
    if (store == nullptr || !t.starts_with('@')) {
        return std::nullopt;
    }
    const std::size_t slash = t.find('/');
    if (slash == std::string_view::npos) {
        return std::nullopt;
    }
    std::string token(t.substr(0, slash));
    const std::optional<Path> target = store->lookup(std::string_view(token).substr(1));
    if (!target.has_value()) {
        return std::nullopt;
    }
    const std::string_view sub = t.substr(slash);
    const std::string base = target->string();
    std::string expanded = (base == "/") ? std::string(sub) : (base + std::string(sub));
    return ExpandedAliasInput{std::move(token), *target, std::move(expanded)};
}

void rewrite_alias_completions(std::vector<path_input::Completion>& list,
                               const ExpandedAliasInput& ai) {
    const std::string base = ai.alias_target.string();
    const std::string target_prefix = (base == "/") ? std::string("/") : (base + "/");
    const std::string alias_prefix = ai.alias_token + "/";
    for (path_input::Completion& c : list) {
        if (c.text.starts_with(target_prefix)) {
            c.text.replace(0, target_prefix.size(), alias_prefix);
        }
    }
}

bool is_external_uri(const aliases::ParsedAddressInput& parsed) noexcept {
    if (parsed.kind != aliases::AddressInputKind::Uri) {
        return false;
    }
    const std::string_view u = parsed.raw;
    constexpr std::string_view kFile = "file://";
    if (u.size() >= kFile.size()) {
        bool file_scheme = true;
        for (std::size_t i = 0; i < kFile.size(); ++i) {
            const auto ch = static_cast<unsigned char>(u[i]);
            const char lower = (ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch + ('a' - 'A'))
                                                        : static_cast<char>(ch);
            if (lower != kFile[i]) {
                file_scheme = false;
                break;
            }
        }
        if (file_scheme) {
            return false; // file:// URIs are resolved locally by path_input::resolve_input()
        }
    }
    return true;
}

} // namespace

bool looks_like_path(std::string_view text) noexcept {
    std::size_t i = 0;
    while (i < text.size() && (text[i] == ' ' || text[i] == '\t')) {
        ++i;
    }
    if (i >= text.size()) {
        return false;
    }
    const char c = text[i];
    if (c == '/' || c == '~' || c == '$' || c == '%' || c == '.' || c == '@' || c == '\'' ||
        c == '"') {
        return true;
    }
    return text.find('/') != std::string_view::npos;
}

std::string display_path(const Path& path, const Path& home) {
    if (!home.empty() && home != home.root_path() && has_prefix(path, home)) {
        const Path rest = path.lexically_relative(home);
        if (rest.empty() || rest == ".") {
            return "~";
        }
        return fs::to_display_name("~/" + rest.string());
    }
    return fs::to_display_name(path.string());
}

path_input::ExpandContext PathEntry::ui_context() const {
    path_input::ExpandContext ctx;
    ctx.home = home_;
    ctx.cwd = cwd_;
    ctx.env = env_lookup;
    ctx.percent_variables = true;
    return ctx; // no user_home: "~name" resolves on the worker only
}

path_input::ExpandContext PathEntry::worker_context() const {
    path_input::ExpandContext ctx = ui_context();
    ctx.user_home = [](std::string_view name) -> std::optional<Path> {
        Result<Path> h = platform::user_home(name);
        if (!h) {
            return std::nullopt;
        }
        return *h;
    };
    return ctx;
}

void PathEntry::open(std::string_view text, bool select_all, const Path& cwd, const Path& home,
                     std::vector<GotoSource> sources, double now_ms) {
    open_ = true;
    edited_ = false;
    cwd_ = cwd;
    home_ = home;
    sources_ = std::move(sources);
    edit_.set(text, select_all);
    error_.clear();
    cache_ = Cache{};
    completions_.clear();
    completions_are_aliases_ = false;
    debounce_at_.reset();
    completion_id_ = 0;
    resolve_id_ = 0;
    pending_resolve_raw_.clear();
    outcome_.reset();
    changed(now_ms);
    edited_ = false;
    user_moved_ = false;
    highlight_ = default_highlight();
}

void PathEntry::close() {
    open_ = false;
    edited_ = false;
    items_.clear();
    completions_.clear();
    completions_are_aliases_ = false;
    sources_.clear();
    error_.clear();
    debounce_at_.reset();
    resolve_id_ = 0;
    pending_resolve_raw_.clear();
    completion_id_ = 0;
    cache_ = Cache{};
}

void PathEntry::changed(double now_ms) {
    edited_ = true;
    error_.clear();
    const std::string& text = edit_.text();
    const std::string_view trimmed = trimmed_view(text);
    preview_.reset();
    completions_.clear();
    completions_are_aliases_ = false;
    debounce_at_.reset();

    if (trimmed.starts_with('@') && trimmed.find('/') == std::string_view::npos) {
        completion_id_ = 0;
        if (aliases_ != nullptr) {
            if (const auto exact = aliases_->resolve_alias_path(trimmed); exact.has_value()) {
                path_input::ExpandedPath ep;
                ep.path = *exact;
                preview_ = std::move(ep);
            }
            for (const aliases::AliasCompletion& ac :
                 aliases_->complete(trimmed, kMaxCompletions)) {
                path_input::Completion c;
                c.name = "@" + ac.name;
                c.text = ac.text;
                c.path = ac.target;
                completions_.push_back(std::move(c));
            }
            completions_are_aliases_ = !completions_.empty();
        }
        rebuild();
        user_moved_ = false;
        highlight_ = default_highlight();
        return;
    }

    const std::optional<ExpandedAliasInput> alias_in = expand_alias_subpath(text, aliases_);
    if (trimmed.starts_with('@') && !alias_in.has_value()) {
        completion_id_ = 0;
        rebuild();
        user_moved_ = false;
        highlight_ = default_highlight();
        return;
    }

    const aliases::AliasStore empty_aliases;
    const aliases::AliasStore& store = aliases_ != nullptr ? *aliases_ : empty_aliases;
    const aliases::ParsedAddressInput classified =
        aliases::classify_address_input(text, store, commands_enabled_, false);
    if (is_external_uri(classified)) {
        completion_id_ = 0;
        rebuild();
        user_moved_ = false;
        highlight_ = default_highlight();
        return;
    }

    const std::string effective = alias_in.has_value() ? alias_in->expanded_input : text;
    if (!effective.empty()) {
        if (Result<path_input::ExpandedPath> e =
                path_input::expand_user_path(effective, ui_context());
            e) {
            preview_ = std::move(*e);
        }
    }
    const bool want = mode_ == PathEntryMode::GoTo ? !effective.empty() : true;
    if (want) {
        if (Result<path_input::CompletionQuery> q =
                path_input::parse_completion_input(effective, ui_context());
            q) {
            wanted_key_ = q->typed_dir;
            if (cache_.valid && cache_.key == q->typed_dir) {
                path_input::CompletionQuery query = cache_.query;
                query.prefix = q->prefix;
                path_input::CompletionOptions o;
                o.max_results = kMaxCompletions;
                completions_ = path_input::match_completions(query, cache_.entries, o);
                if (alias_in.has_value()) {
                    rewrite_alias_completions(completions_, *alias_in);
                }
                // Served from the cache: an in-flight request for another folder is now stale
                // and must not replace these completions when it arrives (BUG-P4-1).
                completion_id_ = 0;
            } else {
                pending_input_ = effective;
                debounce_at_ = now_ms + kDebounceMs;
            }
        }
    }
    rebuild();
    user_moved_ = false;
    highlight_ = default_highlight();
}

void PathEntry::request_completion(double now_ms) {
    (void)now_ms;
    debounce_at_.reset();
    CompletionRequest req;
    req.id = g_next_request++;
    req.input = pending_input_;
    req.context = worker_context();
    completion_id_ = req.id;
    requested_key_ = wanted_key_;
    if (worker_ != nullptr) {
        worker_->complete(std::move(req));
    } else {
        apply_completion(run_completion(req));
    }
}

void PathEntry::tick(double now_ms) {
    if (open_ && debounce_at_ && now_ms >= *debounce_at_) {
        request_completion(now_ms);
    }
}

bool PathEntry::poll(double now_ms) {
    (void)now_ms;
    if (!open_ || worker_ == nullptr) {
        return false;
    }
    bool changed_any = false;
    if (std::optional<CompletionReply> r = worker_->take_completion(); r) {
        if (r->id == completion_id_) {
            apply_completion(std::move(*r));
            changed_any = true;
        }
    }
    if (std::optional<ResolveReply> r = worker_->take_resolve(); r) {
        if (r->id == resolve_id_) {
            apply_resolve(std::move(*r), resolve_new_tab_);
            changed_any = true;
        }
    }
    return changed_any;
}

void PathEntry::apply_completion(CompletionReply reply) {
    completion_id_ = 0;
    cache_.valid = reply.ok;
    cache_.key = requested_key_;
    cache_.query = std::move(reply.query);
    cache_.entries = std::move(reply.entries);
    // Re-match with the current text (the user may have typed on meanwhile).
    const std::size_t keep = highlight_;
    completions_.clear();
    completions_are_aliases_ = false;
    const std::optional<ExpandedAliasInput> alias_in = expand_alias_subpath(edit_.text(), aliases_);
    const std::string effective = alias_in.has_value() ? alias_in->expanded_input : edit_.text();
    if (Result<path_input::CompletionQuery> q =
            path_input::parse_completion_input(effective, ui_context());
        q && cache_.valid && q->typed_dir == cache_.key &&
        (mode_ == PathEntryMode::AddressBar || !effective.empty())) {
        path_input::CompletionQuery query = cache_.query;
        query.prefix = q->prefix;
        path_input::CompletionOptions o;
        o.max_results = kMaxCompletions;
        completions_ = path_input::match_completions(query, cache_.entries, o);
        if (alias_in.has_value()) {
            rewrite_alias_completions(completions_, *alias_in);
        }
    }
    rebuild();
    if (user_moved_ && keep < items_.size()) {
        highlight_ = keep;
    } else {
        highlight_ = default_highlight();
    }
}

std::size_t PathEntry::default_highlight() const {
    if (mode_ != PathEntryMode::GoTo || items_.empty()) {
        return kNpos;
    }
    // Design review Phase 4 O1: when the typed path does not exist but completes, Enter goes
    // to the first completion ("~/B" -> "~/Belgeler"); the Typed row stays the preview. An
    // exact name, or a folder path ending in '/', keeps the Typed row ("~/Downloads", "/").
    if (items_[0].kind != PathItem::Kind::Typed) {
        return 0;
    }
    if (items_[0].is_uri || items_[0].is_command) {
        return 0;
    }
    std::size_t first = kNpos;
    for (std::size_t i = 0; i < items_.size(); ++i) {
        if (items_[i].kind == PathItem::Kind::Completion) {
            first = i;
            break;
        }
    }
    if (first == kNpos) {
        return 0;
    }
    if (completions_are_aliases_) {
        return preview_.has_value() ? 0 : first;
    }
    if (!cache_.valid) {
        return 0;
    }
    const std::optional<ExpandedAliasInput> alias_in = expand_alias_subpath(edit_.text(), aliases_);
    const std::string effective = alias_in.has_value() ? alias_in->expanded_input : edit_.text();
    const Result<path_input::CompletionQuery> q =
        path_input::parse_completion_input(effective, ui_context());
    if (!q || q->prefix.empty() || q->typed_dir != cache_.key) {
        return 0;
    }
    for (const fs::DirEntry& e : cache_.entries) {
        if (e.name == q->prefix) {
            return 0; // the typed path exists as typed
        }
    }
    return first;
}

void PathEntry::rebuild() {
    items_.clear();
    const std::string& text = edit_.text();
    std::set<Path> seen;
    const auto add_completions = [&] {
        for (const path_input::Completion& c : completions_) {
            if (seen.contains(c.path)) {
                continue;
            }
            seen.insert(c.path);
            PathItem it;
            it.kind = PathItem::Kind::Completion;
            it.section = PathItem::Section::Matches;
            it.label = c.name;
            it.detail = display_path(c.path, home_);
            it.path = c.path;
            it.completion_text = c.text;
            it.is_symlink = c.is_symlink;
            it.is_alias = completions_are_aliases_;
            items_.push_back(std::move(it));
        }
    };
    if (mode_ == PathEntryMode::AddressBar) {
        if (edited_) {
            add_completions();
        }
        return;
    }
    const auto add_source = [&](const GotoSource& s, PathItem::Section section) {
        if (seen.contains(s.path)) {
            return;
        }
        seen.insert(s.path);
        PathItem it;
        it.kind = item_kind(s.kind);
        it.section = section;
        it.label = s.label;
        it.detail = display_path(s.path, home_);
        it.path = s.path;
        it.status = s.status;
        it.place = s.place;
        items_.push_back(std::move(it));
    };
    const auto add_alias_item = [&](const aliases::FolderAlias& fa) {
        if (seen.contains(fa.target)) {
            return;
        }
        seen.insert(fa.target);
        PathItem it;
        it.kind = PathItem::Kind::Bookmark;
        it.section = PathItem::Section::Aliases;
        it.label = "@" + fa.name;
        it.detail = display_path(fa.target, home_);
        it.path = fa.target;
        it.is_alias = true;
        items_.push_back(std::move(it));
    };
    const auto section_of = [](const GotoSource& s) {
        return s.kind == GotoSource::Kind::Recent ? PathItem::Section::Recents
                                                  : PathItem::Section::Places;
    };
    if (text.empty()) {
        for (const GotoSource& s : sources_) {
            if (s.kind == GotoSource::Kind::Recent) {
                add_source(s, PathItem::Section::Recents);
            }
        }
        if (aliases_ != nullptr) {
            for (const aliases::FolderAlias& fa : aliases_->all()) {
                add_alias_item(fa);
            }
        }
        for (const GotoSource& s : sources_) {
            if (s.kind != GotoSource::Kind::Recent) {
                add_source(s, PathItem::Section::Places);
            }
        }
        return;
    }
    // The typed text itself (Enter resolves it).
    {
        const aliases::AliasStore empty_aliases;
        const aliases::AliasStore& store = aliases_ != nullptr ? *aliases_ : empty_aliases;
        const aliases::ParsedAddressInput classified =
            aliases::classify_address_input(text, store, commands_enabled_, false);
        PathItem typed;
        typed.kind = PathItem::Kind::Typed;
        typed.section = PathItem::Section::Typed;
        typed.label = text;
        if (is_external_uri(classified)) {
            typed.is_uri = true;
            typed.detail = classified.raw;
        } else if (classified.kind == aliases::AddressInputKind::Command && completions_.empty()) {
            typed.is_command = true;
            typed.detail = display_path(cwd_, home_);
        } else if (preview_) {
            typed.path = preview_->path;
            typed.detail = fs::to_display_name(preview_->path.string());
        }
        items_.push_back(std::move(typed));
    }
    if (looks_like_path(text)) {
        add_completions();
        const std::string needle =
            preview_ ? fs::to_display_name(preview_->path.string()) : std::string(text);
        for (const GotoSource& s : sources_) {
            if (s.kind != GotoSource::Kind::Place &&
                contains_folded(fs::to_display_name(s.path.string()), needle)) {
                add_source(s, section_of(s));
            }
        }
        return;
    }
    for (const GotoSource& s : sources_) {
        if (s.kind == GotoSource::Kind::Recent &&
            (contains_folded(s.label, text) ||
             contains_folded(fs::to_display_name(s.path.string()), text))) {
            add_source(s, PathItem::Section::Recents);
        }
    }
    if (aliases_ != nullptr) {
        for (const aliases::FolderAlias& fa : aliases_->all()) {
            if (contains_folded(fa.name, text) ||
                contains_folded(fs::to_display_name(fa.target.string()), text)) {
                add_alias_item(fa);
            }
        }
    }
    for (const GotoSource& s : sources_) {
        if (s.kind != GotoSource::Kind::Recent &&
            (contains_folded(s.label, text) ||
             contains_folded(fs::to_display_name(s.path.string()), text))) {
            add_source(s, PathItem::Section::Places);
        }
    }
    add_completions();
}

std::optional<PathOutcome> PathEntry::take_outcome() {
    std::optional<PathOutcome> out;
    out.swap(outcome_);
    return out;
}

void PathEntry::move(std::ptrdiff_t delta) {
    user_moved_ = true;
    if (items_.empty()) {
        highlight_ = kNpos;
        return;
    }
    const auto last = static_cast<std::ptrdiff_t>(items_.size()) - 1;
    if (highlight_ == kNpos) {
        if (delta > 0) {
            highlight_ = static_cast<std::size_t>(std::min(delta - 1, last));
        }
        return;
    }
    const std::ptrdiff_t next = static_cast<std::ptrdiff_t>(highlight_) + delta;
    if (mode_ == PathEntryMode::AddressBar && next < 0) {
        highlight_ = kNpos;
        return;
    }
    highlight_ = static_cast<std::size_t>(std::clamp(next, std::ptrdiff_t{0}, last));
}

void PathEntry::set_highlight(std::size_t index) noexcept {
    user_moved_ = true;
    highlight_ = index < items_.size() ? index : kNpos;
}

bool PathEntry::accept_completion(double now_ms) {
    const PathItem* pick = nullptr;
    if (highlight_ < items_.size() && items_[highlight_].kind == PathItem::Kind::Completion) {
        pick = &items_[highlight_];
    } else {
        for (const PathItem& it : items_) {
            if (it.kind == PathItem::Kind::Completion) {
                pick = &it;
                break;
            }
        }
    }
    if (pick == nullptr) {
        return false;
    }
    const std::string text = pick->completion_text;
    edit_.set(text);
    changed(now_ms);
    return true;
}

void PathEntry::submit(bool new_tab) {
    if (resolve_id_ != 0) {
        return; // Enter already pressed; the reply decides
    }
    error_.clear();
    if (highlight_ < items_.size() && items_[highlight_].kind != PathItem::Kind::Typed) {
        const PathItem& it = items_[highlight_];
        if (it.status == places::LocationStatus::Offline) {
            error_ = substitute(tr("goto.offline"), "name", it.label);
            return;
        }
        if (it.status == places::LocationStatus::Missing) {
            error_ = substitute(tr("goto.not_found"), "path", display_path(it.path, home_));
            return;
        }
        PathOutcome o;
        o.kind = PathOutcome::Kind::Navigate;
        o.path = it.path;
        o.new_tab = new_tab;
        outcome_ = std::move(o);
        return;
    }
    const std::string& raw = edit_.text();
    const std::string_view trimmed = trimmed_view(raw);
    if (trimmed.empty()) {
        return;
    }
    const aliases::AliasStore empty_aliases;
    const aliases::AliasStore& store = aliases_ != nullptr ? *aliases_ : empty_aliases;
    const aliases::ParsedAddressInput parsed =
        aliases::classify_address_input(raw, store, commands_enabled_, false);
    if (is_external_uri(parsed)) {
        PathOutcome o;
        o.kind = PathOutcome::Kind::Navigate;
        o.is_uri = true;
        o.uri = parsed.raw;
        o.new_tab = new_tab;
        outcome_ = std::move(o);
        return;
    }
    if (trimmed.starts_with('@') && !parsed.alias_expanded_path.has_value()) {
        const std::size_t slash = trimmed.find('/');
        const std::string token(trimmed.substr(0, slash));
        error_ = substitute(tr("goto.unknown_alias"), "name", token);
        return;
    }
    pending_resolve_raw_ = raw;
    ResolveRequest req;
    req.id = g_next_request++;
    req.input = parsed.alias_expanded_path.has_value() ? parsed.alias_expanded_path->string() : raw;
    req.context = worker_context();
    resolve_id_ = req.id;
    resolve_new_tab_ = new_tab;
    if (worker_ != nullptr) {
        worker_->resolve(std::move(req));
    } else {
        ResolveReply reply;
        reply.id = req.id;
        reply.result = path_input::resolve_input(req.input, req.context);
        apply_resolve(std::move(reply), new_tab);
    }
}

void PathEntry::apply_resolve(ResolveReply reply, bool new_tab) {
    resolve_id_ = 0;
    std::string raw;
    if (pending_resolve_raw_.empty()) {
        raw = edit_.text();
    } else {
        raw = std::move(pending_resolve_raw_);
        pending_resolve_raw_.clear();
    }
    if (commands_enabled_ && !raw.empty() &&
        (!reply.result || (!reply.result->exists() && reply.result->unresolved.empty()))) {
        const aliases::AliasStore empty_aliases;
        const aliases::AliasStore& store = aliases_ != nullptr ? *aliases_ : empty_aliases;
        aliases::ParsedAddressInput cmd = aliases::classify_address_input(raw, store, true, false);
        if (cmd.kind == aliases::AddressInputKind::Command && !cmd.command_argv.empty()) {
            PathOutcome o;
            o.kind = PathOutcome::Kind::Navigate;
            o.is_command = true;
            o.command_argv = std::move(cmd.command_argv);
            o.working_dir = cwd_;
            o.new_tab = new_tab;
            outcome_ = std::move(o);
            return;
        }
    }
    if (!reply.result) {
        error_ =
            reply.result.error().code == ErrorCode::InvalidArgument
                ? std::string(tr("goto.invalid"))
                : std::string(tr("error." + std::string(to_string(reply.result.error().code))));
        return;
    }
    const path_input::ResolvedInput& r = *reply.result;
    if (!r.exists()) {
        // Only the root cause (design review Phase 4 O2): an unknown variable explains the
        // missing path by itself.
        if (!r.unresolved.empty()) {
            std::string names;
            for (const std::string& u : r.unresolved) {
                if (!names.empty()) {
                    names += ", ";
                }
                names += u;
            }
            error_ = substitute(tr("goto.unknown_variable"), "name", names);
        } else {
            error_ = substitute(tr("goto.not_found"), "path", display_path(r.path, home_));
        }
        return;
    }
    PathOutcome o;
    o.new_tab = new_tab;
    o.case_corrected = r.case_corrected;
    if (r.is_directory()) {
        o.kind = PathOutcome::Kind::Navigate;
        o.path = r.path;
    } else if (new_tab) {
        o.kind = PathOutcome::Kind::OpenFile;
        o.path = r.path;
    } else {
        o.kind = PathOutcome::Kind::RevealFile;
        o.path = r.path.parent_path();
        o.cursor_name = r.path.filename().string();
    }
    outcome_ = std::move(o);
}

bool PathEntry::busy() const noexcept {
    return debounce_at_.has_value() || completion_id_ != 0 || resolve_id_ != 0;
}

} // namespace navigator::ui

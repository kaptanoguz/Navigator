// navigator/aliases.hpp
//
// Purpose: v0.2.0 Folder Aliases (`@alias` / `@alias/subpath`) and Address-Bar Path-vs-Command
//          classification contract (`aliases.json`). No SDL, no process spawning here.
// Owner:   contracts (header); AliasStore & JSON in src/core/aliases.cpp, address classification
//          in src/core/path_input.cpp (role: core-fs).
// Thread-safety: AliasStore, FolderAlias, AliasCompletion, and ParsedAddressInput are plain
//                values. All pure helpers may run on the UI thread; load_aliases() / save_aliases()
//                perform blocking file I/O.
// Errors:  navigator::Result (types.hpp). No exceptions escape these functions.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <navigator/types.hpp>

namespace navigator::aliases {

inline constexpr std::string_view kAliasesFileName = "aliases.json";
inline constexpr std::size_t kMaxAliases = 128;

[[nodiscard]] inline Path aliases_file(const Path& config_root) {
    return config_root / kAliasesFileName;
}

struct FolderAlias {
    std::string name; // stored without leading '@', e.g. "proj"
    Path target;      // absolute normalized path

    friend bool operator==(const FolderAlias&, const FolderAlias&) = default;
};

struct AliasCompletion {
    std::string name;
    std::string text; // e.g. "@proj/"
    Path target;

    friend bool operator==(const AliasCompletion&, const AliasCompletion&) = default;
};

class AliasStore {
public:
    AliasStore() = default;

    // Inserts or updates `name` (leading '@' optional, trimmed; must be non-empty without '/',
    // whitespace, or NUL; `target` must be absolute).
    Result<void> set(std::string_view name, const Path& target);
    bool remove(std::string_view name);
    void clear() noexcept;

    [[nodiscard]] std::optional<Path> lookup(std::string_view name) const;
    [[nodiscard]] Span<const FolderAlias> all() const noexcept { return aliases_; }

    // Expands "@name" or "@name/sub/path" to `<target>/sub/path`. Returns nullopt when `input`
    // does not start with '@' or the alias is unknown.
    [[nodiscard]] std::optional<Path> resolve_alias_path(std::string_view input) const;

    // Returns prefix completions when `input` starts with '@' and contains no '/'.
    [[nodiscard]] std::vector<AliasCompletion> complete(std::string_view input,
                                                        std::size_t max_results = 32) const;

    friend bool operator==(const AliasStore&, const AliasStore&) = default;

private:
    std::vector<FolderAlias> aliases_;
};

// JSON persistence (`aliases.json`).
[[nodiscard]] Result<std::string> to_json(const AliasStore& store);
[[nodiscard]] Result<AliasStore> from_json(std::string_view text);
[[nodiscard]] Result<AliasStore> load_aliases(const Path& file);
Result<void> save_aliases(const Path& file, const AliasStore& store);

// ---------------------------------------------------------------------------------------------
// Address-bar path vs. command classification (implemented in src/core/path_input.cpp)
// ---------------------------------------------------------------------------------------------

enum class AddressInputKind : std::uint8_t {
    Empty = 0,
    Path = 1,
    Uri = 2,
    Command = 3,
};

struct ParsedAddressInput {
    AddressInputKind kind = AddressInputKind::Empty;
    std::string raw;
    std::optional<Path> alias_expanded_path;
    std::vector<std::string> command_argv; // non-empty only when kind == AddressInputKind::Command

    friend bool operator==(const ParsedAddressInput&, const ParsedAddressInput&) = default;
};

// Splits a command string into argv tokens respecting single/double quotes and backslash escapes
// (no shell expansion, no globbing). Errors: InvalidArgument on empty input or unterminated quote.
[[nodiscard]] Result<std::vector<std::string>> tokenize_command(std::string_view input);

// Classifies text entered in the address bar:
//   - Empty/whitespace -> Empty
//   - URIs (file://, smb://, sftp://, mtp://, http://, https://, etc.) -> Uri
//   - "@alias[/...]" matching a known alias -> Path (with alias_expanded_path set)
//   - Leading '/', '~', '.', '$VAR', '%VAR%', or when `path_exists` is true -> Path
//   - Otherwise, if `commands_enabled` is true and tokenize_command() succeeds -> Command
//   - Otherwise -> Path
[[nodiscard]] ParsedAddressInput classify_address_input(std::string_view input,
                                                        const AliasStore& aliases,
                                                        bool commands_enabled,
                                                        bool path_exists = false);

} // namespace navigator::aliases

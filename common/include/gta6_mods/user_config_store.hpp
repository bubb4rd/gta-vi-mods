#pragma once

// Shared update-safe user configuration path resolver & atomic persistence helper
// for all GTA VI VISE mods in gta-vi-mods.
//
// Why this exists:
//   Mod managers (such as Tequila) and manual ZIP updates replace files inside
//   `mods/<mod_id>/` or `packages/<mod_id>/`. Storing live mutable user settings
//   there wipes toggles, hotkeys, and protection flags on every update/reinstall.
//
// Storage contract:
//   1. Primary live config:   <runner_root>/config/<mod_id>/<filename>
//   2. Off-runner mirror:     %LOCALAPPDATA%/GtaVIMods/<mod_id>/<filename>
//   3. Migration precedence when primary does not exist yet:
//        (a) Off-runner %LOCALAPPDATA% mirror (survives full runner wipes/reinstalls)
//        (b) Explicit legacy paths (e.g. <runner_root>/<filename>,
//            <runner_root>/mods/<mod_id>/<filename>, <package_dir>/<filename>)
//   4. Release ZIPs ship read-only `<mod_id>.defaults.<ext>` so updates never
//      overwrite user settings.

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gta6_mods {

enum class ConfigSource : int {
    Defaults = 0,
    Primary = 1,
    MirrorBackup = 2,
    LegacyMigrated = 3,
};

struct UserConfigLocation {
    std::filesystem::path primary_path;  // <runner_root>/config/<mod_id>/<filename>
    std::filesystem::path mirror_path;   // %LOCALAPPDATA%/GtaVIMods/<mod_id>/<filename> (optional)
    std::filesystem::path load_path;     // Existing file chosen to read (empty if Defaults)
    ConfigSource source = ConfigSource::Defaults;
    bool needs_persist = false;          // True when migrated/restored or newly initialized
};

inline std::filesystem::path default_user_backup_root()
{
#ifdef _WIN32
    wchar_t buf[MAX_PATH]{};
    const DWORD n0 = GetEnvironmentVariableW(L"GTAVIMODS_CONFIG_BACKUP_DIR", buf, MAX_PATH);
    if (n0 > 0u && n0 < MAX_PATH) {
        return std::filesystem::path(buf);
    }
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
    if (n > 0u && n < MAX_PATH) {
        return std::filesystem::path(buf) / L"GtaVIMods";
    }
    const DWORD n2 = GetEnvironmentVariableW(L"APPDATA", buf, MAX_PATH);
    if (n2 > 0u && n2 < MAX_PATH) {
        return std::filesystem::path(buf) / L"GtaVIMods";
    }
#else
    if (const char* ovr = std::getenv("GTAVIMODS_CONFIG_BACKUP_DIR"); ovr && *ovr) {
        return std::filesystem::path(ovr);
    }
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg) {
        return std::filesystem::path(xdg) / "GtaVIMods";
    }
    if (const char* home = std::getenv("HOME"); home && *home) {
        return std::filesystem::path(home) / ".config" / "GtaVIMods";
    }
#endif
    return {};
}

// Resolves primary + durable off-runner mirror paths and picks the highest-priority
// existing file to load. Pass an explicit backup_root_override in offline unit tests
// (or empty path to use %LOCALAPPDATA%/GtaVIMods).
inline UserConfigLocation resolve_user_config(
    const std::filesystem::path& runner_root,
    std::string_view mod_id,
    std::string_view filename,
    std::span<const std::filesystem::path> legacy_candidates = {},
    const std::filesystem::path& backup_root_override = {})
{
    UserConfigLocation loc{};
    loc.primary_path = runner_root / "config" / mod_id / filename;

    const std::filesystem::path backup_root =
        backup_root_override.empty() ? default_user_backup_root() : backup_root_override;
    if (!backup_root.empty()) {
        loc.mirror_path = backup_root / mod_id / filename;
    }

    std::error_code ec;
    if (std::filesystem::exists(loc.primary_path, ec) && !ec) {
        loc.load_path = loc.primary_path;
        loc.source = ConfigSource::Primary;
        // Ensure mirror exists too if it was missing.
        loc.needs_persist =
            !loc.mirror_path.empty() && !std::filesystem::exists(loc.mirror_path, ec);
        return loc;
    }

    if (!loc.mirror_path.empty() && std::filesystem::exists(loc.mirror_path, ec) && !ec) {
        loc.load_path = loc.mirror_path;
        loc.source = ConfigSource::MirrorBackup;
        loc.needs_persist = true;
        return loc;
    }

    for (const auto& legacy : legacy_candidates) {
        if (legacy.empty())
            continue;
        ec.clear();
        if (std::filesystem::exists(legacy, ec) && !ec) {
            loc.load_path = legacy;
            loc.source = ConfigSource::LegacyMigrated;
            loc.needs_persist = true;
            return loc;
        }
    }

    loc.source = ConfigSource::Defaults;
    loc.needs_persist = true;
    return loc;
}

inline bool write_file_atomic(const std::filesystem::path& path, std::string_view content)
{
    if (path.empty())
        return false;
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }

    auto tmp_path = path;
    tmp_path += ".tmp";
    {
        std::ofstream ofs(tmp_path, std::ios::binary | std::ios::trunc);
        if (!ofs.is_open())
            return false;
        ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
        ofs.flush();
        if (!ofs.good())
            return false;
    }
#ifdef _WIN32
    return MoveFileExW(tmp_path.c_str(), path.c_str(),
                       MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    std::filesystem::rename(tmp_path, path, ec);
    return !ec;
#endif
}

// Atomically writes serialized config content to primary_path and mirrors it to mirror_path.
// Returns true if the primary file was written cleanly (mirror failure is non-fatal).
inline bool save_user_config_mirrored(const UserConfigLocation& loc, std::string_view content)
{
    const bool primary_ok = write_file_atomic(loc.primary_path, content);
    if (!loc.mirror_path.empty() && loc.mirror_path != loc.primary_path) {
        (void)write_file_atomic(loc.mirror_path, content);
    }
    return primary_ok;
}

inline const char* config_source_name(ConfigSource src) noexcept
{
    switch (src) {
        case ConfigSource::Primary:        return "primary";
        case ConfigSource::MirrorBackup:   return "mirror_backup";
        case ConfigSource::LegacyMigrated: return "legacy_migrated";
        case ConfigSource::Defaults:
        default:                           return "defaults";
    }
}

} // namespace gta6_mods

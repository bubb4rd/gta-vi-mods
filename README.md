# GTA VI Mods

Unofficial open-source mods for offline single-player GTA VI built on [VISE](https://github.com/letilav0/VISE). Each mod is self-contained with its own version, configuration, offline unit/ABI tests, and release ZIP.

Hoodwink is a separate market simulation project. Money Uncap can work alongside it. All three mods here build independently of Hoodwink and share configuration helpers under `common/`.

## Mods

| Mod | Version | Game Build | VISE | Description |
| :--- | :---: | :---: | :---: | :--- |
| [**Trunk Stash Combiner**](mods/trunk-stash-combiner/) | `1.2.0` | `1.0.2.1` | `0.7.1+` | Consolidate and top up vehicle trunk stash bags by category (`F9` inspect / `F8` combine, controller chords, ultrawide HUD). |
| [**Money Uncap**](mods/money-uncap/) | `0.6.0` | `1.0.2.1` | `0.7.1+` | Opt-in **Remove Money Cap** toggle raising BuckMe Bank (`$1B+`), Wallet, and Stash limits with a clean BuckMe `No Limit` UI, save-load balance protection, vanilla Offshore Invest goal preserved, and open trainer/Luau interop. |
| [**Phone Do Not Disturb**](mods/phone-dnd/) | `0.2.0` | `1.0.2.1` | `1.2.1+` | One-tap 3D phone icon and native Pause Menu Settings toggles to silence texts, incoming calls, social alerts, toasts, `[↑]` prompts, and phone ringtones/chimes. |

All mods target **offline single-player** GTA VI (`game_scarlett_master.exe`, COFF timestamp `0x6AF783D4`), verify binary prologues before hooking, and degrade safely on unrecognized builds.

## Installation (Players)

Back up your story save before installing or updating mods, and close the game first.

1. Install [VISE](https://github.com/letilav0/VISE/releases) (or a VISE-compatible runner such as Tequila).
2. Download a mod's release ZIP (or build it from source into `build/dist/`).
3. Import the ZIP in your runner or extract it into `packages/` so `packages/<mod_id>/vise.mod.json` exists.
4. Launch the game and check the mod's README for its menu location, controls, and configuration options.

## Update & Save Data Protection

All mods store mutable user settings **outside** Tequila/VISE package folders so uninstalling, reinstalling, or upgrading from GitHub Releases never wipes toggles, hotkeys, or protection flags:

- **Primary live config**: `<runner_root>/config/<mod_id>/<mod_id>.json` (or `.ini`)
- **Off-runner backup mirror**: `%LOCALAPPDATA%\GtaVIMods\<mod_id>\` (auto-restores settings even after a full runner wipe)
- **Read-only ZIP defaults**: Release ZIPs only ship `<mod_id>.defaults.*` so updates never overwrite live user files; legacy `mods/<mod_id>/` configs migrate automatically on first launch.

## Repository Structure

```text
gta-vi-mods/
├── CMakeLists.txt                   # Root build + CTest + package_all target
├── .github/workflows/windows.yml    # Windows x64 CI build, test, and artifact packaging
├── common/include/gta6_mods/        # Shared update-safe user config store (user_config_store.hpp)
├── docs/
│   ├── MOD_README_TEMPLATE.md       # Reusable layout & README blueprint for all mods
│   └── references.md                # VISE SDK & per-mod technical references
├── third_party/vise/                # Vendored VISE C/C++ SDK headers + MIT license
└── mods/
    ├── trunk-stash-combiner/        # Trunk bag consolidation & category top-up
    ├── money-uncap/                 # Protagonist currency cap uncapper + save protection
    └── phone-dnd/                   # Phone Do Not Disturb icon, settings, & audio/toast mute
```

## Build & Test on Windows (Developers)

Requires Windows x64, Visual Studio 2022+ (MSVC C++20), Ninja, and CMake 3.24+. All VISE SDK headers are vendored in `third_party/vise/include/`, and all offline CTest suites run without game files.

From an **x64 Visual Studio Developer PowerShell**:

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=cl
cmake --build build
ctest --test-dir build --output-on-failure
cmake --build build --target package_all
```

Packaged release ZIPs are written to `build/dist/`:

- `build/dist/trunk_bag_combiner-1.2.0.zip`
- `build/dist/money_uncap-0.6.0.zip`
- `build/dist/phone_dnd-0.2.0.zip`

## Adding a New Mod

1. Follow the standard directory layout and README structure in [docs/MOD_README_TEMPLATE.md](docs/MOD_README_TEMPLATE.md).
2. Add your mod under `mods/<mod-slug>/` with unique CMake target names, offline unit + ABI smoke tests, and a `package_<mod_id>` target writing to `${CMAKE_BINARY_DIR}/dist/`.
3. Register `add_subdirectory(mods/<mod-slug>)` and add `package_<mod_id>` to `package_all` in the root [CMakeLists.txt](CMakeLists.txt).
4. Add an entry to the **Mods** table above and record technical notes in [docs/references.md](docs/references.md).
5. Never commit game files, saves, logs, or compiled binaries (`.gitignore` excludes `build/`, `dist/`, `*.asi`, `*.zip`, `*.log`).

## License

Original code is licensed under the [MIT License](LICENSE). Bundled VISE SDK headers retain their [original MIT license](third_party/vise/LICENSE).

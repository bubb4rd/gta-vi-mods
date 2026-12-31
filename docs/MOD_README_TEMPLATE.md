# Mod README & Layout Template

Use this structure for every mod added under `mods/<mod-slug>/` so players and contributors get the same layout across the repository.

## Standard Mod Directory Layout

```text
mods/<mod-slug>/
├── CMakeLists.txt           # Reads version from package/vise.mod.json, builds .asi + tests + package_<mod_id>
├── README.md                # Follows the template below (bundled into the release ZIP)
├── include/<mod_id>/        # Public headers (config, optional C11 api.h, optional vise_menu_ext.h)
├── src/                     # Plugin implementation (core logic separated from runtime/hooks for offline tests)
├── tests/                   # Offline unit tests + Windows ABI smoke test (run via CTest without game files)
└── package/
    ├── vise.mod.json                  # VISE package manifest (schema: vise.mod.v1)
    ├── <mod_id>.defaults.json|.ini    # Read-only default reference (never overwrites live user config!)
    └── scripts/                       # Optional companion Luau scripts
```

### Update-Safe User Config Rule (Required for All Mods)

- Link `gta6_mods::common` and use `gta6_mods::resolve_user_config()` + `gta6_mods::save_user_config_mirrored()` (`common/include/gta6_mods/user_config_store.hpp`).
- Live user settings MUST be stored at `<runner_root>/config/<mod_id>/<mod_id>.json` (or `.ini`) and mirrored to `%LOCALAPPDATA%\GtaVIMods\<mod_id>\`.
- Never ship a mutable `<mod_id>.json`/`.ini` inside the release ZIP — ship `<mod_id>.defaults.*` so Tequila/GitHub Release updates never wipe user settings.

Every `package_<mod_id>` CMake target writes its release archive to `${CMAKE_BINARY_DIR}/dist/<mod_id>-<version>.zip` and is listed under `package_all` in the root `CMakeLists.txt`.

---

## README Template

```markdown
# <Mod Name>

One-sentence description of what the mod does for offline single-player GTA VI with [VISE](https://github.com/letilav0/VISE).

## Compatibility

| Requirement | Supported |
| :--- | :--- |
| **Game Build** | `1.0.2.1` (`game_scarlett_master.exe`, COFF `0x6AF783D4`) |
| **VISE** | `0.7.1+` / `1.2.1+` (specify minimum) |
| **Optional Integrations** | `vise-menu.asi` (zero hard dependency), third-party trainers / Luau scripts |
| **Save Safety** | Opt-in / reversible / whether it writes save data |

## Features

- Short, concrete bullet points of user-facing behavior.

## Installation & How to Run

Back up your save before installing any mod. Close the game before updating.

1. Download `<mod_id>-<version>.zip` from Releases (or build it from source).
2. Import the ZIP in Tequila or extract it into your runner's `packages/` folder so `packages/<mod_id>/vise.mod.json` exists.
3. Launch the game and explain the exact toggle/hotkey/menu path to activate and verify it.

## Configuration (`<mod_id>.json` or `<mod_id>.ini`)

Show the default config snippet or a concise key/default/description table.

## Examples & Mod Interop *(include only if needed)*

Add short, real examples (config overrides, VISE Event Bus commands, or C11 API calls) only when they clarify non-obvious usage.

## Troubleshooting & Diagnostics

Explain where logs live (`vise.log`, `<mod_id>_diag.log`) and how to capture diagnostics or fall back cleanly.

## Build from Source

From an x64 Visual Studio Developer shell at the repository root:

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=cl
cmake --build build --target <mod_id> <mod_id>_core_tests <mod_id>_abi_smoke_tests
ctest --test-dir build -R <mod_id> --output-on-failure
cmake --build build --target package_<mod_id>
```

The release ZIP is written to `build/dist/<mod_id>-<version>.zip`.

## License & Credits

MIT licensed ([LICENSE](../../LICENSE)). Built with [VISE](https://github.com/letilav0/VISE) ([VISE license](../../third_party/vise/LICENSE)).
```

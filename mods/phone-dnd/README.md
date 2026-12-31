<div align="center">

# Phone Do Not Disturb

**Take the long way home.**

Tap the crescent moon to silence calls, texts and social alerts. Your inbox keeps the messages and missed calls for later.

`v0.2.2` • `GTA VI 1.0.2.1` • `VISE 1.2.1+` • Offline story mode on Windows x64

[All Mods](https://github.com/bubb4rd/gta-vi-mods#pick-your-mod) • [Compatibility](#compatibility) • [Features](#features) • [Installation](#installation) • [Settings](#settings) • [Troubleshooting](#troubleshooting) • [For Developers](#for-developers)

</div>

---

## Compatibility

| Requirement | Supported |
| :--- | :--- |
| **Game Build** | `1.0.2.1` (`game_scarlett_master.exe`, COFF `0x6AF783D4`) |
| **VISE** | `1.2.1+` (requires `vise_game_ui.hpp` phone tile & Pause Menu Settings APIs) |
| **Optional Integrations** | `vise-menu.asi` (auto-attaches under **Extensions → Phone Do Not Disturb**, zero hard dependency), third-party trainers (`api.h`), Luau scripts (VISE Event Bus) |
| **Save Safety** | Opt-in (`Off` by default); messages and missed calls still land silently in your inbox without modifying save-file message slots |

---

## Features

- **One-tap 3D Phone Home Screen icon**: Click the **Do Not Disturb** crescent-moon icon directly on the smartphone to toggle without opening a blocking app screen (shows an active badge dot and glowing icon state).
- **Native Pause Menu Settings**: Synced toggle under **Pause → Settings → Do Not Disturb** plus a full granular category page under **Pause → VISE Plugins → Do Not Disturb**.
- **Comprehensive, granular silencing** (each category individually toggleable):
  - Bottom-right phone notification pills (`UIEVENTS::_EVENTS_UI_NOTIFY_ARRAY_APPENDED`, filtered strictly to `UiNotificationsDataProvider._simpleNotificationDataList`).
  - `[↑]` notification prompts (`HUD::_UI_PROMPT_SET_ATTRIBUTE`, attribute `68`).
  - HUD feed, BuckMe, Snapmatic, and world toasts (`hud.post` + UI feed getters).
  - Snapmatic/social and news delivery queues (`MISC::_GET_NEXT_SOCIAL_MEDIA_POST_TO_DELIVER` / `_NEWS_ITEM_TO_DELIVER` paused without advancing cursors).
  - Phone chimes & ringtones (`Phone_SoundSet_Default`, `notification`, `phone_default_ring`) while keeping manual phone UI clicks responsive when you open the handset.

---

## Installation

Back up your story save first and close the game before updating.

1. Ensure you are running **VISE `1.2.1+`** on GTA VI `1.0.2.1`.
2. Build `phone_dnd-0.2.2.zip` from the repository root using the [build instructions](#for-developers). Use the ZIP from `build/dist/`.
3. Import the ZIP through your runner or extract it once into its `packages/` folder so `packages/phone_dnd/vise.mod.json` exists.
4. Launch the game and toggle **Do Not Disturb** via any of:
   - **Phone Home Screen**: Pull up the phone and click the **Do Not Disturb** crescent-moon icon.
   - **Pause Menu**: **Pause → Settings → Do Not Disturb** or **Pause → VISE Plugins → Do Not Disturb**.
   - **VISE Mod Menu**: **Extensions → Phone Do Not Disturb** (when `vise-menu.asi` is installed).
   - **Optional Hotkey**: Set `"toggle_hotkey": "F11"` in `phone_dnd.json`.

---

## Settings

Live user settings are stored outside the package folder at `<runner_root>/config/phone_dnd/phone_dnd.json` (and mirrored to `%LOCALAPPDATA%\GtaVIMods\phone_dnd\`) so package updates never reset your DND toggles or extra muted hashes; legacy `phone_dnd.json` files migrate automatically on first launch.

```json
{
  "enabled": false,
  "silence_texts": true,
  "silence_calls": true,
  "silence_snapmatic_social": true,
  "silence_world_feeds": true,
  "silence_phone_audio": true,
  "suppress_phone_prompts": true,
  "show_phone_tile": true,
  "diagnostic_trace": false,
  "toggle_hotkey": "None",
  "hidden_hud_vis_nodes": [],
  "extra_muted_soundbanks": [],
  "extra_muted_cues": []
}
```

Any extra soundbank hash, audio cue hash, or `HudVisNode` ID discovered via diagnostics can be added directly to the three array fields without recompiling.

---

## Examples & Mod Interop

### VISE Event Bus (Luau & C++ mods)

```lua
vise.events.emit("phone_dnd:set", '{"enabled":true}')
vise.events.emit("phone_dnd:toggle", "")
vise.events.emit("phone_dnd:query", "")
```

### Third-Party C/C++ Trainers (`include/phone_dnd/api.h`)

The ZIP ships `include/phone_dnd/api.h` exporting `phone_dnd_get_api_v1()` for dynamic binding via `GetModuleHandleW(L"phone_dnd.asi")`.

---

## Troubleshooting

- If any app alert, soundbank, or HUD node still leaks through while DND is active, enable **Diagnostic Trace Logging** (`"diagnostic_trace": true`) or click **Dump Live Diagnostics** in **Pause → VISE Plugins → Do Not Disturb** (or emit `phone_dnd:diag`) to write `phone_dnd_diag.log`.
- Add any logged hashes to `extra_muted_soundbanks`, `extra_muted_cues`, or `hidden_hud_vis_nodes` in `phone_dnd.json`.

---

## For Developers

<details>
<summary><strong>Build from Source (Windows x64 MSVC + Ninja)</strong></summary>

Use CMake 3.24+, Ninja and Visual Studio 2022 or newer. Run these commands from the repository root in an x64 Visual Studio Developer PowerShell.

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=cl
cmake --build build --target phone_dnd phone_dnd_core_tests phone_dnd_abi_smoke_tests
ctest --test-dir build -R phone_dnd --output-on-failure
cmake --build build --target package_phone_dnd
```

The ZIP is written to `build/dist/phone_dnd-0.2.2.zip`.

</details>

---

## Licensing

Original code uses the [MIT License](https://github.com/bubb4rd/gta-vi-mods/blob/main/LICENSE). The [VISE SDK license](https://github.com/bubb4rd/gta-vi-mods/blob/main/third_party/vise/LICENSE) also applies to the bundled SDK headers. The ZIP includes both notices as `LICENSE` and `LICENSE-VISE`.

This unofficial project is unaffiliated with Rockstar Games, Take-Two Interactive or the VISE team.

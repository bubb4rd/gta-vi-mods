<div align="center">

# Money Uncap

**Bank the whole take.**

Raise your BuckMe Bank, Wallet and Stash cash limits while keeping the $2 million Offshore Invest goal. Turn on **Remove Money Cap** when you’re ready.

`v0.6.0` • `GTA VI 1.0.2.1` • `VISE 0.7.1+` • Offline story mode on Windows x64

[All Mods](https://github.com/bubb4rd/gta-vi-mods#pick-your-mod) • [Compatibility](#compatibility) • [Features](#features) • [Installation](#installation) • [Settings](#settings) • [Troubleshooting](#troubleshooting) • [For Developers](#for-developers)

</div>

---

## Compatibility

| Requirement | Supported |
| :--- | :--- |
| **Game Build** | `1.0.2.1` (`game_scarlett_master.exe`, COFF `0x6AF783D4`) |
| **VISE** | `0.7.1+` (ABI 1.6 `hooks` capability; `VISE::_SET_TEXT_LABEL` for BuckMe `No Limit` polish) |
| **Optional Integrations** | `vise-menu.asi` (auto-attaches under **Extensions → Money Uncap**, zero hard dependency), third-party trainers (`api.h`), Luau scripts (VISE Event Bus), economy mods (e.g., Hoodwink) |
| **Save Safety** | Opt-in (`Off` by default), back up saves before changing limits; `protect_saved_balances` (`true` by default) prevents story save loads from clamping saved balances > `$2M` even after a fresh reinstall; live config persists outside the package folder in `config/money_uncap/` + `%LOCALAPPDATA%\GtaVIMods\money_uncap\` |

---

## Features

- **Single opt-in toggle + update/reinstall protection**: `Remove Money Cap` is off by default, while `Protect Saved Balances` is on by default so story save loads (`0x0288B4E0`/`0x0288CE90`) can preserve a previously saved `$2M+` balance even if you update or reinstall the mod. Live settings persist in `<runner_root>/config/money_uncap/money_uncap.json` and mirror to `%LOCALAPPDATA%\GtaVIMods\money_uncap\`.
- **32-bit-safe multi-tier Bank uncapping**: Uses `$250,000,000/slot` (`ceiling / 8`) across dynamically resolved protagonist Bank, Wallet, and Stash slots — giving **`$1,000,000,000` (`$1B`)** across 4 unlocked bank tiers and up to `$1,500,000,000` across all 6 finite tiers without overflowing BuckMe's 32-bit signed slot-sum script.
- **BuckMe UI polish**: Clears the `Max Balance Reached` warning banner, keeps the **Offshore Invest / Family Goal** untouched at vanilla `$2M` (excludes `PATHSET_BANK_GOAL` `0x54A4FBDB`), and cleanly replaces BuckMe's `Limit $...` pill text with **`No Limit`** via `VISE::_SET_TEXT_LABEL` (restored via `VISE::_CLEAR_TEXT_LABEL` when Off).
- **Scoped strictly to protagonist cash**: Stash bags, vehicle trunks, and non-cash items retain their vanilla limits.
- **Open trainer & mod interop**: Works with `vise-menu.asi`, standalone hotkeys, VISE Event Bus, and an exported C11 API (`money_uncap_get_api_v1`).

---

## Installation

Back up your story save first and close the game before updating.

1. Build `money_uncap-0.6.0.zip` from the repository root using the [build instructions](#for-developers). Use the ZIP from `build/dist/`.
2. Import the ZIP through your runner or extract it once into its `packages/` folder so `packages/money_uncap/vise.mod.json` exists.
3. Launch the game and toggle it on via either:
   - **VISE Mod Menu**: Open the menu (`Insert` or `F4`) → **Extensions → Money Uncap** → turn **Remove Money Cap** **On**. Confirm **Status** shows `Uncapped ($250,000,000/slot)`.
   - **Standalone (no `vise-menu.asi`)**: Set `"remove_money_cap": true` or `"toggle_hotkey": "F10"` in `money_uncap.json`.
4. Open BuckMe on the phone — the card should show **`No Limit`** with no `Max Balance Reached` banner and the Offshore Invest card still at `Goal $2M`.

---

## Settings

**Before disabling or removing Money Uncap**, back up your story save. Protect Saved Balances works during loading while the plugin is active. Normal gameplay limits return when you turn off uncapping.

Live user settings are stored outside the package folder at `<runner_root>/config/money_uncap/money_uncap.json` (and mirrored to `%LOCALAPPDATA%\GtaVIMods\money_uncap\money_uncap.json`), with automatic one-time migration from legacy `mods/money_uncap/money_uncap.json`.

```json
{
  "config_version": 1,
  "remove_money_cap": false,
  "protect_saved_balances": true,
  "uncap_ceiling": 2000000000,
  "toggle_hotkey": "None",
  "buckme_limit_text": "No Limit",
  "hook_target": {
    "build": "1.0.2.1",
    "coff_timestamp": "0x6AF783D4",
    "cap_query_rva": "0x2EB6BB0",
    "expected_bytes_hex": "41 57 41 56 56 57 55 53 48 83 EC 68"
  }
}
```

| Key | Default | Description |
| :--- | :--- | :--- |
| `config_version` | `1` | Schema version for forward-compatible config upgrades |
| `remove_money_cap` | `false` | Enables or disables protagonist currency uncapping (persisted automatically when toggled in-game) |
| `protect_saved_balances` | `true` | Keeps story save loaders from clamping existing saved balances > `$2M` even when `remove_money_cap` is `false` (gameplay/BuckMe still enforce vanilla caps while Off) |
| `uncap_ceiling` | `2000000000` | Clamped to `[1,000,000, 2,000,000,000]`; divided by 8 for per-slot cap (`$250M/slot` at default) |
| `toggle_hotkey` | `"None"` | Optional standalone hotkey (`F1`..`F12`, `Insert`, `Home`, `End`, `PageUp`, `PageDown`, or `None`) |
| `buckme_limit_text` | `"No Limit"` | Text shown on BuckMe's limit pill while uncapped (`"No Limit"`, `""` to blank it, or `"Vanilla"` to keep numeric display) |
| `hook_target` | `1.0.2.1` | Build, COFF timestamp, RVA, and 12-byte prologue guard; hooks stay in standby if a different game build is detected |

---

## Examples & Mod Interop

### VISE Event Bus (Luau & C++ mods)

```lua
-- Toggle or set Money Uncap from any Luau script
vise.events.emit("money_uncap:set", '{"uncapped":true}')
vise.events.emit("money_uncap:toggle", "")
vise.events.emit("money_uncap:query", "")

-- Listen for state changes (also emitted as "vise.economy.money_cap_changed")
vise.events.subscribe("money_uncap:changed", function(payload)
    -- {"uncapped":true,"ceiling":2000000000,"active":true,"mode":2}
end)
```

### Third-Party C/C++ Trainers (`include/money_uncap/api.h`)

The ZIP ships `include/money_uncap/api.h`. Bind dynamically with zero hard dependency:

```c
HMODULE mod = GetModuleHandleW(L"money_uncap.asi");
if (mod) {
    auto get_api = (money_uncap_get_api_v1_fn)GetProcAddress(mod, "money_uncap_get_api_v1");
    const money_uncap_api_v1* api = get_api ? get_api() : NULL;
    if (api && api->abi_major == MONEY_UNCAP_API_MAJOR) {
        api->set_uncapped(1);
    }
}
```

---

## Troubleshooting

- **Verify hooks loaded**: Check `vise.log` for `[MoneyUncap] 1.0.2.1 backend active: GetItemMaxQty=ok, CalcContainerSlotRoom=ok, DbGetItemMaxCount=ok`.
- **Dump live diagnostics**: Click **Extensions → Money Uncap → Dump 1.0.2.1 Cap Diagnostics** (or emit `money_uncap:diag`) to write `money_uncap_diag.log` with live balances, `VISE::_BANK_ROOM()`, resolved DB1 slots, `CItemInfo::cap_arr`, `CAP_QUERY_TRACE`, and `BUCKME_TEXT_LABELS`.
- **Standby mode**: If your game build or COFF timestamp does not match `1.0.2.1` (`0x6AF783D4`), hooks are skipped safely instead of patching unknown code.

---

## For Developers

<details>
<summary><strong>Build from Source (Windows x64 MSVC + Ninja)</strong></summary>

Use CMake 3.24+, Ninja and Visual Studio 2022 or newer. Run these commands from the repository root in an x64 Visual Studio Developer PowerShell.

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=cl
cmake --build build --target money_uncap money_uncap_core_tests money_uncap_abi_smoke_tests
ctest --test-dir build -R money_uncap --output-on-failure
cmake --build build --target package_money_uncap
```

The ZIP is written to `build/dist/money_uncap-0.6.0.zip`.

</details>

---

## Licensing

Original code uses the [MIT License](https://github.com/bubb4rd/gta-vi-mods/blob/main/LICENSE). The [VISE SDK license](https://github.com/bubb4rd/gta-vi-mods/blob/main/third_party/vise/LICENSE) also applies to the bundled SDK headers. The ZIP includes both notices as `LICENSE` and `LICENSE-VISE`.

This unofficial project is unaffiliated with Rockstar Games, Take-Two Interactive or the VISE team.

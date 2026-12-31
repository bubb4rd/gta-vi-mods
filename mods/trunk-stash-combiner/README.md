<div align="center">

# Trunk Stash Combiner

**Two slots full. Still room for loot.**

Stand by the trunk with a bag in hand. Preview what fits, top up the stowed bags by category and carry away the leftovers.

`v1.2.0` • `GTA VI 1.0.2.1` • `VISE 0.7.1+` • Offline story mode on Windows x64

[All Mods](https://github.com/bubb4rd/gta-vi-mods#pick-your-mod) • [Compatibility](#compatibility) • [Features](#features) • [Installation](#installation) • [Settings](#settings) • [Troubleshooting](#troubleshooting) • [For Developers](#for-developers)

</div>

---

## Compatibility

| Requirement | Supported |
| :--- | :--- |
| **Game Build** | `1.0.2.1` (`game_scarlett_master.exe`, COFF `0x6AF783D4`) |
| **VISE** | `0.7.1+` (native plugin + Luau script bridge) |
| **Optional Integrations** | XInput controllers on Windows (built-in, no extra setup), VISE menu settings & HUD toasts |
| **Save Safety** | Includes **Dry-Run Preview Mode** (`dry_run = true`) to inspect plans without mutating inventory; stops immediately on a failed transfer and leaves leftovers in their original bag |

---

## Features

- **Top up a full trunk (`2/2 bags`)**: Stand near the trunk while carrying a stash bag, press **F9** (**LB + D-Pad Up**) to preview, and press **F8** (**LB + D-Pad Down**) to pack matching items into unused room in stowed bags. Leftovers stay in the carried bag; the carried bag is never discarded or counted as a trunk slot.
- **Top Up by Category (on by default)**: Gives each loot category its own weight budget per stash bag (for example, 52 marked bills fill the bills budget while the same bag can still accept jewelry up to the jewelry budget). Turn off to restore vanilla shared-bag budgets and trunk-only behavior.
- **Automatic stow consolidation**: Waits briefly after stowing a bag (`settle_delay_ms`) and repacks stowed trunk bags automatically (never pulls from a carried bag automatically).
- **Configurable hotkeys, controller chords & ultrawide HUD**: Rebind Combine/Inspect keys or XInput chords and pick dock anchors (`right_mid`, `top_right`, `bottom_right`, `top_left`, `bottom_left`) plus `16:9`, `21:9`, and `32:9` HUD presets in the VISE menu.

---

## Installation

Back up your save first and close the game before updating.

1. Build `trunk_bag_combiner-1.2.0.zip` from the repository root using the [build instructions](#for-developers). Use the ZIP from `build/dist/`.
2. Import the ZIP through your runner or extract it once into its `packages/` folder so `packages/trunk_bag_combiner/vise.mod.json` exists. Remove any older standalone copy of the plugin or script to avoid duplicates.
3. Launch the game and open **Trunk Stash Combiner** in the VISE menu (optional: enable **Dry-Run Preview Mode** first to preview without modifying inventory).
4. Park a vehicle with stash bags in the trunk, stand near the rear, and press **F9** (**LB + D-Pad Up**) to inspect or **F8** (**LB + D-Pad Down**) to combine.

### What to Expect In-Game

- The first scan when loading or approaching a trunk is read-only; walking away cancels pending work.
- **Repack** means items moved without freeing a bag slot. **Check Slots** means removal of an emptied bag is still settling in pending inventory transactions — verify the trunk before counting on that slot.
- Unidentified categories, locked loot, and loose player inventory are skipped; cash-only objects only transfer to compatible cash-only bags.

---

## Settings

Live user settings are stored outside the package folder at `<runner_root>/config/trunk_bag_combiner/trunk_bag_combiner.ini` (and mirrored to `%LOCALAPPDATA%\GtaVIMods\trunk_bag_combiner\`) so updates/reinstalls never wipe your hotkeys or `[hashes]` overrides; legacy `trunk_bag_combiner.ini` files migrate automatically on first launch.

| Key | Default | Description |
| :--- | :--- | :--- |
| `auto_combine` | `true` | Automatically consolidate stowed trunk bags after stowing |
| `remove_empty_bags` | `true` | Remove donor bags drained to 0 to free trunk bag slots |
| `dry_run` | `false` | Preview merge plans in HUD/log without mutating inventory |
| `notify_hud` | `true` | Show HUD toast notifications after combining |
| `auto_detect_bags` | `true` | Dynamically detect trunk bags and carried stash (`false` restricts strictly to `[hashes]`) |
| `category_top_up` | `true` | Separate per-category budgets and manual top-ups from a carried bag |
| `stash_bag_capacity_points` | `100000` | Weight budget per category (or per bag in shared mode; 98,800 counts as full) |
| `merge_across_bag_variants` | `true` | Allow merging across different bag `item_hash` variants |
| `enable_commit_hook` | `false` | Optional opt-in hook on `1.0.2.1` `CInventoryTransaction::Commit` (`0x00DAABA0`) |
| `verbose_log` | `false` | Log no-op combine passes to `vise.log` |
| `settle_delay_ms` | `550` | Delay after stow before auto-combining (`150..5000` ms) |
| `max_vehicle_distance_m` | `7.5` | Max search radius to locate the trunk vehicle (`2.0..25.0` m) |
| `vanilla_loot_cash_bag_max` | `60000` | Vanilla max cash per `GlobalECS_G22` loot-cash bag (clamped `<= 280000`) |
| `combine_hotkey_vk` | `0x77` (`F8`) | Combine key name or Win32 VK hex (`None` / `0` disables) |
| `inspect_hotkey_vk` | `0x78` (`F9`) | Inspect key name or Win32 VK hex (`None` / `0` disables) |
| `gamepad_enabled` | `true` | Enable XInput controller chord triggers |
| `gamepad_combine_buttons` | `LB+DPAD_DOWN` | Controller chord for manual combine (`None` disables) |
| `gamepad_inspect_buttons` | `LB+DPAD_UP` | Controller chord for inspect (`None` disables) |
| `hud_anchor` | `right_mid` | Toast dock: `right_mid`, `top_right`, `bottom_right`, `top_left`, `bottom_left` |
| `hud_inset_x_pct` / `hud_inset_y_pct` | `0` / `0` | Horizontal (`0..30%`) and vertical (`0..25%`) HUD insets for ultrawide displays |

---

## Examples: Custom Bag Hashes & Category Labels

If a robbery bag variant is not auto-detected or you want friendly names for additional categories, press **F9** near the trunk, read the 32-bit JOAAT hashes logged in `vise.log`, add them to `trunk_bag_combiner.ini`, and click **Reload INI** in the VISE menu:

```ini
[hashes]
bag_item_hashes = 0x1234ABCD
bag_slot_hashes = 0x5678EF01

[categories]
0xCF6CFB06 = Jewelry
0xF7F74450 = Narcotics
```

---

## Troubleshooting

- Press **F9** (or **LB + D-Pad Up**) near a trunk to list detected categories, fill percentages, remaining weight points, locked reasons, and exact JOAAT / MM3-64 hashes in `vise.log`.
- Enable `dry_run = true` and `verbose_log = true` when testing new `[hashes]` overrides.

---

## For Developers

<details>
<summary><strong>Build from Source (Windows x64 MSVC + Ninja)</strong></summary>

Use CMake 3.24+, Ninja and Visual Studio 2022 or newer. Run these commands from the repository root in an x64 Visual Studio Developer PowerShell.

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=cl
cmake --build build --target trunk_bag_combiner combiner_core_tests inventory_transfer_tests plugin_abi_smoke_tests
ctest --test-dir build -R "combiner|inventory_transfer|plugin_abi_smoke" --output-on-failure
cmake --build build --target package_trunk_bag_combiner
```

The ZIP is written to `build/dist/trunk_bag_combiner-1.2.0.zip`. Companion Luau tests live in `package/tests/` and run separately with VISE's Luau test runner.

</details>

---

## Licensing

Original code uses the [MIT License](https://github.com/bubb4rd/gta-vi-mods/blob/main/LICENSE). The [VISE SDK license](https://github.com/bubb4rd/gta-vi-mods/blob/main/third_party/vise/LICENSE) also applies to the bundled SDK headers. The ZIP includes both notices as `LICENSE` and `LICENSE-VISE`.

This unofficial project is unaffiliated with Rockstar Games, Take-Two Interactive or the VISE team.

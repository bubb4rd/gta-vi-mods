<div align="center">

# GTA VI Mods

**Pack the trunk. Bank the take. Silence the phone.**

Two bags in the trunk and a third in your hands? Top up the bags you’ve already stowed, raise your BuckMe limit, or give yourself a quiet drive home. Pick any of these three independent mods for offline Grand Theft Auto VI.

[![GTA VI](https://img.shields.io/badge/GTA%20VI-1.0.2.1-45EBB0?style=flat-square&labelColor=0D1117)](#compatibility)
[![Loader](https://img.shields.io/badge/Loader-VISE-45EBB0?style=flat-square&labelColor=0D1117)](https://github.com/letilav0/VISE)
[![Mode](https://img.shields.io/badge/Mode-Offline%20Story-1F2937?style=flat-square&labelColor=0D1117)](#compatibility)
[![License](https://img.shields.io/badge/License-MIT-1F2937?style=flat-square&labelColor=0D1117)](LICENSE)

[Mods](#pick-your-mod) • [Compatibility](#compatibility) • [Installation](#installation) • [Controls](#controls) • [Settings](#settings-and-save-data) • [For Developers](#for-developers) • [Contributing](CONTRIBUTING.md)

</div>

---

## Pick Your Mod

<table>
  <tr>
    <td width="33%" align="center" valign="top">
      <strong><a href="mods/trunk-stash-combiner/README.md">Trunk Stash Combiner</a></strong><br />
      <code>2/2 bags</code><br /><br />
      Both slots full? Check which bags still have room for jewelry or bills. Move what fits and keep the rest in your hands.
    </td>
    <td width="33%" align="center" valign="top">
      <strong><a href="mods/money-uncap/README.md">Money Uncap</a></strong><br />
      <code>No Limit</code><br /><br />
      Raise your Bank, Wallet and Stash cash limits. Four unlocked bank tiers can hold $1 billion. Offshore Invest keeps its $2 million goal.
    </td>
    <td width="33%" align="center" valign="top">
      <strong><a href="mods/phone-dnd/README.md">Phone Do Not Disturb</a></strong><br />
      <code>Do Not Disturb</code><br /><br />
      Tap the crescent moon to quiet calls, texts and social alerts. Catch up on messages and missed calls when you park.
    </td>
  </tr>
</table>

---

## Compatibility

All three target **GTA VI `1.0.2.1`** in offline story mode on Windows x64. Check for `game_scarlett_master.exe` with COFF timestamp `0x6AF783D4`. Other builds are unverified.

| Mod guide | Version | Minimum VISE | ZIP in `build/dist/` |
| --- | --- | --- | --- |
| [Trunk Stash Combiner](mods/trunk-stash-combiner/README.md) | `1.2.0` | `0.7.1` with Luau | `trunk_bag_combiner-1.2.0.zip` |
| [Money Uncap](mods/money-uncap/README.md) | `0.6.0` | `0.7.1` with hooks | `money_uncap-0.6.0.zip` |
| [Phone Do Not Disturb](mods/phone-dnd/README.md) | `0.2.2` | `1.2.1` with game UI | `phone_dnd-0.2.2.zip` |

Money Uncap can run alongside Hoodwink. Each mod here builds and runs independently of Hoodwink.

---

## Installation

1. **Back up your save.** Close the game and copy your story save and settings somewhere safe.
2. **Enable [VISE](https://github.com/letilav0/VISE)** in your runner. Check the minimum version above for each mod you want.
3. **[Build the ZIPs](#for-developers)** and pick a file from `build/dist/`. The repository source archive won’t load as a mod.
4. **Import that ZIP** through your runner or extract it once into `packages/`. Keep one copy of each plugin. Check for an extra folder if the mod doesn’t load.

For Phone Do Not Disturb, these two files should sit under the same package folder.

```text
packages/phone_dnd/
├── vise.mod.json
└── plugins/
    └── phone_dnd.asi
```

---

## Controls

| Mod | Try it in story mode | What to look for |
| --- | --- | --- |
| **Trunk Stash Combiner** | Stand at the trunk. Inspect with `F9` or `LB + D-Pad Up`. Combine with `F8` or `LB + D-Pad Down`. | Use **Dry-Run Preview Mode** to check transfers before changing inventory. |
| **Money Uncap** | With `vise-menu.asi`, open **Extensions → Money Uncap → Remove Money Cap**. Without it, use the [configuration file](mods/money-uncap/README.md#settings). | The BuckMe card reads **No Limit**. Uncapping starts off. |
| **Phone Do Not Disturb** | Tap the moon on your phone or open **Pause → Settings → Do Not Disturb**. | The icon lights up. Choose what to mute under **Pause → VISE Plugins → Do Not Disturb**. |

---

## Settings and Save Data

**Before disabling or removing Money Uncap**, back up any save with a balance above the game’s limits. [Protect Saved Balances](mods/money-uncap/README.md#settings) defaults to on and works during save loading while the plugin is active. Turning off uncapping restores normal gameplay limits.

- **Live settings** go under `<runner_root>/config/<mod_id>/`. Use the package folder name for `<mod_id>`. Trunk uses an INI file and the other two use JSON.
- **Backup settings** in `%LOCALAPPDATA%\GtaVIMods\<mod_id>\` can restore a missing config. Keep a separate backup of your game saves.
- **Updates** ship defaults inside the package. The mods can migrate older settings from `mods/<mod_id>/`.

---

## For Developers

<details>
<summary><strong>Build, test and package all three mods (Windows x64)</strong></summary>

Use Visual Studio 2022 or newer with MSVC C++20, Ninja and CMake 3.24+. Run these commands from the repository root in an x64 Visual Studio Developer PowerShell. The [VISE SDK headers](third_party/vise/include/) are bundled. Offline tests run without game files.

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=cl
cmake --build build
ctest --test-dir build --output-on-failure
cmake --build build --target package_all
```

Find the ZIPs in `build/dist/`. Each [mod guide](#compatibility) includes commands to build and test just that mod.

</details>

<details>
<summary><strong>Add a mod</strong></summary>

1. Start with the [guide template](docs/MOD_README_TEMPLATE.md) and create `mods/<mod-slug>/`. Use the [shared settings store](common/include/gta6_mods/user_config_store.hpp) for persistent configuration.
2. Give the mod unique CMake targets, offline unit and ABI smoke tests, and a `package_<mod_id>` target that writes to `build/dist/`.
3. Register the directory and package target in [CMakeLists.txt](CMakeLists.txt). Update the [compatibility table](#compatibility) and [technical references](docs/references.md).
4. Keep game files, saves, logs and compiled binaries out of Git.

</details>

---

## Licensing

Original code uses the [MIT License](LICENSE). The bundled VISE SDK headers retain their [own MIT license](third_party/vise/LICENSE).

This unofficial project is unaffiliated with Rockstar Games, Take-Two Interactive or the VISE team.

# References

## VISE

- [VISE repository](https://github.com/letilav0/VISE) — plugin host, ABI, native bridge, and Luau integration.
- [VISE releases](https://github.com/letilav0/VISE/releases) — runner builds for offline single-player GTA VI (`1.0.2.1`).
- [Vendored headers](../third_party/vise/include/) — VISE SDK ABI 1.11 headers plus `vise_game_ui.hpp` from VISE `v1.2.1`. Keep the [VISE license](../third_party/vise/LICENSE) intact and record the upstream revision here when updating.

## Repository Conventions

- [Mod README & Layout Template](MOD_README_TEMPLATE.md) — shared directory layout, CMake packaging convention (`build/dist/` + `package_all`), and README structure used across all mods in this repository.

## Mod Technical Notes

### Trunk Stash Combiner (`mods/trunk-stash-combiner/`)
- [Planner](../mods/trunk-stash-combiner/src/combiner_core.cpp) — models per-category weight budgets, partial transfers, and conservation checks.
- [Inventory bindings](../mods/trunk-stash-combiner/src/scarlett_inventory.cpp) — bound to GTA VI `1.0.2.1` (`coff_timestamp = 0x6AF783D4`); re-verify native argument order, GUID layout, and prologues before targeting another build.
- [Transfer regression test](../mods/trunk-stash-combiner/tests/inventory_transfer_tests.cpp) — locks the native argument positions behind the `1.1.0` crash fix.

### Money Uncap (`mods/money-uncap/`)
- [Cap override engine](../mods/money-uncap/src/plugin.cpp) — hooks `GetItemMaxQty` (`0x02EB6BB0`), `CalcContainerSlotRoom` (`0x008F8140`), and `DbGetItemMaxCount` (`0x01729740`), dynamically resolves DB1 currency pathsets (`*0x0ABB75A0`), excludes `PATHSET_BANK_GOAL` (`0x54A4FBDB`), and uses `VISE::_SET_TEXT_LABEL` / `_CLEAR_TEXT_LABEL` on the BuckMe GXT2 block (`0x0AB44380`).
- [Core config & math](../mods/money-uncap/src/config.cpp) — computes 32-bit-sum-safe per-slot caps (`ceiling / 8`) to prevent BuckMe script 32-bit signed int overflow.

### Phone Do Not Disturb (`mods/phone-dnd/`)
- [Suppression hooks & native UI](../mods/phone-dnd/src/plugin.cpp) — binds the one-tap phone tile and Pause Menu Settings via `vise_game_ui.hpp`, and gates notification, prompt, feed, social/news, and phone soundbank hooks on build `1.0.2.1` (`0x6AF783D4`).

## Adding a Reference

Include the project link, relevant version or revision, and what it explains. If you vendor third-party code, preserve its license under `third_party/` and note the files it covers.

# Trunk Stash Combiner — Unofficial GTA VI (`1.0.2.1`) QoL Mod for VISE

A quality-of-life mod for offline single-player GTA VI with [VISE](https://github.com/letilav0/VISE).

### Top up a full trunk

When the vehicle shows **2/2 bags**, you can still fill unused room in the bags already there. Stand near the trunk with a stash bag and press **F9** to preview. **F8** packs what fits from the carried bag and consolidates the stowed bags. Leftovers stay in their original bag. The carried bag is never discarded or counted as a trunk slot. Automatic combining only repacks stowed bags.

**Top Up by Category** is on by default. Each game item category gets a separate weight budget per stash bag. For example, 52 marked bills fill the bills budget. A bag that also holds 18 pieces of 5,000-point jewelry can still take two more of those pieces. Variants in the same category share the budget. This is a custom capacity rule and can exceed the game's normal shared weight limit. The game can still reject a transfer.

Turn the option off to restore the shared bag budget and trunk-only behavior. F9 lists detected categories and the carried source in the VISE menu. Only a single identifiable equipped or attached stash is eligible. Unidentified categories, locked loot and loose player inventory are skipped. Cash-only objects transfer to compatible cash-only bags.

---

## Installation

Back up your save first. Install [VISE](https://github.com/letilav0/VISE/releases) and close the game before updating the mod.

1. Extract the release ZIP into your runner's `packages/` folder. Check for `packages/trunk_bag_combiner/vise.mod.json`.
2. Remove any duplicate standalone installation before launching. The package includes the native plugin, INI and companion Luau script.
3. Launch the game. Open **Trunk Stash Combiner** in the VISE menu and use **Dry-Run Preview Mode** to test without editing inventory.

## What to expect

- The first scan after loading or approaching a trunk is read-only. Auto-combine waits for a change to the same trunk. Walking away cancels pending work.
- **Repack** means items can move without freeing a slot. **Check Slots** means the mod could not confirm an empty bag was removed. Check the trunk before counting on that slot.
- A failed transfer stops the pass and skips cleanup. Earlier transfers may already have completed. Inspect again before retrying.

---

## Using the Live Trunk Inspector & Hash Overrides

Because VISE's public repository does not ship Rockstar's proprietary RPF item-database XMLs, **Trunk Stash Combiner** detects stowed stash bags dynamically by container structure and `ITEMDATABASE` slot metadata.

If a particular robbery bag variant isn't auto-detected on your build, or if you want to lock combining strictly to specific hashes:

1. Park your car with 2+ stash bags in the trunk and stand near the rear.
2. Press **`F9`** (or click **Inspect Trunk** in the VISE menu -> **Trunk Stash Combiner**).
3. Open `vise.log` to see the exact 32-bit JOAAT `item_hash` / `slot_hash` and 64-bit MM3-64 `model_hash` printed for each bag.
4. *(Optional)* Add those hashes under `[hashes]` in `trunk_bag_combiner.ini`:
   ```ini
   [hashes]
   bag_item_hashes = 0x1234ABCD
   bag_slot_hashes = 0x5678EF01
   ```
   You can also enable **Dry-Run Preview Mode** first to confirm the exact merge plan before live edits.

---

## Configuration (`trunk_bag_combiner.ini`)

| Key | Default | Description |
| :--- | :--- | :--- |
| `auto_combine` | `true` | Automatically consolidate bags shortly after stowing into a trunk |
| `remove_empty_bags` | `true` | Delete donor bags drained to 0 to free up vehicle trunk slots |
| `dry_run` | `false` | Simulate and show toast/log preview without mutating inventory |
| `notify_hud` | `true` | Show HUD toast notifications after combining |
| `auto_detect_bags` | `true` | Dynamically detect trunk bag containers & attached carriables |
| `category_top_up` | `true` | Separate category budgets and manual F8 top-ups from a carried bag |
| `stash_bag_capacity_points` | `100000` | Weight budget per category or per bag in shared mode. At this default, 98,800 points counts as full |
| `merge_across_bag_variants` | `true` | Allow merging between different bag `item_hash` variants |
| `enable_commit_hook` | `false` | Optional opt-in hook on `1.0.2.1` `CInventoryTransaction::Commit` (`0x00DAABA0`) via ABI 1.6 |
| `settle_delay_ms` | `550` | Wait time after stow before consolidating (`150..5000` ms) |
| `max_vehicle_distance_m` | `7.5` | Max radius around player to locate the trunk vehicle |
| `vanilla_loot_cash_bag_max` | `60000` | Vanilla max cash per bag for `GlobalECS_G22` loot-cash objects (clamped `<= 280000` to stay below the ~$300k fence cap) |

---

## Development

From the repository root, build and run CTest using the root README. The packaging target reads the version from `package/vise.mod.json`. The Luau tests live under `package/tests/` and run separately with VISE's mod test runner.

The native tests exercise the planner, inventory call layout and a simulated VISE host. Live game behavior still needs a separate test.

## Credits

Built with [VISE](https://github.com/letilav0/VISE) by letilav0. Both the mod and VISE are MIT licensed. The release includes both notices.

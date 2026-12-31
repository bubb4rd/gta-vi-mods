#pragma once

#include "trunk_combiner/combiner_core.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace trunk_combiner {

struct Config {
    bool auto_combine = true;
    bool remove_empty_bags = true;
    bool dry_run = false;
    bool notify_hud = true;
    bool auto_detect_bags = true;
    bool merge_across_bag_variants = true;
    bool category_top_up = true;
    bool enable_commit_hook = false;
    bool verbose_log = false;

    // Delay after a stow/commit event before consolidating so the game finishes
    // its animation and async inventory transaction cleanly.
    uint32_t settle_delay_ms = 550u;

    // Minimum interval between passive trunk scans when idle.
    uint32_t poll_interval_ms = 250u;

    // Cooldown after executing a combine on the same vehicle.
    uint32_t combine_cooldown_ms = 1200u;

    // Maximum search radius (meters) from player ped to locate a nearby vehicle trunk.
    float max_vehicle_distance_m = 7.5f;

    // Exact GTA VI 1.0.2.1 vanilla stash bag capacity in weight points
    // (prog_08D17348 static[0x0F18] = 100000; snaps to 100% full at 98800 when vanilla).
    int64_t stash_bag_capacity_points = kVanillaStashBagMaxWeight;

    // Vanilla fallback ceiling when a bag uses GlobalECS_G22 leftover loot cash
    // rather than nested CInventory item stacks ($60,000 matches vanilla vault bag max;
    // capped below the community-observed ~$300k fence instability ceiling).
    int64_t vanilla_loot_cash_bag_max = 60000;

    // Win32 virtual-key codes for optional C++ keyboard fallback (0 disables).
    // Default: F8 (0x77) combine now, F9 (0x78) inspect trunk.
    uint32_t combine_hotkey_vk = 0x77u;
    uint32_t inspect_hotkey_vk = 0x78u;

    // Optional explicit 32-bit JOAAT / 64-bit MM3-64 overrides from INI.
    // Leave empty to rely on dynamic container & ItemDatabase auto-detection.
    std::vector<uint32_t> bag_item_hashes;
    std::vector<uint32_t> bag_slot_hashes;
    std::vector<uint64_t> bag_model_hashes;
    std::vector<uint32_t> excluded_item_hashes;
    std::vector<uint32_t> excluded_slot_hashes;
};

// Parses INI text into `out`, clamping numeric values to safe ranges.
void parse_config_ini(std::string_view text, Config& out);

// Serializes `cfg` to human-readable INI text.
[[nodiscard]] std::string serialize_config_ini(const Config& cfg);

// Loads INI from `path` if it exists; returns false if the file could not be read.
bool load_config_file(const std::string& path, Config& out);

// Writes `cfg` to `path`; returns true on success.
bool save_config_file(const std::string& path, const Config& cfg);

} // namespace trunk_combiner

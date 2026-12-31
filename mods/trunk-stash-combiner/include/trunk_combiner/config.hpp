#pragma once

#include "trunk_combiner/combiner_core.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace trunk_combiner {

// Standard XInput wButtons bitmask values for portable gamepad chord configuration.
inline constexpr uint16_t kGamepadDpadUp    = 0x0001u;
inline constexpr uint16_t kGamepadDpadDown  = 0x0002u;
inline constexpr uint16_t kGamepadDpadLeft  = 0x0004u;
inline constexpr uint16_t kGamepadDpadRight = 0x0008u;
inline constexpr uint16_t kGamepadStart     = 0x0010u;
inline constexpr uint16_t kGamepadBack      = 0x0020u;
inline constexpr uint16_t kGamepadL3        = 0x0040u;
inline constexpr uint16_t kGamepadR3        = 0x0080u;
inline constexpr uint16_t kGamepadLB        = 0x0100u;
inline constexpr uint16_t kGamepadRB        = 0x0200u;
inline constexpr uint16_t kGamepadA         = 0x1000u;
inline constexpr uint16_t kGamepadB         = 0x2000u;
inline constexpr uint16_t kGamepadX         = 0x4000u;
inline constexpr uint16_t kGamepadY         = 0x8000u;

inline constexpr uint16_t kDefaultGamepadCombineMask = kGamepadLB | kGamepadDpadDown;
inline constexpr uint16_t kDefaultGamepadInspectMask = kGamepadLB | kGamepadDpadUp;

enum class HudAnchor : uint8_t {
    RightMid    = 0, // Classic GTA VI right-middle dock
    TopRight    = 1,
    BottomRight = 2,
    TopLeft     = 3,
    BottomLeft  = 4,
};

inline constexpr uint8_t kHudAnchorMax = static_cast<uint8_t>(HudAnchor::BottomLeft);

enum class GamepadAction : uint8_t {
    None    = 0,
    Combine = 1,
    Inspect = 2,
};

// Edge-triggered chord detector so holding LB and tapping DPAD_DOWN / DPAD_UP
// fires exactly once per press without repeating.
class GamepadChordDetector {
public:
    [[nodiscard]] GamepadAction update(uint16_t buttons,
                                       uint16_t combine_mask,
                                       uint16_t inspect_mask) noexcept;
    void reset() noexcept { prev_buttons_ = 0u; }

private:
    uint16_t prev_buttons_ = 0u;
};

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

    // Win32 virtual-key codes synced between C++ plugin and Luau UI (0 disables).
    // Default: F8 (0x77) combine now, F9 (0x78) inspect trunk.
    uint32_t combine_hotkey_vk = 0x77u;
    uint32_t inspect_hotkey_vk = 0x78u;

    // Optional XInput gamepad chord triggers (0 disables an action).
    bool gamepad_enabled = true;
    uint16_t gamepad_combine_mask = kDefaultGamepadCombineMask;
    uint16_t gamepad_inspect_mask = kDefaultGamepadInspectMask;

    // Friendly HUD positioning (supports 16:9, 21:9, and 32:9 ultrawide layouts).
    uint8_t hud_anchor = static_cast<uint8_t>(HudAnchor::RightMid);
    float hud_inset_x_pct = 0.0f; // 0.0 .. 30.0%
    float hud_inset_y_pct = 0.0f; // 0.0 .. 25.0%

    // Optional explicit 32-bit JOAAT / 64-bit MM3-64 overrides from INI.
    // Leave empty to rely on dynamic container & ItemDatabase auto-detection.
    std::vector<uint32_t> bag_item_hashes;
    std::vector<uint32_t> bag_slot_hashes;
    std::vector<uint64_t> bag_model_hashes;
    std::vector<uint32_t> excluded_item_hashes;
    std::vector<uint32_t> excluded_slot_hashes;

    // Optional custom category hash -> display name overrides under [categories].
    std::map<uint32_t, std::string> category_labels;
};

// Hotkey / gamepad / HUD / category formatting and parsing helpers.
[[nodiscard]] std::string vk_to_key_name(uint32_t vk);
[[nodiscard]] bool key_name_to_vk(std::string_view name, uint32_t& out_vk) noexcept;

[[nodiscard]] std::string format_gamepad_chord(uint16_t mask);
[[nodiscard]] std::string format_gamepad_chord_short(uint16_t mask);
[[nodiscard]] bool parse_gamepad_chord(std::string_view text, uint16_t& out_mask) noexcept;

[[nodiscard]] const char* hud_anchor_name(uint8_t anchor) noexcept;
[[nodiscard]] bool parse_hud_anchor(std::string_view text, uint8_t& out_anchor) noexcept;

[[nodiscard]] std::string resolve_category_label(uint32_t category_hash,
                                                 uint32_t size_tag_hash,
                                                 const Config& cfg);

// Parses INI text into `out`, clamping numeric values to safe ranges.
void parse_config_ini(std::string_view text, Config& out);

// Serializes `cfg` to human-readable INI text.
[[nodiscard]] std::string serialize_config_ini(const Config& cfg);

// Loads INI from `path` if it exists; returns false if the file could not be read.
bool load_config_file(const std::string& path, Config& out);

// Atomically writes `cfg` to `path`; returns true on success.
bool save_config_file(const std::string& path, const Config& cfg);

} // namespace trunk_combiner

#pragma once

#include "trunk_combiner/combiner_core.hpp"
#include "trunk_combiner/config.hpp"
#include "trunk_combiner/scarlett_inventory.hpp"

#include <vise.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace trunk_combiner {

struct VehicleTrunkSnapshot {
    bool vehicle_valid = false;
    vise::NativeHandle vehicle{};
    uint64_t vehicle_model_hash64 = 0u;
    float distance_to_player = 0.0f;
    float boot_door_angle = 0.0f;
    bool can_have_inventory = false;
    int32_t vehicle_inv_id = -1;

    uint32_t root_containers_found = 0u;
    uint32_t attached_objects_found = 0u;
    uint64_t fingerprint = 0u;

    std::vector<TrunkBag> bags;
    std::vector<RawInventoryNode> raw_vehicle_tree;
    std::vector<std::string> diagnostic_lines;
};

struct ExecutionReport {
    bool ok = false;
    bool dry_run = false;
    bool automatic = false;
    bool has_carried = false;
    int32_t vehicle_inv_id = -1;
    uint32_t bags_before = 0u;
    uint32_t bags_after = 0u;
    uint32_t bags_freed = 0u;
    uint32_t removals_unconfirmed = 0u;
    uint32_t transfers_applied = 0u;
    uint32_t transfers_failed = 0u;
    int64_t units_moved = 0;
    int64_t carried_units_moved = 0;
    int64_t cash_moved = 0;
    int64_t carried_cash_moved = 0;
    std::vector<BagRemovalOp> pending_removals;
    std::string summary;
};

// Returns true only when the game is in active gameplay (not on a loading screen,
// cutscene, or character switch) and the local player ped exists.
[[nodiscard]] bool is_gameplay_ready(vise::Host host) noexcept;

// Returns true when the local player ped is currently seated in any vehicle.
[[nodiscard]] bool is_player_in_any_vehicle(vise::Host host) noexcept;

// Finds the most relevant trunk vehicle near the player using pure 1.0.2.1 game
// script natives (never touches raw entity pools or EntityToGuid).
[[nodiscard]] vise::NativeHandle find_player_trunk_vehicle(vise::Host host,
                                                           const Config& cfg,
                                                           float* out_distance = nullptr) noexcept;

// Scans both the vehicle's own CInventory container hierarchy (using binary-verified
// 1.0.2.1 CInventory tree traversal when available) AND attached/stowed carriable
// CObject entities (0xA3xxxxxx object inventories or GlobalECS_G22 loot cash).
[[nodiscard]] VehicleTrunkSnapshot scan_vehicle_trunk(vise::Host host,
                                                      ScarlettInventoryEngine& engine,
                                                      vise::NativeHandle vehicle,
                                                      const Config& cfg,
                                                      bool collect_diagnostics = false,
                                                      bool include_carried = false);

// Applies a verified MergePlan using the 1.0.2.1 engine transaction pipeline, direct
// CInventoryItem::SetQuantity fallback, or native transfer fallback, stopping on the first failed transfer.
[[nodiscard]] ExecutionReport execute_merge_plan(vise::Host host,
                                                 ScarlettInventoryEngine& engine,
                                                 const VehicleTrunkSnapshot& snap,
                                                 const MergePlan& plan,
                                                 const Config& cfg);

// Re-checks and removes any emptied inventory bags whose transfer transaction had
// not yet settled on the initial combine tick. Removes completed entries from `pending`.
void confirm_or_retry_removals(vise::Host host,
                               ScarlettInventoryEngine& engine,
                               std::vector<BagRemovalOp>& pending,
                               uint32_t& out_newly_freed) noexcept;

// Formats a multi-line diagnostic tree dump suitable for vise.log.
[[nodiscard]] std::string format_inspect_report(const VehicleTrunkSnapshot& snap,
                                                const MergePlan& preview,
                                                const Config& cfg = {});

} // namespace trunk_combiner

#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace trunk_combiner {

inline constexpr int64_t kUnlimitedCap = -1;

// Binary-verified GTA VI 1.0.2.1 vanilla stash bag capacity constants
// (prog_08D17348 static[0x0F18/0x0F1C/0x0F20], functions 0x0E4D49 & 0x63C47A):
inline constexpr int64_t  kVanillaStashBagMaxWeight      = 100000;
inline constexpr int64_t  kVanillaStashBagSnapFullWeight = 98800; // 52 * 1900 snaps to 100% full
inline constexpr int64_t  kVanillaStashBagNearFullWeight = 87500; // 87.5% near-full audio cue
inline constexpr uint32_t kItemPropertyTagTypeHash       = 0x42D03BDEu;

// Returns GTA VI 1.0.2.1's exact per-unit stash bag weight for a TAG_ITEM_PROPERTY
// (0x42D03BDE) size tag hash (prog_08D17348 0x0E4D49..0x0E4F7D), or 0 if untagged.
[[nodiscard]] int64_t vanilla_stash_weight_for_size_tag(uint32_t tag_hash) noexcept;

struct Guid16 {
    std::array<uint8_t, 16> bytes{};

    [[nodiscard]] bool is_zero() const noexcept
    {
        for (uint8_t b : bytes) {
            if (b != 0u)
                return false;
        }
        return true;
    }

    [[nodiscard]] bool operator==(const Guid16&) const noexcept = default;
    [[nodiscard]] bool operator<(const Guid16& other) const noexcept
    {
        return bytes < other.bytes;
    }
};

// Converts between raw CInventoryItem+0x20 GUID bytes and GTA VI 1.0.2.1 script native
// Guid* layout (verified in 0x010FF7B0 -> 0x005F0FF0: swaps 32-bit halves of each QWORD).
// Self-inverse (calling twice restores the original bytes).
[[nodiscard]] Guid16 swap_script_guid_halves(const Guid16& guid) noexcept;

enum class BagStorageKind : uint8_t {
    VehicleInventoryContainer = 0, // Container CInventoryItem inside vehicle's CInventory
    AttachedObjectInventory   = 1, // Attached CObject carriable owning an 0xA3xxxxxx CInventory
    AttachedObjectLootCash    = 2, // Attached CObject carriable storing cash in GlobalECS_G22+0x1F0
};

[[nodiscard]] const char* storage_kind_name(BagStorageKind kind) noexcept;

struct LootStack {
    Guid16 guid{};
    uint32_t item_hash = 0u;
    uint32_t slot_hash = 0u;
    int64_t quantity = 0;
    // Vanilla maximum stack count in `slot_hash` from CItemInfo+0x40 / ITEMDATABASE:
    //   > 0  : exact vanilla per-stack limit (1 = non-stackable, >= 2 = stackable)
    //   -1   : kUnlimitedCap (vanilla unlimited per-stack; bounded by bag max_total_units)
    //   0    : unknown cap (planner will never overstack an unknown-cap item).
    int64_t max_quantity = 0;
    // Matched TAG_ITEM_PROPERTY (0x42D03BDE) size tag hash from CItemInfo+0x30 (0 if none).
    uint32_t size_tag_hash = 0u;
    // Volume/weight points per unit when the parent bag enforces a total weight budget
    // (0 for untagged items in a vanilla weighted stash bag).
    int64_t unit_weight = 1;
    bool locked_or_equipped = false;
    uint32_t category_hash = 0u; // ItemDatabase category, independent of slot and size tag.
};

struct TrunkBag {
    uint32_t bag_index = 0u;
    BagStorageKind storage_kind = BagStorageKind::VehicleInventoryContainer;

    // Inventory owning this bag's child items (vehicle inv_id or object inv_id).
    int32_t content_inv_id = -1;
    // Inventory owning the bag container record itself (vehicle inv_id for container bags).
    int32_t owner_inv_id = -1;

    Guid16 bag_guid{};
    Guid16 parent_guid{};

    // Optional physical entity handle (lo, hi) when backed by an attached CObject.
    uint64_t entity_lo = 0u;
    uint64_t entity_hi = 0u;

    uint32_t bag_item_hash = 0u;
    uint32_t bag_slot_hash = 0u;
    uint64_t model_hash64 = 0u;

    // Max distinct child slots reported by CItemInfo SlotDef+0x04 / ITEMDATABASE
    // (0 = unlimited distinct stacks; per-item stack or total-units limits still apply).
    uint32_t max_distinct_slots = 0u;
    // Bag-slot total unit/weight budget:
    //   > 0 : exact vanilla sum(child.quantity * unit_weight) ceiling (100000 for stash bags)
    //   -1  : kUnlimitedCap (vanilla unlimited total units)
    //   0   : no bag-wide unit budget configured/known.
    int64_t max_total_units = 0;
    // Vanilla snap-to-full threshold (98800 for vanilla 100000 stash bags; 0 disables snap).
    // Matches prog_08D17348 0x63C47A: weighted total >= snap_full_units reports 100% full.
    int64_t snap_full_units = 0;

    // Stash categories share a budget across item variants within each category.
    bool per_category = false;
    bool carried = false; // Source only. Never counts as a trunk slot or a removal.

    // Used when storage_kind == AttachedObjectLootCash.
    int64_t loot_cash = 0;
    int64_t max_loot_cash = 0;

    bool locked_or_equipped = false;
    std::string lock_reason;
    std::vector<LootStack> items;

    [[nodiscard]] int64_t total_quantity() const noexcept;
    [[nodiscard]] int64_t total_weighted_units() const noexcept;
    [[nodiscard]] int64_t category_weight(uint32_t category) const noexcept;
    [[nodiscard]] int64_t remaining_category_weight(uint32_t category) const noexcept;
    [[nodiscard]] bool is_category_full(uint32_t category) const noexcept;
    [[nodiscard]] int64_t effective_weighted_units() const noexcept;
    [[nodiscard]] double fill_ratio() const noexcept;
    [[nodiscard]] bool is_empty() const noexcept;
    [[nodiscard]] bool is_full() const noexcept;
};

struct TransferOp {
    uint32_t src_bag_index = 0u;
    uint32_t dst_bag_index = 0u;

    int32_t src_inv_id = -1;
    int32_t dst_inv_id = -1;

    Guid16 src_item_guid{};
    Guid16 dst_item_guid{};   // Non-zero when topping off an existing stack (`!creates_new_stack`)
    Guid16 dst_parent_guid{}; // Bag root/container GUID inside `dst_inv_id`

    uint32_t item_hash = 0u;
    uint32_t slot_hash = 0u;

    int64_t move_quantity = 0;
    int64_t src_qty_before = 0;
    int64_t src_qty_after = 0;
    int64_t dst_qty_before = 0;
    int64_t dst_qty_after = 0;

    bool creates_new_stack = false;
};

struct CashTransferOp {
    uint32_t src_bag_index = 0u;
    uint32_t dst_bag_index = 0u;
    uint64_t src_entity_lo = 0u;
    uint64_t src_entity_hi = 0u;
    uint64_t dst_entity_lo = 0u;
    uint64_t dst_entity_hi = 0u;
    int64_t move_cash = 0;
    int64_t src_cash_after = 0;
    int64_t dst_cash_after = 0;
};

struct BagRemovalOp {
    uint32_t bag_index = 0u;
    BagStorageKind storage_kind = BagStorageKind::VehicleInventoryContainer;
    int32_t owner_inv_id = -1;
    uint32_t bag_item_hash = 0u;
    Guid16 bag_guid{};
    uint64_t entity_lo = 0u;
    uint64_t entity_hi = 0u;
};

struct ConsolidationOptions {
    bool remove_empty_bags = true;
    bool merge_across_bag_variants = false;
    // Hard safety cap against runaway transactions in a single tick.
    uint32_t max_transfers_per_pass = 32u;
};

struct MergePlan {
    bool valid = false;
    bool has_work = false;
    uint32_t bags_before = 0u;
    uint32_t bags_after = 0u;
    uint32_t bags_freed = 0u;
    int64_t total_units_moved = 0;
    int64_t carried_units_moved = 0;
    int64_t total_cash_moved = 0;
    int64_t carried_cash_moved = 0;
    std::string reason;

    std::vector<TransferOp> item_transfers;
    std::vector<CashTransferOp> cash_transfers;
    std::vector<BagRemovalOp> bags_to_remove;
    std::vector<TrunkBag> simulated_after;
};

// Computes a deterministic, strictly value-conserving consolidation plan that tops off
// fullest existing bags up to their vanilla slot/stack/cash limits and marks emptied
// donor bags for removal so trunk slots open up.
[[nodiscard]] MergePlan plan_trunk_consolidation(const std::vector<TrunkBag>& bags,
                                                 const ConsolidationOptions& opts = {});

// Independently verifies that `plan` conserves every item_hash quantity and loot cash
// dollar with zero loss, zero duplication, and zero violation of vanilla bag/stack caps.
[[nodiscard]] bool verify_merge_plan_conservation(const std::vector<TrunkBag>& before,
                                                  const MergePlan& plan,
                                                  std::string* out_error = nullptr);

// Stable 64-bit FNV-1a fingerprint of trunk bag states for change detection.
[[nodiscard]] uint64_t compute_trunk_fingerprint(const std::vector<TrunkBag>& bags) noexcept;

} // namespace trunk_combiner

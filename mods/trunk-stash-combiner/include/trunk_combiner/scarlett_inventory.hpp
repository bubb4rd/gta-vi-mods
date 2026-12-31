#pragma once

#include "trunk_combiner/combiner_core.hpp"

#include <vise.hpp>

#include <array>
#include <atomic>
#include <cstdint>
#include <string>

namespace trunk_combiner {

// Binary-verified GTA VI 1.0.2.1 (game_scarlett_master.exe) inventory record
// returned by INVENTORY::INVENTORY_GET_INVENTORY_ITEM (0x3B546F7668FF1710) and
// INVENTORY::_INVENTORY_GET_INVENTORY_ITEM_CHILD (0xD4C7C4BB3265B7A0).
struct alignas(16) InvItemRecord128 {
    std::array<uint8_t, 128> raw{};

    [[nodiscard]] Guid16 guid() const noexcept;
    [[nodiscard]] uint32_t item_hash() const noexcept;
    [[nodiscard]] Guid16 parent_guid() const noexcept;
    [[nodiscard]] uint32_t slot_hash() const noexcept;
    [[nodiscard]] uint8_t flags() const noexcept;
    [[nodiscard]] int64_t quantity() const noexcept;
    [[nodiscard]] uint32_t child_count() const noexcept;
    [[nodiscard]] bool is_equipped() const noexcept { return (flags() & 0x01u) != 0u; }
};

// Verified 1.0.2.1 RVAs & prologue bytes from letilav0/VISE:
//   core/src/cash.cpp, core/src/clothing_inventory.cpp,
//   core/src/native_items.cpp, docs/re-notes-wardrobe-sections.md
struct Scarlett1021Rvas {
    static constexpr uintptr_t kInventoryManager     = 0x0A922BD8u;
    static constexpr uintptr_t kInventoryById        = 0x00B44D50u;
    static constexpr uintptr_t kInventoryReady       = 0x00129270u;
    static constexpr uintptr_t kGuidFind             = 0x05416470u;
    static constexpr uintptr_t kItemSetQuantity      = 0x02EBB700u;
    static constexpr uintptr_t kNoTransactionId      = 0x0AB3CD80u;
    static constexpr uintptr_t kNoItemId             = 0x0ABB6900u;
    static constexpr uintptr_t kNewTransaction       = 0x02EC2410u;
    static constexpr uintptr_t kMakeChange           = 0x02EBA520u;
    static constexpr uintptr_t kAddChange            = 0x015A4F20u;
    static constexpr uintptr_t kFreeChange           = 0x00BFE920u;
    static constexpr uintptr_t kAddRemoval           = 0x05B66D00u;
    static constexpr uintptr_t kCommitTransaction    = 0x00DAABA0u;
    // Binary-verified 1.0.2.1 ItemDatabase DB1 singleton:
    //   DB1 (*0x0ABB75A0): +0x58 item_arr (stride 0x68, CItemInfo at row+0x08), +0x60 u16 item_cnt
    static constexpr uintptr_t kItemDb1RootPtr        = 0x0ABB75A0u;

    // Binary-verified 1.0.2.1 vehicle trunk / prop storage / carriable ECS getters
    // (disassembled directly from game_scarlett_master.exe 1.0.2.1):
    static constexpr uintptr_t kGetVehicleFromHandle = 0x00D35050u; // CVehicle*(const NativeHandle*)
    static constexpr uintptr_t kGlobalEcsG21         = 0x050DA490u; // +0x59: +0x1030 inv_id, +0x1038 guid
    static constexpr uintptr_t kGlobalEcsG22         = 0x00A0AA60u; // +0x5A: +0x1F0 i32 loot cash
    static constexpr uintptr_t kGlobalEcsG23         = 0x016A4650u; // +0x5B: +0x10 CInventory*
    static constexpr uintptr_t kGlobalEcsG24         = 0x00548400u; // +0x5C: +0x14 attached count
    static constexpr uintptr_t kGlobalEcsG33         = 0x00D23460u; // +0x6B: +0xC4/+0xC8 prop storage slots

    static constexpr uint32_t kDefaultRemoveReason   = 0x3B8F078Au;
    static constexpr uint32_t kDefaultAddReason      = 0xBC9403C8u;
    static constexpr uint32_t kSlotIdNone            = 0xA1212100u;
    static constexpr uint32_t kSlotIdTrunk           = 0x23C538BEu; // JOAAT32("SLOTID_TRUNK")
    static constexpr uint32_t kStashBagLootSlotHash  = 0xE2F17C38u; // Observed stash bag loot child slot
    static constexpr uint32_t kDefaultCapSlotHash    = 0xD7E2D44Au; // Default slot fallback in CItemInfo+0x40
    static constexpr uint32_t kCurrencyCashHash      = 0x7C407083u;
    static constexpr uint32_t kStashBagCategoryHash  = 0x5E6761A0u; // 0x03705930 IsStashBagItem
    static constexpr uint32_t kWardrobeItemHash      = 0x350BCC77u;
    static constexpr uint32_t kWeaponLoadoutItemHash = 0x7A2BBA25u;

    // CInventoryManager Swiss table layout verified in CInventoryManager::GetById (0x00B44D50):
    //   +0x77C8 u32 group_count (power of 2), +0x77D0 uintptr_t groups_ptr, stride 0x110
    //   Each group: 16 ctrl bytes (+0x00..+0x0F), 16 entries (+0x10 + j*0x10: u32 inv_id, u32 pad, void* inv)
    static constexpr std::size_t kInvMgrGroupsCountOff = 0x77C8u;
    static constexpr std::size_t kInvMgrGroupsPtrOff   = 0x77D0u;
    static constexpr std::size_t kInvMgrGroupStride    = 0x110u;

    static constexpr std::size_t kInvIdOffset        = 0x0Cu;
    static constexpr std::size_t kInvStorageOffset   = 0x10u;
    static constexpr std::size_t kInvRootsOffset     = 0x70u; // CInventoryItem* roots[13]
    static constexpr uint32_t    kInvRootCount       = 13u;
    static constexpr std::size_t kInvOwnerOffset     = 0x130u;
    static constexpr std::size_t kInvQueryOffset     = 0x198u;
    static constexpr std::size_t kTxChangeCountOff   = 0x16Cu;

    // Binary-verified 1.0.2.1 CInventoryItem field offsets
    // (VISE core/include/vise/clothing_inventory.hpp & inventory-weapons-combat-1.0.2.1.md).
    static constexpr std::size_t kItemChildrenPtrOff = 0x08u; // CInventoryItem**
    static constexpr std::size_t kItemChildCountOff  = 0x10u; // uint16_t
    static constexpr std::size_t kItemChildCapOff    = 0x12u; // uint16_t
    static constexpr std::size_t kItemQtyOffset      = 0x18u; // int64_t
    static constexpr std::size_t kItemGuidOffset     = 0x20u; // uint8_t[16]
    static constexpr std::size_t kItemParentPtrOff   = 0x30u; // CInventoryItem*
    static constexpr std::size_t kItemInfoPtrOff     = 0x38u; // const CItemInfo*
    static constexpr std::size_t kItemInfoSlotTblOff = 0x00u; // const SlotTable* (0x02EE3BE0 / 0x0333A3B0)
    static constexpr std::size_t kItemInfoHashOff    = 0x08u; // uint32_t at p_info+0x08
    static constexpr std::size_t kItemInfoCatOff     = 0x0Cu; // uint32_t at p_info+0x0C (category hash)
    static constexpr std::size_t kItemInfoTagArrOff  = 0x30u; // const TagEntry* (stride 8B: {u32 hash, u32 type})
    static constexpr std::size_t kItemInfoTagCntOff  = 0x38u; // uint16_t at p_info+0x38
    static constexpr std::size_t kItemInfoCapArrOff  = 0x40u; // const CapEntry* (0x02EB6C5F, stride 0x10)
    static constexpr std::size_t kItemInfoCapCntOff  = 0x48u; // uint16_t at p_info+0x48
    static constexpr std::size_t kSlotTableArrOff    = 0x18u; // const SlotDef* (stride 12B)
    static constexpr std::size_t kSlotTableCntOff    = 0x20u; // uint16_t at slot_table+0x20
    static constexpr std::size_t kSlotDefStride      = 12u;   // +0x00 u32 slot, +0x04 i16 max_stacks, +0x08 i32 max_units
    static constexpr std::size_t kTagEntryStride     = 8u;    // +0x00 u32 tag_hash, +0x04 u32 tag_type
    static constexpr std::size_t kCapEntryStride     = 16u;   // +0x00 i64 max_qty, +0x08 u32 slot
    static constexpr std::size_t kItemSlotHashOff    = 0x40u; // uint32_t
    static constexpr std::size_t kItemFlagsOff       = 0x44u; // uint32_t (low byte = equipped)

    // Verified 12-byte prologue of CInventoryTransaction::Commit (0x00DAABA0),
    // safe to pass directly to VISE ABI 1.6 register_hook.
    static constexpr std::array<uint8_t, 12> kCommitPrologue = {
        0x56u, 0x57u, 0x53u, 0x48u, 0x83u, 0xECu,
        0x20u, 0x48u, 0x89u, 0xD6u, 0x49u, 0x8Bu,
    };
};

// Binary-verified 12-byte SlotDef entry read from CItemInfo->+0x00 (0x02EE3BE0 / 0x0333A3B0).
struct RawSlotDef {
    uint32_t slot_hash = 0u;
    int16_t max_distinct_stacks = 0; // < 0 means unlimited
    int32_t max_total_units = 0;     // < 0 means unlimited, > 0 = max sum(child.quantity)
};

// Flattened node snapshot from a direct SEH-guarded 1.0.2.1 CInventory tree walk.
struct RawInventoryNode {
    int32_t root_slot = -1;
    uint32_t depth = 0u;
    int32_t parent_node_index = -1;
    Guid16 guid{};
    Guid16 parent_guid{};
    uint32_t item_hash = 0u;
    uint32_t category_hash = 0u;
    uint32_t slot_hash = 0u;
    int64_t quantity = 0;
    uint32_t child_count = 0u;
    uint8_t flags = 0u;

    // Vanilla capacity & size-tag metadata read directly from CItemInfo under SEH
    // (0x02EB6BB0 / 0x02EE3BE0 / prog_08D17348 0x0E4D49).
    uint32_t size_tag_hash = 0u;     // Matched TAG_ITEM_PROPERTY (0x42D03BDE) size tag
    int64_t stash_unit_weight = 0;   // Exact GTA VI 1.0.2.1 per-unit weight (0 if untagged)
    int64_t item_max_qty = 0;        // -1 = unlimited per-stack, > 0 = per-stack max
    bool has_item_max_qty = false;
    bool is_stackable = false;
    uint16_t total_slot_defs = 0u;
    uint8_t slot_def_count = 0u;
    std::array<RawSlotDef, 8> slot_defs{};

    [[nodiscard]] bool is_equipped() const noexcept { return (flags & 0x01u) != 0u; }
    [[nodiscard]] bool is_stash_bag_category() const noexcept {
        return category_hash == Scarlett1021Rvas::kStashBagCategoryHash;
    }
    [[nodiscard]] const RawSlotDef* find_slot_def(uint32_t sh) const noexcept
    {
        for (uint8_t i = 0u; i < slot_def_count; ++i) {
            if (slot_defs[i].slot_hash == sh)
                return &slot_defs[i];
        }
        return nullptr;
    }
};

// Pure read-only ECS summary for any entity (vehicle or stowed prop/object).
struct EntityEcsStorageInfo {
    uint8_t entity_type = 0u;
    uint32_t ecs_id = 0u;
    uint64_t model_hash64 = 0u;
    bool has_g21 = false;
    int32_t g21_inv_id = -1;
    Guid16 g21_guid{};
    bool has_g22 = false;
    int32_t g22_loot_cash = 0;
    bool has_g23 = false;
    int32_t g23_inv_id = -1;
};

// Complete read-only summary of GTA VI 1.0.2.1 vehicle trunk/cargo ECS components.
struct VehicleStorageEcsInfo {
    bool resolved = false;
    EntityEcsStorageInfo vehicle{};
    bool has_g24_attached = false;
    uint32_t g24_attached_count = 0u;
    bool has_g33_storage = false;
    uint32_t g33_slot_count = 0u;
    std::vector<EntityEcsStorageInfo> g33_slots{};
};

// Runtime-resolved 1.0.2.1 engine table. Every pointer is populated only after
// byte-for-byte prologue validation against the matched game image base.
class ScarlettInventoryEngine {
public:
    bool resolve(uintptr_t image_base, uint64_t image_size, std::string* out_status = nullptr) noexcept;
    void reset() noexcept;

    [[nodiscard]] bool is_verified() const noexcept { return verified_; }
    [[nodiscard]] bool has_tree_reader() const noexcept { return has_tree_reader_ && !tree_faulted_; }
    [[nodiscard]] bool has_ecs_inspector() const noexcept { return has_ecs_inspector_ && !ecs_faulted_; }
    [[nodiscard]] bool has_tx_pipeline() const noexcept { return has_tx_pipeline_ && !tx_faulted_; }
    [[nodiscard]] bool has_direct_qty() const noexcept { return has_direct_qty_ && !qty_faulted_; }
    [[nodiscard]] bool is_faulted() const noexcept
    {
        return tree_faulted_ || ecs_faulted_ || tx_faulted_ || qty_faulted_ ||
               db1_faulted_.load(std::memory_order_relaxed);
    }
    [[nodiscard]] std::string fault_summary() const;

    // Directly walks CInventory::roots[0..12] and recursive CInventoryItem children
    // for `inv_id` under MSVC SEH fault isolation (verified 1.0.2.1 offsets).
    // When `skip_wardrobe_and_weapons` is true, wardrobe (0x350BCC77) and weapon loadout
    // (0x7A2BBA25) containers are emitted without recursing into their 300+ children so
    // protagonist inventories never hit `max_nodes` before reaching roots[1..12].
    bool read_inventory_tree(int32_t inv_id,
                             std::vector<RawInventoryNode>& out_nodes,
                             uint32_t max_nodes = 512u,
                             uint32_t max_depth = 6u,
                             bool skip_wardrobe_and_weapons = false) noexcept;

    // Directly locates `root_guid` in `inv_id` via CInventoryData::FindByGuid (0x05416470)
    // and walks its recursive CInventoryItem subtree (used for GlobalECS_G21-linked trunks).
    // True with no nodes means a confirmed miss. False means the lookup was inconclusive.
    bool read_inventory_subtree_by_guid(int32_t inv_id,
                                        const Guid16& root_guid,
                                        std::vector<RawInventoryNode>& out_nodes,
                                        uint32_t max_nodes = 256u,
                                        uint32_t max_depth = 6u) noexcept;

    // Pure read-only inspection of a vehicle's GlobalECS_G21 / G22 / G23 / G24 / G33
    // trunk/cargo storage components under MSVC SEH (zero TLS, zero EntityToGuid).
    bool inspect_vehicle_storage_ecs(vise::NativeHandle veh,
                                     VehicleStorageEcsInfo& out_info) noexcept;

    // Scans active 0xA3xxxxxx world-object inventory IDs registered in CInventoryManager
    // via CInventoryManager::GetById (SEH-guarded, zero raw entity pool / EntityToGuid calls).
    void find_active_object_inventory_ids(std::vector<int32_t>& out_ids,
                                          uint32_t max_probe = 1024u,
                                          uint32_t max_results = 64u) noexcept;

    // Safely reads a 1.0.2.1 RAGE9 YscArray<Entity> returned as a raw u64 script pointer
    // (+0x08 u32 count, +0x0C u32 cap, +0x10 u32 elem_size==0x10, +0x28 16B handles).
    static bool read_ysc_entity_array(uint64_t array_ptr,
                                      std::vector<vise::NativeHandle>& out_handles,
                                      uint32_t* out_count = nullptr,
                                      uint32_t* out_cap = nullptr,
                                      uint32_t* out_elem_size = nullptr,
                                      uint32_t max_handles = 64u) noexcept;

    // Submits a single atomic add+remove transaction inside the same inventory `inv_id`.
    bool submit_transfer_same_inv_tx(int32_t inv_id,
                                     uint32_t item_hash,
                                     const Guid16& src_item_guid,
                                     const Guid16& dst_parent_guid,
                                     uint32_t slot_hash,
                                     int64_t amount) noexcept;

    // Submits an add-item change transaction on `dst_inv_id` under `dst_parent_guid` / `slot_hash`.
    bool submit_add_item_tx(int32_t dst_inv_id,
                            uint32_t item_hash,
                            int64_t amount,
                            const Guid16& dst_parent_guid,
                            uint32_t slot_hash) noexcept;

    // Submits a removal transaction for `amount` units of `src_item_guid` in `src_inv_id`.
    bool submit_remove_item_tx(int32_t src_inv_id,
                               uint32_t item_hash,
                               const Guid16& src_item_guid,
                               int64_t amount) noexcept;

    // Directly adjusts the quantity of an existing stack found by GUID inside `inv_id`
    // via CInventoryData::FindByGuid (0x05416470) + CInventoryItem::SetQuantity (0x02EBB700).
    // Strictly guarded by SEH on Windows x64.
    bool set_stack_quantity_direct(int32_t inv_id,
                                   const Guid16& item_guid,
                                   int64_t new_quantity) noexcept;

    // Looks up an item's exact GTA VI 1.0.2.1 vanilla stash bag unit weight directly from
    // DB1 (*0x0ABB75A0 -> CItemInfo+0x30/+0x38) under SEH (O(log N) binary search).
    // Returns 0 if the item has no stash-bag size tag or DB1 is unavailable.
    [[nodiscard]] int64_t lookup_item_stash_weight(uint32_t item_hash,
                                                   uint32_t* out_size_tag = nullptr) const noexcept;

private:
    bool verified_ = false;
    bool has_tree_reader_ = false;
    bool has_ecs_inspector_ = false;
    bool has_tx_pipeline_ = false;
    bool has_direct_qty_ = false;
    bool tree_faulted_ = false;
    bool ecs_faulted_ = false;
    bool tx_faulted_ = false;
    bool qty_faulted_ = false;
    mutable std::atomic<bool> db1_faulted_{false};

    uintptr_t image_base_ = 0u;
    uint64_t image_size_ = 0u;
    void* const* inventory_manager_ = nullptr;
    void* (*inventory_by_id_)(void* mgr, uint32_t inv_id) = nullptr;
    uint32_t (*inventory_ready_)(uint32_t inv_id, uint64_t storage) = nullptr;
    void* (*guid_find_)(void* core, const void* guid) = nullptr;
    void (*item_set_qty_)(void* item, int64_t qty) = nullptr;
    void* (*get_veh_from_handle_)(const void* handle16) = nullptr;
    void* (*ecs_g21_)(uint32_t ecs_id) = nullptr;
    void* (*ecs_g22_)(uint32_t ecs_id) = nullptr;
    void* (*ecs_g23_)(uint32_t ecs_id) = nullptr;
    void* (*ecs_g24_)(uint32_t ecs_id) = nullptr;
    void* (*ecs_g33_)(uint32_t ecs_id) = nullptr;

    const uint32_t* no_tx_id_ = nullptr;
    const uint8_t* no_item_id_ = nullptr;
    uint64_t (*new_tx_)(uint64_t query, uint32_t reason, uint8_t flags, uint32_t zero) = nullptr;
    void (*make_change_)(void* change, uint32_t item, int64_t amount, const uint8_t* parent_guid,
                         uint32_t slot_id, uint8_t p5, uint32_t reason, const uint8_t* inst_id,
                         uint64_t p8, uint8_t p9) = nullptr;
    void (*add_change_)(uint64_t tx, void* change, uint8_t flags) = nullptr;
    void (*free_change_)(void* change) = nullptr;
    uint8_t (*add_removal_)(uint64_t tx, void* removal, uint8_t flags) = nullptr;
    void (*commit_tx_)(uint64_t query, uint32_t* tx_id, uint64_t* tx) = nullptr;
};

// Safe wrappers over binary-verified 1.0.2.1 INVENTORY:: / ITEMDATABASE:: natives.
namespace inv_natives {

[[nodiscard]] bool can_vehicle_have_inventory(vise::Host host, vise::NativeHandle veh) noexcept;
[[nodiscard]] int32_t get_inventory_id_from_vehicle(vise::Host host, vise::NativeHandle veh) noexcept;
[[nodiscard]] int32_t get_inventory_id_from_ped(vise::Host host, vise::NativeHandle ped) noexcept;
[[nodiscard]] bool can_object_have_inventory(vise::Host host, vise::NativeHandle obj) noexcept;
[[nodiscard]] int32_t get_inventory_id_from_object(vise::Host host, vise::NativeHandle obj) noexcept;
[[nodiscard]] vise::NativeHandle get_entity_from_inventory_id(vise::Host host, int32_t inv_id) noexcept;
[[nodiscard]] bool is_inventory_valid(vise::Host host, int32_t inv_id) noexcept;

[[nodiscard]] bool find_root_guid_at_slot(vise::Host host, int32_t inv_id, int32_t root_slot,
                                          Guid16& out_guid) noexcept;
[[nodiscard]] bool get_inventory_item(vise::Host host, int32_t inv_id, const Guid16& guid,
                                      InvItemRecord128& out_rec) noexcept;
[[nodiscard]] bool get_inventory_item_child(vise::Host host, int32_t inv_id,
                                            const Guid16& parent_guid, int32_t child_index,
                                            InvItemRecord128& out_child) noexcept;
[[nodiscard]] int64_t get_item_quantity_with_guid(vise::Host host, int32_t inv_id,
                                                  const Guid16& guid,
                                                  bool include_disabled = false) noexcept;

// Transfer a quantity directly between inventory containers in one game call.
[[nodiscard]] bool transfer_item_native(vise::Host host, const TransferOp& op) noexcept;

// Plain-argument verified native: INVENTORY::_REMOVE_INVENTORY_ITEM_BY_GUID (0x3785B81DE362C478).
[[nodiscard]] bool remove_item_by_guid(vise::Host host, int32_t inv_id, const Guid16& guid) noexcept;

// ITEMDATABASE queries for vanilla capacity & classification.
[[nodiscard]] int32_t get_item_max_count_in_slot(vise::Host host, uint32_t item_hash,
                                                 uint32_t slot_hash) noexcept;
[[nodiscard]] uint32_t get_item_has_slot_count(vise::Host host, uint32_t item_hash) noexcept;
[[nodiscard]] int32_t get_item_category(vise::Host host, uint32_t item_hash) noexcept;

// GlobalECS_G22 loot cash & carriable helpers.
[[nodiscard]] int32_t get_leftover_loot_cash(vise::Host host, vise::NativeHandle entity) noexcept;
[[nodiscard]] bool set_leftover_loot_cash(vise::Host host, vise::NativeHandle entity,
                                          int32_t amount) noexcept;
[[nodiscard]] bool delete_carriable_entity(vise::Host host, vise::NativeHandle& entity) noexcept;

// Queries ENTITY::_GET_ALL_ATTACHED_ENTITIES (0x2FAA28C16C830F1C, h->u64) and unpacks
// the returned 1.0.2.1 YscArray<Entity> (or ItemSet) safely under SEH.
[[nodiscard]] uint64_t get_all_attached_entities(vise::Host host,
                                                 vise::NativeHandle parent,
                                                 std::vector<vise::NativeHandle>& out_entities,
                                                 uint32_t* out_arr_count = nullptr,
                                                 uint32_t* out_arr_cap = nullptr,
                                                 uint32_t* out_arr_elem_size = nullptr) noexcept;

} // namespace inv_natives

} // namespace trunk_combiner

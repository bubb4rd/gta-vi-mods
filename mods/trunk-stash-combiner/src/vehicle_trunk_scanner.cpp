#include "trunk_combiner/vehicle_trunk_scanner.hpp"

#include <vise_game.hpp>
#include <vise_natives.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <sstream>

namespace trunk_combiner {
namespace {

constexpr int32_t kBootDoorIndex = 5; // Verified 1.0.2.1: 5 = Boot / Cargo compartment
constexpr uint32_t kMaxChildrenPerNode = 128u;
constexpr int32_t kMaxAttachedCarriables = 64;

// Known non-stash container/item hashes (e.g. wardrobe root from VISE scarlett_runtime.cpp)
// that must never be treated as loot stash bags.
constexpr uint32_t kWardrobeContainerItem = 0x350BCC77u;
constexpr uint32_t kWardrobeCharacterItem = 0x4F31C2D3u;
constexpr uint32_t kWardrobeContainerSlot = 0x3DABBFA7u;

bool contains_u32(const std::vector<uint32_t>& list, uint32_t value) noexcept
{
    return value != 0u && std::find(list.begin(), list.end(), value) != list.end();
}

bool contains_u64(const std::vector<uint64_t>& list, uint64_t value) noexcept
{
    return value != 0u && std::find(list.begin(), list.end(), value) != list.end();
}

bool is_excluded_item_or_slot(uint32_t item_hash, uint32_t slot_hash, const Config& cfg) noexcept
{
    if (item_hash == kWardrobeContainerItem || item_hash == kWardrobeCharacterItem ||
        slot_hash == kWardrobeContainerSlot) {
        return true;
    }
    return contains_u32(cfg.excluded_item_hashes, item_hash) ||
           contains_u32(cfg.excluded_slot_hashes, slot_hash);
}

float vec3_distance(vise::Vec3 a, vise::Vec3 b) noexcept
{
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    const float dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

bool entity_exists(vise::Host host, vise::NativeHandle h) noexcept
{
    if (!h.valid())
        return false;
    vise::NativeCall call{};
    call.push_handle(h);
    return host.invoke_native(vise::natives::ENTITY::DOES_ENTITY_EXIST, call) == VISE_OK &&
           call.return_bool();
}

vise::Vec3 entity_coords(vise::Host host, vise::NativeHandle h, bool* ok_out = nullptr) noexcept
{
    if (ok_out)
        *ok_out = false;
    if (!h.valid())
        return {};
    vise::NativeCall call{};
    call.push_handle(h);
    call.push_bool(true);
    if (host.invoke_native(vise::natives::ENTITY::GET_ENTITY_COORDS, call) != VISE_OK)
        return {};
    if (ok_out)
        *ok_out = true;
    return call.return_vec3();
}

uint64_t entity_model(vise::Host host, vise::NativeHandle h) noexcept
{
    if (!h.valid())
        return 0u;
    vise::NativeCall call{};
    call.push_handle(h);
    if (host.invoke_native(vise::natives::ENTITY::GET_ENTITY_MODEL, call) != VISE_OK)
        return 0u;
    return call.return_u64();
}

uint32_t object_item_hash(vise::Host host, vise::NativeHandle obj) noexcept
{
    if (!obj.valid())
        return 0u;
    vise::NativeCall call{};
    call.push_handle(obj);
    if (host.invoke_native(vise::natives::ENTITY::_GET_OBJECT_ITEM_HASH, call) != VISE_OK)
        return 0u;
    return call.return_u32();
}

vise::NativeHandle entity_attached_to(vise::Host host, vise::NativeHandle h) noexcept
{
    if (!h.valid())
        return {};
    vise::NativeCall call{};
    call.push_handle(h);
    if (host.invoke_native(vise::natives::ENTITY::GET_ENTITY_ATTACHED_TO, call) != VISE_OK)
        return {};
    return call.return_handle();
}

bool entity_attached_to_any_ped(vise::Host host, vise::NativeHandle h) noexcept
{
    if (!h.valid())
        return false;
    vise::NativeCall call{};
    call.push_handle(h);
    return host.invoke_native(vise::natives::ENTITY::IS_ENTITY_ATTACHED_TO_ANY_PED, call) == VISE_OK &&
           call.return_bool();
}

int64_t resolve_stack_max_quantity(vise::Host host,
                                   uint32_t item_hash,
                                   uint32_t slot_hash,
                                   const Config& cfg) noexcept
{
    int64_t max_q = inv_natives::get_item_max_count_in_slot(host, item_hash, slot_hash);
    if (max_q < 0)
        return kUnlimitedCap;
    // CURRENCY_CASH (0x7C407083) stored inside a stash bag uses the vanilla cash bag ceiling
    // if ITEMDATABASE does not report a per-slot stack cap > 1.
    if (max_q <= 1 && item_hash == Scarlett1021Rvas::kCurrencyCashHash)
        max_q = cfg.vanilla_loot_cash_bag_max;
    return max_q;
}

void apply_vanilla_stash_bag_capacity(const Config& cfg, TrunkBag& bag) noexcept
{
    bag.per_category = cfg.category_top_up;
    bag.max_total_units = cfg.stash_bag_capacity_points;
    bag.snap_full_units =
        (cfg.stash_bag_capacity_points == kVanillaStashBagMaxWeight)
            ? kVanillaStashBagSnapFullWeight
            : 0;
    bag.max_distinct_slots = 0u;
}

void apply_node_slot_capacity(vise::Host host,
                              const RawInventoryNode& bag_node,
                              uint32_t preferred_loot_slot,
                              const Config& cfg,
                              TrunkBag& bag) noexcept
{
    const bool is_stash_bag =
        bag_node.is_stash_bag_category() ||
        preferred_loot_slot == Scarlett1021Rvas::kStashBagLootSlotHash;
    if (is_stash_bag) {
        apply_vanilla_stash_bag_capacity(cfg, bag);
        return;
    }

    uint32_t lookup_slot = preferred_loot_slot;
    if (lookup_slot == 0u)
        lookup_slot = Scarlett1021Rvas::kStashBagLootSlotHash;

    const RawSlotDef* sd = bag_node.find_slot_def(lookup_slot);
    if (!sd && bag_node.slot_def_count > 0u)
        sd = &bag_node.slot_defs[0];

    if (sd) {
        if (sd->max_total_units > 0)
            bag.max_total_units = static_cast<int64_t>(sd->max_total_units);
        else if (sd->max_total_units < 0)
            bag.max_total_units = kUnlimitedCap;
        else
            bag.max_total_units = 0;

        bag.max_distinct_slots =
            (sd->max_distinct_stacks > 0) ? static_cast<uint32_t>(sd->max_distinct_stacks) : 0u;
    } else if (bag_node.item_hash != 0u) {
        bag.max_distinct_slots = inv_natives::get_item_has_slot_count(host, bag_node.item_hash);
    }
}

float boot_door_angle_ratio(vise::Host host, vise::NativeHandle veh) noexcept
{
    if (!veh.valid())
        return 0.0f;
    vise::NativeCall call{};
    call.push_handle(veh);
    call.push_i32(kBootDoorIndex);
    if (host.invoke_native(vise::natives::VEHICLE::GET_VEHICLE_DOOR_ANGLE_RATIO, call) != VISE_OK)
        return 0.0f;
    return call.return_f32();
}

// Collects all direct loot stacks inside a bag container GUID in `inv_id`.
void collect_bag_children(vise::Host host,
                          const ScarlettInventoryEngine& engine,
                          int32_t inv_id,
                          const Guid16& container_guid,
                          uint32_t child_count,
                          const Config& cfg,
                          bool is_stash_bag,
                          std::vector<LootStack>& out_items)
{
    const uint32_t limit = std::min(child_count, kMaxChildrenPerNode);
    for (uint32_t idx = 0u; idx < limit; ++idx) {
        InvItemRecord128 child{};
        if (!inv_natives::get_inventory_item_child(host, inv_id, container_guid,
                                                   static_cast<int32_t>(idx), child)) {
            continue;
        }
        const uint32_t ih = child.item_hash();
        const uint32_t sh = child.slot_hash();
        if (ih == 0u || is_excluded_item_or_slot(ih, sh, cfg))
            continue;

        int64_t qty = child.quantity();
        if (qty <= 0)
            qty = inv_natives::get_item_quantity_with_guid(host, inv_id, child.guid(), false);
        if (qty <= 0)
            continue;

        LootStack stack{};
        stack.guid = child.guid();
        stack.item_hash = ih;
        stack.category_hash = static_cast<uint32_t>(inv_natives::get_item_category(host, ih));
        stack.slot_hash = sh;
        stack.quantity = qty;
        stack.max_quantity = resolve_stack_max_quantity(host, ih, sh, cfg);
        const int64_t w = engine.lookup_item_stash_weight(ih, &stack.size_tag_hash);
        const bool weighted = is_stash_bag || sh == Scarlett1021Rvas::kStashBagLootSlotHash;
        stack.unit_weight = weighted ? w : ((w > 0) ? w : 1);
        stack.locked_or_equipped = child.is_equipped();
        out_items.push_back(stack);
    }
}

LootStack read_loot_stack(vise::Host host, const RawInventoryNode& node,
                          const RawInventoryNode& child, const Config& cfg)
{
    LootStack st{};
    st.guid = child.guid;
    st.item_hash = child.item_hash;
    st.category_hash = child.category_hash;
    st.slot_hash = child.slot_hash;
    st.quantity = child.quantity;
    if (child.has_item_max_qty) {
        st.max_quantity = (child.item_max_qty < 0) ? kUnlimitedCap : child.item_max_qty;
        if (st.max_quantity >= 0 && st.max_quantity <= 1 &&
            child.item_hash == Scarlett1021Rvas::kCurrencyCashHash) {
            st.max_quantity = cfg.vanilla_loot_cash_bag_max;
        }
    } else {
        st.max_quantity = resolve_stack_max_quantity(host, child.item_hash, child.slot_hash, cfg);
    }
    st.size_tag_hash = child.size_tag_hash;
    const bool is_stash_bag =
        node.is_stash_bag_category() ||
        child.slot_hash == Scarlett1021Rvas::kStashBagLootSlotHash;
    st.unit_weight =
        is_stash_bag ? child.stash_unit_weight
                     : ((child.stash_unit_weight > 0) ? child.stash_unit_weight : 1);
    st.locked_or_equipped = child.is_equipped();
    return st;
}

void scan_vehicle_inventory_from_direct_tree(vise::Host host,
                                             VehicleTrunkSnapshot& snap,
                                             const Config& cfg)
{
    std::set<int32_t> seen_roots;
    const std::size_t tree_n = snap.raw_vehicle_tree.size();
    std::vector<bool> under_trunk(tree_n, false);
    bool has_trunk_node = false;
    for (std::size_t i = 0u; i < tree_n; ++i) {
        const auto& n = snap.raw_vehicle_tree[i];
        if (n.depth == 0u)
            seen_roots.insert(n.root_slot);
        const bool parent_under_trunk =
            (n.parent_node_index >= 0 &&
             static_cast<std::size_t>(n.parent_node_index) < i &&
             under_trunk[static_cast<std::size_t>(n.parent_node_index)]);
        if (n.slot_hash == Scarlett1021Rvas::kSlotIdTrunk) {
            has_trunk_node = true;
            under_trunk[i] = true;
        } else if (parent_under_trunk) {
            under_trunk[i] = true;
        }
    }
    snap.root_containers_found = static_cast<uint32_t>(seen_roots.size());

    // Identify every bag container node at depth >= 1 in the vehicle's CInventory tree.
    // When SLOTID_TRUNK (0x23C538BE) is present, restrict strictly to its descendants so
    // non-trunk vehicle parts/upgrades are never considered.
    for (std::size_t i = 0u; i < tree_n; ++i) {
        const auto& node = snap.raw_vehicle_tree[i];
        if (node.depth == 0u || node.guid.is_zero() || node.is_equipped())
            continue;
        if (has_trunk_node && (!under_trunk[i] || node.slot_hash == Scarlett1021Rvas::kSlotIdTrunk))
            continue;
        if (is_excluded_item_or_slot(node.item_hash, node.slot_hash, cfg))
            continue;

        const bool user_whitelisted =
            contains_u32(cfg.bag_item_hashes, node.item_hash) ||
            contains_u32(cfg.bag_slot_hashes, node.slot_hash);
        const bool explicit_hit =
            user_whitelisted || (cfg.auto_detect_bags && node.is_stash_bag_category());
        if (!cfg.auto_detect_bags && !user_whitelisted)
            continue;

        std::vector<LootStack> direct_loot;
        bool has_nested_containers = false;
        uint32_t excluded_children = 0u;
        uint32_t loot_slot_hash = 0u;
        for (std::size_t c = 0u; c < tree_n; ++c) {
            const auto& child = snap.raw_vehicle_tree[c];
            if (child.parent_node_index != static_cast<int32_t>(i))
                continue;
            if (child.child_count > 0u) {
                has_nested_containers = true;
                continue;
            }
            if (child.item_hash == 0u || child.quantity <= 0)
                continue;
            if (is_excluded_item_or_slot(child.item_hash, child.slot_hash, cfg)) {
                ++excluded_children;
                continue;
            }

            if (loot_slot_hash == 0u && child.slot_hash != 0u)
                loot_slot_hash = child.slot_hash;

            auto st = read_loot_stack(host, node, child, cfg);
            direct_loot.push_back(st);
        }

        // Skip pure structural wrapper containers (whose children are themselves bag containers)
        // unless this node is explicitly whitelisted.
        if (direct_loot.empty() && !explicit_hit)
            continue;
        if (has_nested_containers && direct_loot.empty() && !explicit_hit)
            continue;

        TrunkBag bag{};
        bag.bag_index = static_cast<uint32_t>(snap.bags.size());
        bag.storage_kind = BagStorageKind::VehicleInventoryContainer;
        bag.content_inv_id = snap.vehicle_inv_id;
        bag.owner_inv_id = snap.vehicle_inv_id;
        bag.bag_guid = node.guid;
        bag.parent_guid = node.parent_guid;
        bag.bag_item_hash = node.item_hash;
        bag.bag_slot_hash = node.slot_hash;
        apply_node_slot_capacity(host, node, loot_slot_hash, cfg, bag);
        // Do not delete a donor or infer free capacity from an incomplete scan.
        bag.locked_or_equipped = node.is_equipped() || direct_loot.size() != node.child_count;
        if (node.is_equipped())
            bag.lock_reason = "equipped";
        else if (excluded_children > 0u)
            bag.lock_reason = "excluded_child";
        else if (direct_loot.size() != node.child_count)
            bag.lock_reason = "incomplete_scan";
        bag.items = std::move(direct_loot);
        snap.bags.push_back(std::move(bag));
    }
}

bool matches_bag_candidate(vise::Host host,
                           const InvItemRecord128& rec,
                           const Config& cfg) noexcept
{
    const uint32_t ih = rec.item_hash();
    const uint32_t sh = rec.slot_hash();
    if (ih == 0u || rec.is_equipped() || is_excluded_item_or_slot(ih, sh, cfg))
        return false;

    const bool has_explicit_filter =
        !cfg.bag_item_hashes.empty() || !cfg.bag_slot_hashes.empty();
    if (contains_u32(cfg.bag_item_hashes, ih) || contains_u32(cfg.bag_slot_hashes, sh))
        return true;
    if (has_explicit_filter && !cfg.auto_detect_bags)
        return false;
    if (!cfg.auto_detect_bags)
        return false;

    if (rec.child_count() > 0u)
        return true;
    return inv_natives::get_item_has_slot_count(host, ih) > 0u;
}

void scan_vehicle_inventory_containers(vise::Host host,
                                       ScarlettInventoryEngine& engine,
                                       VehicleTrunkSnapshot& snap,
                                       const Config& cfg,
                                       bool collect_diagnostics)
{
    // Step 1 (matches GTA VI 1.0.2.1 0x016A4570 -> 0x016A46C0 + 0x00D23460):
    // Inspect the vehicle's GlobalECS_G21 / G23 / G24 / G33 trunk/storage components.
    // Personal/persistent vehicles link their active SLOTID_TRUNK container via G21 (+0x1030 inv_id,
    // +0x1038 root GUID) before falling back to G23 (0xA2xxxxxx).
    if (engine.has_ecs_inspector()) {
        VehicleStorageEcsInfo vsc{};
        if (engine.inspect_vehicle_storage_ecs(snap.vehicle, vsc)) {
            if (collect_diagnostics) {
                char eline[260]{};
                std::snprintf(
                    eline, sizeof(eline),
                    "  [VehStorageECS] ecs=0x%08X type=%u g21=%s(inv=0x%08X guid=%02X%02X%02X%02X..) "
                    "g23=%s(inv=0x%08X) g24_att=%s(%u) g33_slots=%s(%u,read=%zu)",
                    vsc.vehicle.ecs_id, static_cast<unsigned>(vsc.vehicle.entity_type),
                    vsc.vehicle.has_g21 ? "yes" : "no",
                    static_cast<unsigned>(vsc.vehicle.g21_inv_id),
                    static_cast<unsigned>(vsc.vehicle.g21_guid.bytes[0]),
                    static_cast<unsigned>(vsc.vehicle.g21_guid.bytes[1]),
                    static_cast<unsigned>(vsc.vehicle.g21_guid.bytes[2]),
                    static_cast<unsigned>(vsc.vehicle.g21_guid.bytes[3]),
                    vsc.vehicle.has_g23 ? "yes" : "no",
                    static_cast<unsigned>(vsc.vehicle.g23_inv_id),
                    vsc.has_g24_attached ? "yes" : "no", vsc.g24_attached_count,
                    vsc.has_g33_storage ? "yes" : "no", vsc.g33_slot_count,
                    vsc.g33_slots.size());
                snap.diagnostic_lines.emplace_back(eline);

                for (std::size_t si = 0u; si < vsc.g33_slots.size(); ++si) {
                    const auto& s = vsc.g33_slots[si];
                    char sline[260]{};
                    std::snprintf(
                        sline, sizeof(sline),
                        "  [G33Slot #%zu] type=%u ecs=0x%08X model=0x%016llX "
                        "g21=%s(inv=0x%08X guid=%02X%02X%02X%02X..) g22=%s($%d) g23=%s(inv=0x%08X)",
                        si, static_cast<unsigned>(s.entity_type), s.ecs_id,
                        static_cast<unsigned long long>(s.model_hash64),
                        s.has_g21 ? "yes" : "no", static_cast<unsigned>(s.g21_inv_id),
                        static_cast<unsigned>(s.g21_guid.bytes[0]),
                        static_cast<unsigned>(s.g21_guid.bytes[1]),
                        static_cast<unsigned>(s.g21_guid.bytes[2]),
                        static_cast<unsigned>(s.g21_guid.bytes[3]),
                        s.has_g22 ? "yes" : "no", s.g22_loot_cash,
                        s.has_g23 ? "yes" : "no", static_cast<unsigned>(s.g23_inv_id));
                    snap.diagnostic_lines.emplace_back(sline);

                    // If this stowed G33 prop links to an inventory item via G21, dump its subtree!
                    if (s.has_g21 && s.g21_inv_id != -1 && s.g21_inv_id != 0 &&
                        !s.g21_guid.is_zero() && engine.has_tree_reader()) {
                        std::vector<RawInventoryNode> sub;
                        if (engine.read_inventory_subtree_by_guid(s.g21_inv_id, s.g21_guid, sub, 64u, 6u)) {
                            for (std::size_t k = 0u; k < sub.size() && k < 24u; ++k) {
                                const auto& n = sub[k];
                                char nline[240]{};
                                std::snprintf(
                                    nline, sizeof(nline),
                                    "    [G33Sub #%zu/%zu inv=0x%08X] d=%u item=0x%08X cat=0x%08X slot=0x%08X qty=%lld ch=%u%s",
                                    si, k, static_cast<unsigned>(s.g21_inv_id), n.depth,
                                    n.item_hash, n.category_hash, n.slot_hash,
                                    static_cast<long long>(n.quantity), n.child_count,
                                    n.is_stash_bag_category() ? " *STASHBAG*" : "");
                                snap.diagnostic_lines.emplace_back(nline);
                            }
                        }
                    }
                }
            }

            // If the vehicle itself links a trunk subtree via GlobalECS_G21 (+0x1030/+0x1038),
            // walk it directly (matching GTA VI 0x016A46C0) and use it if it holds bags.
            if (vsc.vehicle.has_g21 && vsc.vehicle.g21_inv_id != -1 && vsc.vehicle.g21_inv_id != 0 &&
                !vsc.vehicle.g21_guid.is_zero() && engine.has_tree_reader()) {
                std::vector<RawInventoryNode> g21_tree;
                if (engine.read_inventory_subtree_by_guid(vsc.vehicle.g21_inv_id,
                                                          vsc.vehicle.g21_guid, g21_tree, 256u, 6u)) {
                    if (g21_tree.size() > 1u) {
                        const int32_t saved_id = snap.vehicle_inv_id;
                        snap.vehicle_inv_id = vsc.vehicle.g21_inv_id;
                        snap.raw_vehicle_tree = std::move(g21_tree);
                        scan_vehicle_inventory_from_direct_tree(host, snap, cfg);
                        if (!snap.bags.empty())
                            return;
                        if (collect_diagnostics) {
                            for (std::size_t k = 0u; k < snap.raw_vehicle_tree.size() && k < 48u; ++k) {
                                const auto& n = snap.raw_vehicle_tree[k];
                                char nline[240]{};
                                std::snprintf(
                                    nline, sizeof(nline),
                                    "  [VehG21Tree #%zu inv=0x%08X] d=%u p=%d item=0x%08X cat=0x%08X slot=0x%08X qty=%lld ch=%u%s",
                                    k, static_cast<unsigned>(vsc.vehicle.g21_inv_id), n.depth,
                                    n.parent_node_index, n.item_hash, n.category_hash, n.slot_hash,
                                    static_cast<long long>(n.quantity), n.child_count,
                                    n.is_stash_bag_category() ? " *STASHBAG*" : "");
                                snap.diagnostic_lines.emplace_back(nline);
                            }
                        }
                        snap.vehicle_inv_id = saved_id;
                        snap.raw_vehicle_tree.clear();
                    }
                }
            }
        }
    }

    if (!snap.can_have_inventory || snap.vehicle_inv_id == -1 || snap.vehicle_inv_id == 0)
        return;

    // Preferred path on live GTA VI 1.0.2.1: binary-verified SEH-guarded CInventory tree reader
    // (bypasses unverified script struct offsets in INVENTORY_GET_INVENTORY_ITEM and supports
    // arbitrary container nesting depth).
    if (engine.has_tree_reader() &&
        engine.read_inventory_tree(snap.vehicle_inv_id, snap.raw_vehicle_tree, 512u, 6u, false)) {
        scan_vehicle_inventory_from_direct_tree(host, snap, cfg);
        return;
    }

    std::set<Guid16> seen_guids;
    for (int32_t root_slot = 0; root_slot <= 12; ++root_slot) {
        Guid16 root_guid{};
        if (!inv_natives::find_root_guid_at_slot(host, snap.vehicle_inv_id, root_slot, root_guid))
            continue;
        if (!seen_guids.insert(root_guid).second)
            continue;

        InvItemRecord128 root_rec{};
        if (!inv_natives::get_inventory_item(host, snap.vehicle_inv_id, root_guid, root_rec))
            continue;
        ++snap.root_containers_found;

        const uint32_t child_count = std::min(root_rec.child_count(), kMaxChildrenPerNode);
        for (uint32_t c = 0u; c < child_count; ++c) {
            InvItemRecord128 node{};
            if (!inv_natives::get_inventory_item_child(host, snap.vehicle_inv_id, root_guid,
                                                       static_cast<int32_t>(c), node)) {
                continue;
            }
            if (node.guid().is_zero() || !seen_guids.insert(node.guid()).second)
                continue;

            if (!matches_bag_candidate(host, node, cfg))
                continue;

            TrunkBag bag{};
            bag.bag_index = static_cast<uint32_t>(snap.bags.size());
            bag.storage_kind = BagStorageKind::VehicleInventoryContainer;
            bag.content_inv_id = snap.vehicle_inv_id;
            bag.owner_inv_id = snap.vehicle_inv_id;
            bag.bag_guid = node.guid();
            bag.parent_guid = root_guid;
            bag.bag_item_hash = node.item_hash();
            bag.bag_slot_hash = node.slot_hash();
            const bool is_stash_cat =
                static_cast<uint32_t>(inv_natives::get_item_category(host, node.item_hash())) ==
                Scarlett1021Rvas::kStashBagCategoryHash;
            bag.max_distinct_slots = inv_natives::get_item_has_slot_count(host, node.item_hash());
            bag.locked_or_equipped = node.is_equipped();

            collect_bag_children(host, engine, snap.vehicle_inv_id, node.guid(), node.child_count(),
                                 cfg, is_stash_cat, bag.items);

            bool has_loot_slot = is_stash_cat;
            for (const auto& st : bag.items) {
                if (st.slot_hash == Scarlett1021Rvas::kStashBagLootSlotHash) {
                    has_loot_slot = true;
                    break;
                }
            }
            if (has_loot_slot)
                apply_vanilla_stash_bag_capacity(cfg, bag);

            // Only treat as an active stash bag if explicitly whitelisted or holds child loot.
            const bool explicit_hit =
                contains_u32(cfg.bag_item_hashes, bag.bag_item_hash) ||
                contains_u32(cfg.bag_slot_hashes, bag.bag_slot_hash);
            if (explicit_hit || !bag.items.empty())
                snap.bags.push_back(std::move(bag));
        }
    }
}

bool invoke_bool_noargs(vise::Host host, uint64_t native_hash, bool fallback = false) noexcept
{
    vise::NativeCall call{};
    if (host.invoke_native(native_hash, call) != VISE_OK)
        return fallback;
    return call.return_bool();
}

vise::NativeHandle closest_vehicle_native(vise::Host host,
                                          vise::Vec3 center,
                                          float radius,
                                          int32_t flags) noexcept
{
    // Verified 1.0.2.1 ABI: v3,f32,u64,i32->h (protected by VISE's vehicle_fit_guard).
    vise::NativeCall call{};
    call.push_vec3(center);
    call.push_f32(radius);
    call.push_u64(0u);
    call.push_i32(flags);
    if (host.invoke_native(vise::natives::VEHICLE::GET_CLOSEST_VEHICLE, call) != VISE_OK)
        return {};
    return call.return_handle();
}

class ScopedItemSet {
public:
    explicit ScopedItemSet(vise::Host host) noexcept : host_(host)
    {
        if (!host_ || !host_.has_natives())
            return;
        vise::NativeCall create_call{};
        create_call.push_bool(true);
        if (host_.invoke_native(vise::natives::ITEMSETS::CREATE_ITEMSET, create_call) != VISE_OK)
            return;
        const int32_t candidate = create_call.return_i32();
        if (candidate == 0 || candidate == -1)
            return;
        vise::NativeCall valid_call{};
        valid_call.push_i32(candidate);
        if (host_.invoke_native(vise::natives::ITEMSETS::IS_ITEMSET_VALID, valid_call) == VISE_OK &&
            valid_call.return_bool()) {
            id_ = candidate;
            valid_ = true;
        }
    }

    ~ScopedItemSet() noexcept
    {
        if (valid_ && host_ && host_.has_natives()) {
            vise::NativeCall destroy_call{};
            destroy_call.push_i32(id_);
            (void)host_.invoke_native(vise::natives::ITEMSETS::DESTROY_ITEMSET, destroy_call);
        }
    }

    ScopedItemSet(const ScopedItemSet&) = delete;
    ScopedItemSet& operator=(const ScopedItemSet&) = delete;

    [[nodiscard]] bool valid() const noexcept { return valid_; }
    [[nodiscard]] int32_t id() const noexcept { return id_; }

private:
    vise::Host host_{nullptr};
    int32_t id_ = -1;
    bool valid_ = false;
};

void inspect_candidate_object(vise::Host host,
                              ScarlettInventoryEngine& engine,
                              VehicleTrunkSnapshot& snap,
                              const Config& cfg,
                              vise::NativeHandle obj,
                              int32_t known_obj_inv_id,
                              bool collect_diagnostics)
{
    ++snap.attached_objects_found;
    const uint64_t model_h64 = entity_model(host, obj);
    const uint32_t item_h32 = object_item_hash(host, obj);

    const bool explicit_model = contains_u64(cfg.bag_model_hashes, model_h64);
    const bool explicit_item = contains_u32(cfg.bag_item_hashes, item_h32);
    if (is_excluded_item_or_slot(item_h32, 0u, cfg))
        return;
    if (!cfg.auto_detect_bags && !explicit_model && !explicit_item)
        return;

    // First check if the attached bag object owns an 0xA3xxxxxx world-object CInventory.
    bool added_as_obj_inv = false;
    int32_t obj_inv_id = known_obj_inv_id;
    if (obj_inv_id <= 0 && inv_natives::can_object_have_inventory(host, obj))
        obj_inv_id = inv_natives::get_inventory_id_from_object(host, obj);

    if (obj_inv_id != -1 && obj_inv_id != 0 && inv_natives::is_inventory_valid(host, obj_inv_id)) {
        TrunkBag bag{};
        bag.bag_index = static_cast<uint32_t>(snap.bags.size());
        bag.storage_kind = BagStorageKind::AttachedObjectInventory;
        bag.content_inv_id = obj_inv_id;
        bag.owner_inv_id = obj_inv_id;
        bag.entity_lo = obj.lo;
        bag.entity_hi = obj.hi;
        bag.bag_item_hash = item_h32 != 0u ? item_h32 : static_cast<uint32_t>(model_h64 & 0xFFFFFFFFu);
        bag.model_hash64 = model_h64;
        if (item_h32 != 0u)
            bag.max_distinct_slots = inv_natives::get_item_has_slot_count(host, item_h32);

        std::vector<RawInventoryNode> obj_tree;
        if (engine.has_tree_reader() && engine.read_inventory_tree(obj_inv_id, obj_tree)) {
            const RawInventoryNode* bag_root_node = nullptr;
            uint32_t obj_loot_slot = 0u;
            uint32_t excluded_children = 0u;
            for (const auto& n : obj_tree) {
                if (collect_diagnostics && snap.diagnostic_lines.size() < 96u) {
                    char dline[220]{};
                    std::snprintf(dline, sizeof(dline),
                                  "  [ObjTree inv=0x%08X] d=%u root=%d item=0x%08X slot=0x%08X qty=%lld ch=%u fl=0x%02X",
                                  static_cast<unsigned>(obj_inv_id), n.depth, n.root_slot,
                                  n.item_hash, n.slot_hash, static_cast<long long>(n.quantity),
                                  n.child_count, static_cast<unsigned>(n.flags));
                    snap.diagnostic_lines.emplace_back(dline);
                }
                if (n.depth == 0u && bag.bag_guid.is_zero() && !n.guid.is_zero()) {
                    bag.bag_guid = n.guid;
                    bag_root_node = &n;
                }
                if (n.depth == 0u || n.child_count > 0u || n.item_hash == 0u || n.quantity <= 0)
                    continue;
                if (is_excluded_item_or_slot(n.item_hash, n.slot_hash, cfg)) {
                    ++excluded_children;
                    continue;
                }

                if (!n.parent_guid.is_zero())
                    bag.bag_guid = n.parent_guid;
                if (obj_loot_slot == 0u && n.slot_hash != 0u)
                    obj_loot_slot = n.slot_hash;

                LootStack st{};
                st.guid = n.guid;
                st.item_hash = n.item_hash;
                st.category_hash = n.category_hash;
                st.slot_hash = n.slot_hash;
                st.quantity = n.quantity;
                if (n.has_item_max_qty) {
                    st.max_quantity = (n.item_max_qty < 0) ? kUnlimitedCap : n.item_max_qty;
                    if (st.max_quantity >= 0 && st.max_quantity <= 1 &&
                        n.item_hash == Scarlett1021Rvas::kCurrencyCashHash) {
                        st.max_quantity = cfg.vanilla_loot_cash_bag_max;
                    }
                } else {
                    st.max_quantity = resolve_stack_max_quantity(host, n.item_hash, n.slot_hash, cfg);
                }
                st.size_tag_hash = n.size_tag_hash;
                const bool is_stash_bag =
                    (bag_root_node != nullptr && bag_root_node->is_stash_bag_category()) ||
                    n.slot_hash == Scarlett1021Rvas::kStashBagLootSlotHash;
                st.unit_weight =
                    is_stash_bag ? n.stash_unit_weight
                                 : ((n.stash_unit_weight > 0) ? n.stash_unit_weight : 1);
                st.locked_or_equipped = n.is_equipped();
                bag.items.push_back(st);
            }
            if (bag_root_node) {
                apply_node_slot_capacity(host, *bag_root_node, obj_loot_slot, cfg, bag);
                if (bag_root_node->is_equipped()) {
                    bag.locked_or_equipped = true;
                    bag.lock_reason = "equipped";
                } else if (bag.bag_guid == bag_root_node->guid &&
                           bag.items.size() != bag_root_node->child_count) {
                    bag.locked_or_equipped = true;
                    bag.lock_reason = (excluded_children > 0u) ? "excluded_child" : "incomplete_scan";
                }
            } else if (obj_loot_slot == Scarlett1021Rvas::kStashBagLootSlotHash) {
                apply_vanilla_stash_bag_capacity(cfg, bag);
            }
        } else {
            const bool is_stash_cat =
                item_h32 != 0u &&
                static_cast<uint32_t>(inv_natives::get_item_category(host, item_h32)) ==
                    Scarlett1021Rvas::kStashBagCategoryHash;
            for (int32_t root_slot = 0; root_slot <= 12; ++root_slot) {
                Guid16 root_guid{};
                if (!inv_natives::find_root_guid_at_slot(host, obj_inv_id, root_slot, root_guid))
                    continue;
                InvItemRecord128 root_rec{};
                if (!inv_natives::get_inventory_item(host, obj_inv_id, root_guid, root_rec))
                    continue;
                if (bag.bag_guid.is_zero())
                    bag.bag_guid = root_guid;
                collect_bag_children(host, engine, obj_inv_id, root_guid, root_rec.child_count(),
                                     cfg, is_stash_cat, bag.items);
            }
            bool has_loot_slot = is_stash_cat;
            for (const auto& st : bag.items) {
                if (st.slot_hash == Scarlett1021Rvas::kStashBagLootSlotHash) {
                    has_loot_slot = true;
                    break;
                }
            }
            if (has_loot_slot)
                apply_vanilla_stash_bag_capacity(cfg, bag);
        }

        if (!bag.items.empty() || explicit_model || explicit_item) {
            snap.bags.push_back(std::move(bag));
            added_as_obj_inv = true;
        }
    }

    // Otherwise check GlobalECS_G22 leftover loot cash on the attached object.
    int32_t cash = 0;
    if (!added_as_obj_inv) {
        cash = inv_natives::get_leftover_loot_cash(host, obj);
        if (cash > 0) {
            TrunkBag bag{};
            bag.bag_index = static_cast<uint32_t>(snap.bags.size());
            bag.storage_kind = BagStorageKind::AttachedObjectLootCash;
            bag.entity_lo = obj.lo;
            bag.entity_hi = obj.hi;
            bag.bag_item_hash = item_h32 != 0u ? item_h32 : static_cast<uint32_t>(model_h64 & 0xFFFFFFFFu);
            bag.model_hash64 = model_h64;
            bag.loot_cash = static_cast<int64_t>(cash);
            bag.max_loot_cash = cfg.vanilla_loot_cash_bag_max;
            snap.bags.push_back(std::move(bag));
        }
    }

    if (collect_diagnostics && snap.diagnostic_lines.size() < 96u) {
        uint32_t carry_state = 0u;
        vise::NativeCall st_call{};
        st_call.push_handle(obj);
        if (host.invoke_native(vise::natives::ENTITY::GET_CARRIABLE_ENTITY_STATE, st_call) == VISE_OK)
            carry_state = st_call.return_u32();

        char dline[240]{};
        std::snprintf(dline, sizeof(dline),
                      "  [AttachedObj #%u] model=0x%016llX item=0x%08X can_inv=%s inv=0x%08X "
                      "cash=$%d carry_state=0x%08X",
                      snap.attached_objects_found,
                      static_cast<unsigned long long>(model_h64), item_h32,
                      inv_natives::can_object_have_inventory(host, obj) ? "yes" : "no",
                      static_cast<unsigned>(obj_inv_id), cash, carry_state);
        snap.diagnostic_lines.emplace_back(dline);
    }
}

void append_carriables(vise::Host host, vise::NativeHandle parent,
                        std::vector<vise::NativeHandle>& attached)
{
    // GET_INDEXED_ITEM_IN_ITEMSET returns a scrItem, not an entity handle.
    {
        ScopedItemSet itemset(host);
        if (itemset.valid()) {
            vise::NativeCall find_call{};
            find_call.push_handle(parent);
            find_call.push_i32(itemset.id());
            if (host.invoke_native(vise::natives::PED::FIND_ALL_ATTACHED_CARRIABLE_ENTITIES,
                                   find_call) == VISE_OK) {
                vise::NativeCall size_call{};
                size_call.push_i32(itemset.id());
                if (host.invoke_native(vise::natives::ITEMSETS::GET_ITEMSET_SIZE, size_call) ==
                    VISE_OK) {
                    const int32_t count = size_call.return_i32();
                    const int32_t limit = std::min(std::max(count, 0), kMaxAttachedCarriables);
                    for (int32_t i = 0; i < limit; ++i) {
                        vise::NativeCall get_call{};
                        get_call.push_i32(i);
                        get_call.push_i32(itemset.id());
                        if (host.invoke_native(vise::natives::ITEMSETS::GET_INDEXED_ITEM_IN_ITEMSET,
                                               get_call) != VISE_OK) {
                            continue;
                        }
                        const uint64_t scr_item = get_call.return_u64();
                        if (scr_item == 0u)
                            continue;
                        vise::NativeCall valid_item{};
                        valid_item.push_u64(scr_item);
                        if (host.invoke_native(vise::natives::MISC::_DOES_ITEM_HAVE_VALID_BASE,
                                               valid_item) != VISE_OK ||
                            !valid_item.return_bool()) {
                            continue;
                        }
                        vise::NativeCall ent_call{};
                        ent_call.push_u64(scr_item);
                        if (host.invoke_native(vise::natives::MISC::_GET_ENTITY_FROM_ITEM,
                                               ent_call) != VISE_OK) {
                            continue;
                        }
                        const vise::NativeHandle obj = ent_call.return_handle();
                        if (!obj.valid() || obj == parent)
                            continue;
                        attached.push_back(obj);
                    }
                }
            }
        }
    }
}

// Resolve only a stash attached to the local player or an equipped stash container.
// Never treat loose pocket items, inactive stash bags or other peds as donors.
void scan_carried_stash(vise::Host host, ScarlettInventoryEngine& engine,
                        VehicleTrunkSnapshot& snap, const Config& cfg,
                        bool collect_diagnostics)
{
    if (snap.bags.empty() || !cfg.category_top_up || is_player_in_any_vehicle(host))
        return;
    const vise::game::NativeInvoker inv(host);
    const auto ped = vise::game::Player::local(inv).ped_handle();
    if (!ped.valid() || !entity_exists(host, ped))
        return;
    const int32_t player_id = inv_natives::get_inventory_id_from_ped(host, ped);
    std::vector<vise::NativeHandle> attached;
    (void)inv_natives::get_all_attached_entities(host, ped, attached);
    append_carriables(host, ped, attached);
    std::set<std::pair<uint64_t, uint64_t>> seen;
    std::set<uint32_t> attached_hashes;
    std::vector<TrunkBag> candidates;
    auto push_unique_candidate = [&](TrunkBag&& candidate) {
        for (const auto& existing : candidates) {
            const bool same_guid = !candidate.bag_guid.is_zero() && existing.bag_guid == candidate.bag_guid &&
                                   existing.content_inv_id == candidate.content_inv_id;
            const bool same_ent = candidate.entity_lo != 0u && existing.entity_lo == candidate.entity_lo &&
                                  existing.entity_hi == candidate.entity_hi;
            if (same_guid || same_ent)
                return;
        }
        candidates.push_back(std::move(candidate));
    };

    for (const auto& obj : attached) {
        if (!obj.valid() || obj == ped || obj == snap.vehicle || !seen.emplace(obj.lo, obj.hi).second ||
            !entity_exists(host, obj))
            continue;
        const uint32_t item = object_item_hash(host, obj);
        if (!item || is_excluded_item_or_slot(item, 0u, cfg))
            continue;
        attached_hashes.insert(item);
        if (static_cast<uint32_t>(inv_natives::get_item_category(host, item)) !=
                Scarlett1021Rvas::kStashBagCategoryHash && !contains_u32(cfg.bag_item_hashes, item))
            continue;
        VehicleTrunkSnapshot held{};
        inspect_candidate_object(host, engine, held, cfg, obj, -1, false);
        for (auto& bag : held.bags) {
            if (bag.is_empty())
                continue;
            if (bag.storage_kind != BagStorageKind::AttachedObjectLootCash) {
                if (bag.content_inv_id == player_id || !bag.per_category ||
                    std::any_of(bag.items.begin(), bag.items.end(), [](const LootStack& stack) {
                        return stack.slot_hash != Scarlett1021Rvas::kStashBagLootSlotHash;
                    }))
                    continue;
            }
            push_unique_candidate(std::move(bag));
        }
    }

    std::vector<RawInventoryNode> nodes;
    if (engine.read_inventory_tree(player_id, nodes, 512u, 6u, true)) {
        if (collect_diagnostics && nodes.size() >= 512u) {
            snap.diagnostic_lines.emplace_back(
                "  [CarriedScan] Warning: player inventory tree reached 512-node cap");
        }
        std::vector<bool> under_trunk(nodes.size(), false);
        std::vector<TrunkBag> equipped_candidates;
        std::vector<TrunkBag> attached_hash_candidates;
        for (std::size_t i = 0; i < nodes.size(); ++i) {
            const auto& node = nodes[i];
            const auto parent = static_cast<std::size_t>(node.parent_node_index);
            under_trunk[i] = node.slot_hash == Scarlett1021Rvas::kSlotIdTrunk ||
                             (parent < i && under_trunk[parent]);
            if (under_trunk[i] || !node.is_stash_bag_category() || node.guid.is_zero() ||
                (!node.is_equipped() && !attached_hashes.contains(node.item_hash)) ||
                is_excluded_item_or_slot(node.item_hash, node.slot_hash, cfg))
                continue;
            TrunkBag bag{};
            bag.bag_guid = node.guid;
            bag.content_inv_id = player_id;
            bag.owner_inv_id = player_id;
            bag.bag_item_hash = node.item_hash;
            bag.bag_slot_hash = node.slot_hash;
            apply_vanilla_stash_bag_capacity(cfg, bag);
            for (const auto& child : nodes) {
                if (child.parent_node_index != static_cast<int32_t>(i) ||
                    child.slot_hash != Scarlett1021Rvas::kStashBagLootSlotHash ||
                    child.child_count || !child.item_hash || child.guid.is_zero() ||
                    child.quantity <= 0 || is_excluded_item_or_slot(child.item_hash, child.slot_hash, cfg))
                    continue;
                bag.items.push_back(read_loot_stack(host, node, child, cfg));
            }
            if (!bag.items.empty()) {
                if (node.is_equipped())
                    equipped_candidates.push_back(std::move(bag));
                else
                    attached_hash_candidates.push_back(std::move(bag));
            }
        }
        // Prefer explicitly equipped stash bags so an unequipped spare of the same
        // item_hash in the player's inventory never creates false ambiguity.
        auto& chosen = !equipped_candidates.empty() ? equipped_candidates : attached_hash_candidates;
        for (auto& bag : chosen)
            push_unique_candidate(std::move(bag));
    }

    // Ambiguous identity or a duplicate trunk record is never a safe source.
    if (candidates.size() != 1u) {
        if (collect_diagnostics) {
            snap.diagnostic_lines.emplace_back("  Carried stash candidates: " +
                std::to_string(candidates.size()) + " (skipped), attached entities: " +
                std::to_string(seen.size()));
        }
        return;
    }
    auto& bag = candidates.front();
    for (const auto& trunk : snap.bags) {
        if ((!bag.bag_guid.is_zero() && bag.bag_guid == trunk.bag_guid) ||
            (bag.entity_lo && bag.entity_lo == trunk.entity_lo && bag.entity_hi == trunk.entity_hi))
            return;
    }
    bag.carried = true;
    bag.bag_index = static_cast<uint32_t>(snap.bags.size());
    snap.bags.push_back(std::move(bag));
}

void scan_attached_carriable_objects(vise::Host host,
                                     ScarlettInventoryEngine& engine,
                                     VehicleTrunkSnapshot& snap,
                                     const Config& cfg,
                                     bool collect_diagnostics)
{
    std::set<std::pair<uint64_t, uint64_t>> seen_entities;
    bool has_veh_pos = false;
    const vise::Vec3 veh_pos = entity_coords(host, snap.vehicle, &has_veh_pos);

    // Source 1: Official 1.0.2.1 ENTITY::_GET_ALL_ATTACHED_ENTITIES (0x2FAA28C16C830F1C, h->u64)
    // returning a RAGE9 YscArray<Entity> of every entity attached to this vehicle.
    {
        std::vector<vise::NativeHandle> attached;
        uint32_t arr_cnt = 0u, arr_cap = 0u, arr_esize = 0u;
        const uint64_t raw_ret = inv_natives::get_all_attached_entities(
            host, snap.vehicle, attached, &arr_cnt, &arr_cap, &arr_esize);
        if (collect_diagnostics) {
            char line[200]{};
            std::snprintf(line, sizeof(line),
                          "  [VehAttachedRaw] ret=0x%016llX hdr=(cnt=%u cap=%u esize=%u) unpacked=%zu",
                          static_cast<unsigned long long>(raw_ret), arr_cnt, arr_cap, arr_esize,
                          attached.size());
            snap.diagnostic_lines.emplace_back(line);
        }
        for (const auto& obj : attached) {
            if (!obj.valid() || obj == snap.vehicle)
                continue;
            if (!seen_entities.emplace(obj.lo, obj.hi).second)
                continue;
            if (!entity_exists(host, obj))
                continue;
            inspect_candidate_object(host, engine, snap, cfg, obj, -1, collect_diagnostics);
        }
    }

    // Source 2: Carriable entities reported via ItemSet.
    std::vector<vise::NativeHandle> carried;
    append_carriables(host, snap.vehicle, carried);
    for (const auto& obj : carried) {
        if (seen_entities.emplace(obj.lo, obj.hi).second && entity_exists(host, obj))
            inspect_candidate_object(host, engine, snap, cfg, obj, -1, collect_diagnostics);
    }

    // Source 3: Active 0xA3xxxxxx world-object inventories registered in CInventoryManager
    // resolved via INVENTORY::_WORLD_GET_ENTITY_FROM_INVENTORY_ID (zero raw pool / EntityToGuid!).
    if (engine.has_tree_reader()) {
        std::vector<int32_t> obj_inv_ids;
        engine.find_active_object_inventory_ids(obj_inv_ids, 1024u, 64u);
        if (collect_diagnostics && !obj_inv_ids.empty()) {
            char line[128]{};
            std::snprintf(line, sizeof(line),
                          "  [0xA3 Scan] active world-object inventories=%zu", obj_inv_ids.size());
            snap.diagnostic_lines.emplace_back(line);
        }

        for (const int32_t oid : obj_inv_ids) {
            const vise::NativeHandle obj = inv_natives::get_entity_from_inventory_id(host, oid);
            if (!obj.valid() || obj == snap.vehicle || !entity_exists(host, obj))
                continue;

            const bool attached_to_veh = (entity_attached_to(host, obj) == snap.vehicle);
            const bool on_ped = entity_attached_to_any_ped(host, obj);
            bool has_opos = false;
            const vise::Vec3 opos = entity_coords(host, obj, &has_opos);
            const float dist = (has_veh_pos && has_opos) ? vec3_distance(veh_pos, opos) : 999.0f;

            if (collect_diagnostics && (attached_to_veh || dist <= 8.0f) &&
                snap.diagnostic_lines.size() < 96u) {
                char line[220]{};
                std::snprintf(line, sizeof(line),
                              "  [0xA3 Obj] inv=0x%08X model=0x%016llX item=0x%08X dist=%.2fm "
                              "att_veh=%s on_ped=%s cash=$%d",
                              static_cast<unsigned>(oid),
                              static_cast<unsigned long long>(entity_model(host, obj)),
                              object_item_hash(host, obj), static_cast<double>(dist),
                              attached_to_veh ? "yes" : "no", on_ped ? "yes" : "no",
                              inv_natives::get_leftover_loot_cash(host, obj));
                snap.diagnostic_lines.emplace_back(line);
            }

            // Proximity alone cannot distinguish an item on the ground from a
            // stowed bag. Category top-ups require a confirmed vehicle attachment.
            const bool in_trunk_or_bed = !on_ped &&
                (attached_to_veh || (!cfg.category_top_up && dist <= 3.8f));
            if (!in_trunk_or_bed)
                continue;
            if (!seen_entities.emplace(obj.lo, obj.hi).second)
                continue;

            inspect_candidate_object(host, engine, snap, cfg, obj, oid, collect_diagnostics);
        }
    }
}

bool execute_single_item_transfer(vise::Host host,
                                  ScarlettInventoryEngine& engine,
                                  const TransferOp& op) noexcept
{
    if (op.move_quantity <= 0)
        return false;

    // Cross-inventory transfers should always execute atomically in one native call
    // so the destination is never credited without debiting the donor.
    if (op.src_inv_id != op.dst_inv_id)
        return inv_natives::transfer_item_native(host, op);

    // Path 1 (Preferred for same-inventory): Atomic 1.0.2.1 single-TX add+remove.
    if (engine.has_tx_pipeline() && !op.dst_parent_guid.is_zero()) {
        if (engine.submit_transfer_same_inv_tx(op.dst_inv_id, op.item_hash, op.src_item_guid,
                                               op.dst_parent_guid, op.slot_hash,
                                               op.move_quantity)) {
            return true;
        }
        // Fallback to split add+remove TX if the game requires separate commits.
        if (engine.submit_add_item_tx(op.dst_inv_id, op.item_hash, op.move_quantity,
                                      op.dst_parent_guid, op.slot_hash)) {
            bool donor_ok = engine.submit_remove_item_tx(op.src_inv_id, op.item_hash,
                                                         op.src_item_guid, op.move_quantity);
            if (!donor_ok && op.src_qty_after <= 0)
                donor_ok = inv_natives::remove_item_by_guid(host, op.src_inv_id, op.src_item_guid);
            if (!donor_ok && engine.has_direct_qty())
                donor_ok = engine.set_stack_quantity_direct(op.src_inv_id, op.src_item_guid,
                                                            op.src_qty_after);
            if (donor_ok)
                return true;
            // Roll back destination if possible and stop immediately — never fall
            // through to transfer_item_native after a committed destination add.
            bool rolled_back = false;
            if (!op.creates_new_stack && !op.dst_item_guid.is_zero()) {
                rolled_back = engine.submit_remove_item_tx(op.dst_inv_id, op.item_hash,
                                                           op.dst_item_guid, op.move_quantity);
            }
            if (!rolled_back && host) {
                host.log(VISE_LOG_WARN,
                         "trunk_bag_combiner: donor removal failed after destination add TX; "
                         "aborting pass without retry to prevent duplication");
            }
            return false;
        }
    }

    // Path 2: Direct quantity write fallback (only when TX pipeline is unavailable).
    if (!engine.has_tx_pipeline() && !op.creates_new_stack && !op.dst_item_guid.is_zero() &&
        engine.has_direct_qty()) {
        if (engine.set_stack_quantity_direct(op.dst_inv_id, op.dst_item_guid, op.dst_qty_after)) {
            bool donor_ok = false;
            if (op.src_qty_after <= 0) {
                donor_ok = inv_natives::remove_item_by_guid(host, op.src_inv_id, op.src_item_guid);
                if (!donor_ok)
                    donor_ok = engine.set_stack_quantity_direct(op.src_inv_id, op.src_item_guid, 0);
            } else {
                donor_ok = engine.set_stack_quantity_direct(op.src_inv_id, op.src_item_guid,
                                                            op.src_qty_after);
            }

            if (donor_ok)
                return true;

            // Roll back destination stack and abort without falling through to native transfer.
            (void)engine.set_stack_quantity_direct(op.dst_inv_id, op.dst_item_guid, op.dst_qty_before);
            return false;
        }
    }

    // Path 3: Script native transfer fallback.
    return inv_natives::transfer_item_native(host, op);
}

bool try_remove_empty_bag(vise::Host host,
                          ScarlettInventoryEngine& engine,
                          const BagRemovalOp& rem,
                          bool& out_still_pending) noexcept
{
    out_still_pending = false;

    if (rem.storage_kind == BagStorageKind::AttachedObjectLootCash) {
        vise::NativeHandle ent{rem.entity_lo, rem.entity_hi};
        return inv_natives::delete_carriable_entity(host, ent);
    }

    // Confirm the inventory container has zero children before deleting it.
    if (engine.has_tree_reader()) {
        std::vector<RawInventoryNode> live;
        if (!engine.read_inventory_subtree_by_guid(rem.owner_inv_id, rem.bag_guid, live, 1u, 0u)) {
            out_still_pending = true;
            return false;
        }
        if (!live.empty() && live.front().child_count != 0u) {
            out_still_pending = true;
            return false;
        }
        if (live.empty()) {
            if (rem.storage_kind == BagStorageKind::VehicleInventoryContainer)
                return true;
            vise::NativeHandle ent{rem.entity_lo, rem.entity_hi};
            if (!entity_exists(host, ent))
                return true;
            return inv_natives::delete_carriable_entity(host, ent);
        }
    } else {
        // Native-only fallback: verify emptiness via INVENTORY_GET_INVENTORY_ITEM.
        InvItemRecord128 rec{};
        if (inv_natives::get_inventory_item(host, rem.owner_inv_id, rem.bag_guid, rec)) {
            if (rec.child_count() != 0u) {
                out_still_pending = true;
                return false;
            }
        } else if (rem.storage_kind == BagStorageKind::AttachedObjectInventory) {
            vise::NativeHandle ent{rem.entity_lo, rem.entity_hi};
            if (!entity_exists(host, ent))
                return true;
            return inv_natives::delete_carriable_entity(host, ent);
        } else {
            return false;
        }
    }

    if (rem.storage_kind == BagStorageKind::VehicleInventoryContainer) {
        bool removed = false;
        if (engine.has_tx_pipeline() && rem.bag_item_hash != 0u) {
            removed = engine.submit_remove_item_tx(rem.owner_inv_id, rem.bag_item_hash,
                                                   rem.bag_guid, 1);
        }
        if (!removed)
            removed = inv_natives::remove_item_by_guid(host, rem.owner_inv_id, rem.bag_guid);
        // A transaction ID only confirms submission. Re-check live tree; if the
        // container is still present right now, mark pending so a later tick can confirm.
        if (engine.has_tree_reader()) {
            std::vector<RawInventoryNode> check_nodes;
            if (engine.read_inventory_subtree_by_guid(rem.owner_inv_id, rem.bag_guid,
                                                      check_nodes, 1u, 0u) &&
                check_nodes.empty()) {
                return true;
            }
            out_still_pending = true;
            return false;
        }
        return removed;
    }

    vise::NativeHandle ent{rem.entity_lo, rem.entity_hi};
    return inv_natives::delete_carriable_entity(host, ent);
}

bool execute_single_cash_transfer(vise::Host host, const CashTransferOp& op) noexcept
{
    if (op.move_cash <= 0 || op.dst_cash_after > INT32_MAX || op.src_cash_after < 0)
        return false;
    const vise::NativeHandle src{op.src_entity_lo, op.src_entity_hi};
    const vise::NativeHandle dst{op.dst_entity_lo, op.dst_entity_hi};
    const int32_t dst_before = inv_natives::get_leftover_loot_cash(host, dst);
    if (dst_before != op.dst_cash_after - op.move_cash ||
        inv_natives::get_leftover_loot_cash(host, src) != op.src_cash_after + op.move_cash)
        return false;
    if (!inv_natives::set_leftover_loot_cash(host, dst, static_cast<int32_t>(op.dst_cash_after)))
        return false;
    if (!inv_natives::set_leftover_loot_cash(host, src, static_cast<int32_t>(op.src_cash_after))) {
        // Roll back destination cash on donor write failure.
        (void)inv_natives::set_leftover_loot_cash(host, dst, dst_before);
        return false;
    }
    return true;
}

} // namespace

bool is_gameplay_ready(vise::Host host) noexcept
{
    if (!host || !host.has_natives())
        return false;

    if (invoke_bool_noargs(host, vise::natives::DLC::GET_IS_LOADING_SCREEN_ACTIVE, false))
        return false;
    if (invoke_bool_noargs(host, vise::natives::DLC::GET_IS_INITIAL_LOADING_SCREEN_ACTIVE, false))
        return false;
    if (invoke_bool_noargs(host, vise::natives::STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS, false))
        return false;
    if (invoke_bool_noargs(host, vise::natives::ANIMSCENE::_IS_CUTSCENE_PLAYING, false))
        return false;

    vise::NativeCall playing_call{};
    playing_call.push_i32(0);
    if (host.invoke_native(vise::natives::PLAYER::IS_PLAYER_PLAYING, playing_call) != VISE_OK ||
        !playing_call.return_bool()) {
        return false;
    }

    vise::NativeCall ped_call{};
    if (host.invoke_native(vise::natives::PLAYER::PLAYER_PED_ID, ped_call) != VISE_OK)
        return false;
    const auto ped = ped_call.return_handle();
    return ped.valid() && entity_exists(host, ped);
}

bool is_player_in_any_vehicle(vise::Host host) noexcept
{
    if (!host || !host.has_natives())
        return false;
    vise::NativeCall ped_call{};
    if (host.invoke_native(vise::natives::PLAYER::PLAYER_PED_ID, ped_call) != VISE_OK)
        return false;
    const auto ped = ped_call.return_handle();
    if (!ped.valid())
        return false;
    vise::NativeCall in_veh_call{};
    in_veh_call.push_handle(ped);
    in_veh_call.push_bool(false);
    return host.invoke_native(vise::natives::PED::IS_PED_IN_ANY_VEHICLE, in_veh_call) == VISE_OK &&
           in_veh_call.return_bool();
}

vise::NativeHandle find_player_trunk_vehicle(vise::Host host,
                                             const Config& cfg,
                                             float* out_distance) noexcept
{
    if (out_distance)
        *out_distance = 0.0f;
    if (!host || !host.has_natives())
        return {};

    const vise::game::NativeInvoker inv(host);
    const auto player = vise::game::Player::local(inv);
    const auto ped = player.ped_handle();
    if (!ped.valid() || !entity_exists(host, ped))
        return {};

    bool has_ped_pos = false;
    const vise::Vec3 ped_pos = entity_coords(host, ped, &has_ped_pos);
    if (!has_ped_pos)
        return {};

    // 1. If the player is currently inside/using a vehicle, return it immediately.
    const auto cur_veh = player.current_vehicle(false).handle();
    if (cur_veh.valid() && entity_exists(host, cur_veh)) {
        if (out_distance)
            *out_distance = 0.0f;
        return cur_veh;
    }

    vise::NativeHandle best_veh{};
    float best_dist = cfg.max_vehicle_distance_m;
    bool found = false;

    const auto consider_candidate = [&](vise::NativeHandle candidate) noexcept {
        if (!candidate.valid() || !entity_exists(host, candidate))
            return;
        bool has_vpos = false;
        const vise::Vec3 vpos = entity_coords(host, candidate, &has_vpos);
        if (!has_vpos)
            return;
        const float dist = vec3_distance(ped_pos, vpos);
        if (std::isfinite(dist) && dist <= cfg.max_vehicle_distance_m &&
            (!found || dist < best_dist)) {
            best_veh = candidate;
            best_dist = dist;
            found = true;
        }
    };

    // 2. Player's last vehicle or vehicle currently being entered (pure script natives).
    vise::NativeCall last_call{};
    if (host.invoke_native(vise::natives::PLAYER::GET_PLAYERS_LAST_VEHICLE, last_call) == VISE_OK)
        consider_candidate(last_call.return_handle());

    vise::NativeCall entering_call{};
    entering_call.push_handle(ped);
    entering_call.push_bool(false);
    if (host.invoke_native(vise::natives::PED::GET_VEHICLE_PED_IS_ENTERING, entering_call) == VISE_OK)
        consider_candidate(entering_call.return_handle());

    // 3. Nearest vehicle via VEHICLE::GET_CLOSEST_VEHICLE (guarded by VISE vehicle_fit_guard;
    //    avoids VISE::_POOL_FIND_NEAREST -> EntityToGuid assertions on raw pool slots).
    consider_candidate(closest_vehicle_native(host, ped_pos, cfg.max_vehicle_distance_m, 70));
    if (!found)
        consider_candidate(closest_vehicle_native(host, ped_pos, cfg.max_vehicle_distance_m, 127));

    if (found) {
        if (out_distance)
            *out_distance = best_dist;
        return best_veh;
    }
    return {};
}

VehicleTrunkSnapshot scan_vehicle_trunk(vise::Host host,
                                        ScarlettInventoryEngine& engine,
                                        vise::NativeHandle vehicle,
                                        const Config& cfg,
                                        bool collect_diagnostics,
                                        bool include_carried)
{
    VehicleTrunkSnapshot snap{};
    if (!host || !vehicle.valid() || !entity_exists(host, vehicle))
        return snap;

    snap.vehicle_valid = true;
    snap.vehicle = vehicle;
    snap.vehicle_model_hash64 = entity_model(host, vehicle);
    snap.boot_door_angle = boot_door_angle_ratio(host, vehicle);
    snap.can_have_inventory = inv_natives::can_vehicle_have_inventory(host, vehicle);
    if (snap.can_have_inventory) {
        const int32_t id = inv_natives::get_inventory_id_from_vehicle(host, vehicle);
        if (inv_natives::is_inventory_valid(host, id))
            snap.vehicle_inv_id = id;
    }

    scan_vehicle_inventory_containers(host, engine, snap, cfg, collect_diagnostics);
    scan_attached_carriable_objects(host, engine, snap, cfg, collect_diagnostics);

    snap.fingerprint = compute_trunk_fingerprint(snap.bags);
    if (include_carried)
        scan_carried_stash(host, engine, snap, cfg, collect_diagnostics);
    return snap;
}

void confirm_or_retry_removals(vise::Host host,
                               ScarlettInventoryEngine& engine,
                               std::vector<BagRemovalOp>& pending,
                               uint32_t& out_newly_freed) noexcept
{
    out_newly_freed = 0u;
    std::vector<BagRemovalOp> remaining;
    for (const auto& rem : pending) {
        bool still_pending = false;
        if (try_remove_empty_bag(host, engine, rem, still_pending)) {
            ++out_newly_freed;
        } else if (still_pending) {
            try {
                remaining.push_back(rem);
            } catch (...) {
            }
        }
    }
    pending = std::move(remaining);
}

ExecutionReport execute_merge_plan(vise::Host host,
                                   ScarlettInventoryEngine& engine,
                                   const VehicleTrunkSnapshot& snap,
                                   const MergePlan& plan,
                                   const Config& cfg)
{
    ExecutionReport report{};
    report.dry_run = cfg.dry_run;
    report.vehicle_inv_id = snap.vehicle_inv_id;
    report.bags_before = plan.bags_before;
    report.bags_after = plan.bags_before;
    report.has_carried = std::any_of(snap.bags.begin(), snap.bags.end(),
                                     [](const TrunkBag& b) { return b.carried; });

    if (!plan.valid) {
        report.ok = false;
        report.summary = plan.reason;
        return report;
    }
    if (!plan.has_work) {
        report.ok = true;
        report.summary = "No compatible loot fits in the available trunk bags";
        return report;
    }

    if (cfg.dry_run) {
        report.ok = true;
        report.bags_freed = plan.bags_freed;
        report.bags_after = plan.bags_after;
        report.transfers_applied =
            static_cast<uint32_t>(plan.item_transfers.size() + plan.cash_transfers.size());
        report.units_moved = plan.total_units_moved;
        report.carried_units_moved = plan.carried_units_moved;
        report.cash_moved = plan.total_cash_moved;
        report.carried_cash_moved = plan.carried_cash_moved;
        char buf[160]{};
        std::snprintf(buf, sizeof(buf),
                      "[DRY RUN] Would combine %u -> %u bags (%u slot(s) freed, %lld items, $%lld)",
                      report.bags_before, report.bags_after, report.bags_freed,
                      static_cast<long long>(report.units_moved),
                      static_cast<long long>(report.cash_moved));
        report.summary = buf;
        return report;
    }

    for (const auto& op : plan.item_transfers) {
        const auto& src = snap.bags.at(op.src_bag_index);
        // A cross-inventory move must succeed as one native transfer. Never
        // credit the trunk separately from debiting the player's stash.
        const bool native_move = src.carried || (src.per_category &&
            (op.src_inv_id != op.dst_inv_id || op.creates_new_stack || op.dst_item_guid.is_zero()));
        const bool moved = native_move
            ? inv_natives::transfer_item_native(host, op)
            : execute_single_item_transfer(host, engine, op);
        if (moved) {
            if (src.carried)
                report.carried_units_moved += op.move_quantity;
            ++report.transfers_applied;
            report.units_moved += op.move_quantity;
        } else {
            // Subsequent moves assume this one succeeded. Do not submit them
            // against a stale inventory snapshot or retry a failed native.
            ++report.transfers_failed;
            char error[196]{};
            std::snprintf(error, sizeof(error),
                          "trunk_bag_combiner: stopped at bag #%u -> #%u item=0x%08X "
                          "slot=0x%08X amount=%lld via %s",
                          op.src_bag_index, op.dst_bag_index, op.item_hash, op.slot_hash,
                          static_cast<long long>(op.move_quantity), native_move ? "native" : "inventory");
            host.log(VISE_LOG_WARN, error);
            break;
        }
    }

    for (const auto& op : plan.cash_transfers) {
        if (report.transfers_failed != 0u)
            break;
        if (execute_single_cash_transfer(host, op)) {
            const bool from_carried = op.src_bag_index < snap.bags.size() &&
                                      snap.bags[op.src_bag_index].carried;
            if (from_carried)
                report.carried_cash_moved += op.move_cash;
            ++report.transfers_applied;
            report.cash_moved += op.move_cash;
        } else {
            ++report.transfers_failed;
            char error[160]{};
            std::snprintf(error, sizeof(error),
                          "trunk_bag_combiner: cash transfer stopped at bag #%u -> #%u amount=$%lld",
                          op.src_bag_index, op.dst_bag_index, static_cast<long long>(op.move_cash));
            host.log(VISE_LOG_WARN, error);
        }
    }

    // Only delete emptied donor bags when every transfer succeeded cleanly.
    if (cfg.remove_empty_bags && report.transfers_failed == 0u) {
        for (const auto& rem : plan.bags_to_remove) {
            bool still_pending = false;
            if (try_remove_empty_bag(host, engine, rem, still_pending)) {
                ++report.bags_freed;
            } else {
                ++report.removals_unconfirmed;
                if (still_pending)
                    report.pending_removals.push_back(rem);
            }
        }
    }

    report.bags_after = report.bags_before - report.bags_freed;
    report.ok = (report.transfers_failed == 0u && report.removals_unconfirmed == 0u);

    char buf[192]{};
    if (report.ok) {
        if (report.cash_moved > 0 && report.units_moved > 0) {
            std::snprintf(buf, sizeof(buf),
                          "Combined %u -> %u bags (%u slot(s) freed, %lld items, $%lld packed)",
                          report.bags_before, report.bags_after, report.bags_freed,
                          static_cast<long long>(report.units_moved),
                          static_cast<long long>(report.cash_moved));
        } else if (report.cash_moved > 0) {
            std::snprintf(buf, sizeof(buf),
                          "Combined %u -> %u bags (%u slot(s) freed, $%lld packed)",
                          report.bags_before, report.bags_after, report.bags_freed,
                          static_cast<long long>(report.cash_moved));
        } else {
            std::snprintf(buf, sizeof(buf),
                          "Combined %u -> %u bags (%u slot(s) freed, %lld item(s) packed)",
                          report.bags_before, report.bags_after, report.bags_freed,
                          static_cast<long long>(report.units_moved));
        }
    } else if (report.removals_unconfirmed > 0u) {
        std::snprintf(buf, sizeof(buf),
                      "Loot packed (%lld items, $%lld). Slots freed: %u confirmed, %u unconfirmed.",
                      static_cast<long long>(report.units_moved),
                      static_cast<long long>(report.cash_moved),
                      report.bags_freed, report.removals_unconfirmed);
    } else {
        std::snprintf(buf, sizeof(buf),
                      "Combine stopped: %u applied, %u failed (bag cleanup skipped)",
                      report.transfers_applied, report.transfers_failed);
    }
    report.summary = buf;
    return report;
}

std::string format_inspect_report(const VehicleTrunkSnapshot& snap,
                                  const MergePlan& preview,
                                  const Config& cfg)
{
    std::ostringstream ss;
    if (!snap.vehicle_valid) {
        ss << "[TrunkCombiner] Inspect: No vehicle found within range.";
        return ss.str();
    }

    char head[240]{};
    std::snprintf(head, sizeof(head),
                  "[TrunkCombiner] Inspect Vehicle model=0x%016llX dist=%.2fm boot=%.2f "
                  "can_inv=%s inv_id=0x%08X roots=%u tree_nodes=%zu attached=%u bags=%u",
                  static_cast<unsigned long long>(snap.vehicle_model_hash64),
                  static_cast<double>(snap.distance_to_player),
                  static_cast<double>(snap.boot_door_angle),
                  snap.can_have_inventory ? "yes" : "no",
                  static_cast<unsigned>(snap.vehicle_inv_id),
                  snap.root_containers_found, snap.raw_vehicle_tree.size(),
                  snap.attached_objects_found, preview.bags_before);
    ss << head << "\n";

    // Dump trunk-relevant 1.0.2.1 vehicle CInventory tree nodes (skipping unrelated vehicle parts
    // when SLOTID_TRUNK is present) along with binary-verified SlotDef & CapEntry metadata.
    const std::size_t tree_n = snap.raw_vehicle_tree.size();
    std::vector<bool> under_trunk(tree_n, false);
    bool has_trunk = false;
    for (std::size_t i = 0u; i < tree_n; ++i) {
        const auto& n = snap.raw_vehicle_tree[i];
        const bool p_in = (n.parent_node_index >= 0 &&
                           static_cast<std::size_t>(n.parent_node_index) < i &&
                           under_trunk[static_cast<std::size_t>(n.parent_node_index)]);
        if (n.slot_hash == Scarlett1021Rvas::kSlotIdTrunk) {
            has_trunk = true;
            under_trunk[i] = true;
        } else if (p_in) {
            under_trunk[i] = true;
        }
    }

    uint32_t tree_printed = 0u;
    for (std::size_t i = 0u; i < tree_n && tree_printed < 64u; ++i) {
        const auto& n = snap.raw_vehicle_tree[i];
        if (has_trunk && n.depth > 0u && !under_trunk[i] && !n.is_stash_bag_category())
            continue;
        char tline[360]{};
        std::snprintf(tline, sizeof(tline),
                      "  [VehTree #%zu] d=%u p=%d item=0x%08X cat=0x%08X slot=0x%08X qty=%lld ch=%u "
                      "wt=%lld(tag=0x%08X) item_max=%lld(ok=%s)%s",
                      i, n.depth, n.parent_node_index, n.item_hash, n.category_hash,
                      n.slot_hash, static_cast<long long>(n.quantity), n.child_count,
                      static_cast<long long>(n.stash_unit_weight), n.size_tag_hash,
                      static_cast<long long>(n.item_max_qty), n.has_item_max_qty ? "y" : "n",
                      n.is_stash_bag_category() ? " *STASHBAG*" : "");
        ss << tline << "\n";
        ++tree_printed;
    }

    for (const auto& dline : snap.diagnostic_lines)
        ss << dline << "\n";

    for (const auto& bag : snap.bags) {
        char line[320]{};
        std::snprintf(line, sizeof(line),
                      "  Bag #%u [%s] item=0x%08X slot=0x%08X inv=0x%08X stacks=%zu/%u "
                      "units=%lld pts=%lld/%lld cash=$%lld fill=%d%%%s%s%s",
                      bag.bag_index, bag.carried ? "carried" : storage_kind_name(bag.storage_kind),
                      bag.bag_item_hash, bag.bag_slot_hash,
                      static_cast<unsigned>(bag.content_inv_id),
                      bag.items.size(), bag.max_distinct_slots,
                      static_cast<long long>(bag.total_quantity()),
                      static_cast<long long>(bag.effective_weighted_units()),
                      static_cast<long long>(bag.max_total_units),
                      static_cast<long long>(bag.loot_cash),
                      static_cast<int>(bag.fill_ratio() * 100.0 + 0.5),
                      bag.locked_or_equipped ? " [LOCKED" : "",
                      (bag.locked_or_equipped && !bag.lock_reason.empty())
                          ? (": " + bag.lock_reason).c_str()
                          : "",
                      bag.locked_or_equipped ? "]" : "");
        ss << line << "\n";
        if (bag.per_category) {
            ss << "    Capacity is per category. Aggregate fill is for sorting only.\n";
            std::set<uint32_t> seen_cats;
            for (const auto& st : bag.items) {
                if (!seen_cats.insert(st.category_hash).second)
                    continue;
                uint32_t rep_tag = st.size_tag_hash;
                int64_t cat_units = 0;
                for (const auto& s2 : bag.items) {
                    if (s2.category_hash != st.category_hash)
                        continue;
                    cat_units += s2.quantity;
                    if (s2.size_tag_hash == 0x3F31C960u || s2.size_tag_hash == 0x341B1FCCu)
                        rep_tag = s2.size_tag_hash;
                    else if (rep_tag == 0u && s2.size_tag_hash != 0u)
                        rep_tag = s2.size_tag_hash;
                }
                const std::string label = resolve_category_label(st.category_hash, rep_tag, cfg);
                const int64_t used = bag.category_weight(st.category_hash);
                const int64_t rem = bag.remaining_category_weight(st.category_hash);
                const bool full = bag.is_category_full(st.category_hash);
                char cline[220]{};
                if (st.category_hash == 0u) {
                    std::snprintf(cline, sizeof(cline),
                                  "    * %s: %lld item(s), %lld pts (skipped by category mode)",
                                  label.c_str(), static_cast<long long>(cat_units),
                                  static_cast<long long>(used));
                } else if (full) {
                    std::snprintf(cline, sizeof(cline),
                                  "    * %s (0x%08X): %lld/%lld pts (FULL, %lld item(s))",
                                  label.c_str(), st.category_hash,
                                  static_cast<long long>(used),
                                  static_cast<long long>(bag.max_total_units),
                                  static_cast<long long>(cat_units));
                } else {
                    std::snprintf(cline, sizeof(cline),
                                  "    * %s (0x%08X): %lld/%lld pts (%lld pts free, %lld item(s))",
                                  label.c_str(), st.category_hash,
                                  static_cast<long long>(used),
                                  static_cast<long long>(bag.max_total_units),
                                  static_cast<long long>(rem == INT64_MAX ? 0 : rem),
                                  static_cast<long long>(cat_units));
                }
                ss << cline << "\n";
            }
        }
        for (const auto& st : bag.items) {
            char sline[200]{};
            std::snprintf(sline, sizeof(sline),
                          "    - item=0x%08X cat=0x%08X slot=0x%08X qty=%lld max=%lld wt=%lld tag=0x%08X",
                          st.item_hash, st.category_hash, st.slot_hash,
                          static_cast<long long>(st.quantity),
                          static_cast<long long>(st.max_quantity),
                          static_cast<long long>(st.unit_weight),
                          st.size_tag_hash);
            ss << sline << "\n";
        }
    }

    for (const auto& op : preview.item_transfers) {
        ss << "  " << (snap.bags.at(op.src_bag_index).carried ? "Carried" : "Stowed")
           << " #" << op.src_bag_index << " -> #" << op.dst_bag_index
           << " item=0x" << std::hex << op.item_hash << std::dec
           << " move=" << op.move_quantity << " left=" << op.src_qty_after << "\n";
    }
    char tail[192]{};
    std::snprintf(tail, sizeof(tail),
                  "  Preview Plan: valid=%s work=%s transfers=%zu units=%lld cash=$%lld bags_freed=%u (%s)",
                  preview.valid ? "yes" : "no", preview.has_work ? "yes" : "no",
                  preview.item_transfers.size() + preview.cash_transfers.size(),
                  static_cast<long long>(preview.total_units_moved),
                  static_cast<long long>(preview.total_cash_moved),
                  preview.bags_freed, preview.reason.c_str());
    ss << tail;
    return ss.str();
}

} // namespace trunk_combiner

#include "trunk_combiner/combiner_core.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <numeric>
#include <set>
#include <utility>

namespace trunk_combiner {
namespace {

struct GroupKey {
    BagStorageKind kind = BagStorageKind::VehicleInventoryContainer;
    uint32_t variant_hash = 0u;
    bool per_category = false;

    bool operator<(const GroupKey& other) const noexcept
    {
        if (kind != other.kind)
            return static_cast<uint8_t>(kind) < static_cast<uint8_t>(other.kind);
        if (per_category != other.per_category)
            return per_category < other.per_category;
        return variant_hash < other.variant_hash;
    }
};

void fnv1a_mix_bytes(uint64_t& hash, const void* data, std::size_t size) noexcept
{
    const auto* bytes = static_cast<const uint8_t*>(data);
    for (std::size_t i = 0u; i < size; ++i) {
        hash ^= static_cast<uint64_t>(bytes[i]);
        hash *= 1099511628211ull;
    }
}

template <typename T>
void fnv1a_mix(uint64_t& hash, const T& value) noexcept
{
    fnv1a_mix_bytes(hash, &value, sizeof(T));
}

int64_t remaining_bag_units(const TrunkBag& bag, uint32_t category) noexcept
{
    return bag.remaining_category_weight(category);
}

uint32_t active_slot_count(const TrunkBag& bag) noexcept
{
    uint32_t count = 0u;
    for (const auto& st : bag.items) {
        if (st.quantity > 0)
            ++count;
    }
    return count;
}

bool bag_has_free_slot(const TrunkBag& bag) noexcept
{
    if (bag.max_distinct_slots == 0u)
        return true;
    return active_slot_count(bag) < bag.max_distinct_slots;
}

int64_t stack_room_for_existing(const TrunkBag& dst, const LootStack& dst_stack) noexcept
{
    if (dst_stack.locked_or_equipped)
        return 0;

    const int64_t vol_units = remaining_bag_units(dst, dst_stack.category_hash);
    if (dst.max_total_units > 0 && vol_units <= 0)
        return 0;

    int64_t stack_cap_room = 0;
    if (dst_stack.max_quantity == kUnlimitedCap) {
        // GTA VI vanilla unlimited per-stack cap (-1): only allow topping up when the
        // destination bag enforces a verified finite total-units cap AND this item has
        // a positive verified stash weight (never pack unbounded zero-weight items).
        if (dst.max_total_units <= 0 || dst_stack.unit_weight <= 0)
            return 0;
        stack_cap_room = INT64_MAX;
    } else if (dst_stack.max_quantity <= 1 || dst_stack.quantity >= dst_stack.max_quantity) {
        // Never overstack items with unknown max_quantity (0) or non-stackable cap == 1.
        return 0;
    } else {
        stack_cap_room = dst_stack.max_quantity - dst_stack.quantity;
    }

    if (dst_stack.unit_weight <= 0)
        return stack_cap_room;

    const int64_t vol_room =
        (vol_units == INT64_MAX) ? INT64_MAX : (vol_units / dst_stack.unit_weight);
    return std::min(stack_cap_room, vol_room);
}

int64_t stack_room_for_new(const TrunkBag& dst, const LootStack& src_stack) noexcept
{
    if (!bag_has_free_slot(dst))
        return 0;
    const int64_t vol_units = remaining_bag_units(dst, src_stack.category_hash);
    if (dst.max_total_units > 0 && vol_units <= 0)
        return 0;

    // Untagged item (unit_weight <= 0): allow moving only if it carries an explicit finite
    // per-slot cap so unbounded zero-weight items are never packed blindly.
    if (src_stack.unit_weight <= 0)
        return (src_stack.max_quantity > 0) ? src_stack.max_quantity : 0;

    // Refuse to dump stacks into a destination bag when every capacity limit is unknown/absent.
    if (dst.max_total_units <= 0 && dst.max_distinct_slots == 0u && src_stack.max_quantity <= 0)
        return 0;
    const int64_t cap = (src_stack.max_quantity > 0) ? src_stack.max_quantity : src_stack.quantity;
    const int64_t vol_room =
        (vol_units == INT64_MAX) ? INT64_MAX : (vol_units / src_stack.unit_weight);
    return std::min(cap, vol_room);
}

// Only move from a real source stack. A newly allocated destination has no GUID
// until the game accepts the move, so it must never be used as a later donor.
void pack_into(TrunkBag& donor, TrunkBag& dst, bool allow_new,
               std::vector<TransferOp>& ops, std::size_t limit)
{
    if (donor.locked_or_equipped || dst.locked_or_equipped || dst.carried)
        return;
    for (auto& src : donor.items) {
        if (ops.size() >= limit)
            break;
        if (src.quantity <= 0 || src.locked_or_equipped || src.guid.is_zero())
            continue;
        if (dst.per_category && (src.category_hash == 0u || src.unit_weight <= 0 ||
                                 src.max_quantity == 0))
            continue;

        bool has_any_match = false;
        auto match = dst.items.end();
        for (auto it = dst.items.begin(); it != dst.items.end(); ++it) {
            if (it->quantity > 0 && it->item_hash == src.item_hash && it->slot_hash == src.slot_hash) {
                has_any_match = true;
                if (!it->locked_or_equipped && match == dst.items.end())
                    match = it;
            }
        }
        // Never create a duplicate stack when a locked matching stack already occupies the slot.
        if (has_any_match && match == dst.items.end())
            continue;
        const bool create = !has_any_match;
        if (create && !allow_new)
            continue;
        if (!create && dst.per_category &&
            (match->category_hash != src.category_hash || match->unit_weight != src.unit_weight))
            continue;
        int64_t room = create ? stack_room_for_new(dst, src) : stack_room_for_existing(dst, *match);
        if (!create && match->max_quantity > 0) {
            // Duplicate records share one per-item slot limit, including locked records.
            int64_t pair_room = match->max_quantity - match->quantity;
            for (const auto& other : dst.items) {
                if (&other != &*match && other.quantity > 0 &&
                    other.item_hash == src.item_hash && other.slot_hash == src.slot_hash)
                    pair_room -= other.quantity;
            }
            room = std::min(room, pair_room);
        }
        const int64_t move = std::min(src.quantity, room);
        if (move <= 0)
            continue;

        TransferOp op{};
        op.src_bag_index = donor.bag_index;
        op.dst_bag_index = dst.bag_index;
        op.src_inv_id = donor.content_inv_id;
        op.dst_inv_id = dst.content_inv_id;
        op.src_item_guid = src.guid;
        op.dst_parent_guid = dst.bag_guid;
        op.item_hash = src.item_hash;
        op.slot_hash = src.slot_hash;
        op.move_quantity = move;
        op.src_qty_before = src.quantity;
        op.creates_new_stack = create;
        if (create) {
            LootStack created = src;
            created.guid = {};
            created.quantity = 0;
            dst.items.push_back(created);
            match = dst.items.end() - 1;
        }
        op.dst_item_guid = match->guid;
        op.dst_qty_before = match->quantity;
        src.quantity -= move;
        match->quantity += move;
        op.src_qty_after = src.quantity;
        op.dst_qty_after = match->quantity;
        ops.push_back(op);
    }
}

void compact_empty_stacks(TrunkBag& bag)
{
    bag.items.erase(
        std::remove_if(bag.items.begin(), bag.items.end(),
                       [](const LootStack& s) { return s.quantity <= 0; }),
        bag.items.end());
}

void plan_loot_cash_group(std::vector<TrunkBag>& sim,
                          const std::vector<std::size_t>& group_indices,
                          const ConsolidationOptions& opts,
                          MergePlan& plan)
{
    // Sort fullest first as destinations; drain from least full first.
    std::vector<std::size_t> order = group_indices;
    std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        if (sim[a].carried != sim[b].carried)
            return !sim[a].carried;
        const double fa = sim[a].fill_ratio();
        const double fb = sim[b].fill_ratio();
        if (fa != fb)
            return fa > fb;
        if (sim[a].loot_cash != sim[b].loot_cash)
            return sim[a].loot_cash > sim[b].loot_cash;
        return sim[a].bag_index < sim[b].bag_index;
    });

    for (std::size_t donor_pos = order.size(); donor_pos-- > 1u;) {
        if (plan.cash_transfers.size() >= opts.max_transfers_per_pass)
            break;
        TrunkBag& donor = sim[order[donor_pos]];
        if (donor.locked_or_equipped || donor.loot_cash <= 0)
            continue;

        for (std::size_t dst_pos = 0u; dst_pos < donor_pos && donor.loot_cash > 0; ++dst_pos) {
            if (plan.cash_transfers.size() >= opts.max_transfers_per_pass)
                break;
            TrunkBag& dst = sim[order[dst_pos]];
            if (dst.carried || dst.locked_or_equipped || dst.max_loot_cash <= 0 || dst.loot_cash >= dst.max_loot_cash)
                continue;

            const int64_t room = dst.max_loot_cash - dst.loot_cash;
            const int64_t move = std::min(donor.loot_cash, room);
            if (move <= 0)
                continue;

            donor.loot_cash -= move;
            dst.loot_cash += move;

            CashTransferOp op{};
            op.src_bag_index = donor.bag_index;
            op.dst_bag_index = dst.bag_index;
            op.src_entity_lo = donor.entity_lo;
            op.src_entity_hi = donor.entity_hi;
            op.dst_entity_lo = dst.entity_lo;
            op.dst_entity_hi = dst.entity_hi;
            op.move_cash = move;
            op.src_cash_after = donor.loot_cash;
            op.dst_cash_after = dst.loot_cash;
            plan.cash_transfers.push_back(op);
            plan.total_cash_moved += move;
            if (donor.carried)
                plan.carried_cash_moved += move;
        }
    }
}

void plan_item_stack_group(std::vector<TrunkBag>& sim,
                           const std::vector<std::size_t>& group_indices,
                           const ConsolidationOptions& opts,
                           MergePlan& plan)
{
    std::vector<std::size_t> order = group_indices;
    std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        if (sim[a].carried != sim[b].carried)
            return !sim[a].carried;
        // Variable-sized bag bin-packing: prefer larger vanilla capacity bags first so
        // smaller bags drain cleanly into larger bags and free maximum trunk slots.
        const int64_t ca = std::max<int64_t>(0, sim[a].max_total_units);
        const int64_t cb = std::max<int64_t>(0, sim[b].max_total_units);
        if (ca != cb)
            return ca > cb;
        const double fa = sim[a].fill_ratio();
        const double fb = sim[b].fill_ratio();
        if (fa != fb)
            return fa > fb;
        const int64_t wa = sim[a].total_weighted_units();
        const int64_t wb = sim[b].total_weighted_units();
        if (wa != wb)
            return wa > wb;
        const int64_t qa = sim[a].total_quantity();
        const int64_t qb = sim[b].total_quantity();
        if (qa != qb)
            return qa > qb;
        return sim[a].bag_index < sim[b].bag_index;
    });

    const auto limit = opts.max_transfers_per_pass;
    if (sim[order.front()].per_category) {
        // Finish each destination before opening the next one. Carried loot gets
        // first use of each bag, then smaller stowed bags fill the remaining room.
        for (std::size_t d = 0; d < order.size() && plan.item_transfers.size() < limit; ++d) {
            auto& dst = sim[order[d]];
            if (dst.carried)
                break;
            for (std::size_t i = order.size(); i-- > d + 1u;) {
                auto& donor = sim[order[i]];
                const auto start = plan.item_transfers.size();
                pack_into(donor, dst, true, plan.item_transfers, limit);
                if (donor.carried) {
                    for (auto j = start; j < plan.item_transfers.size(); ++j)
                        plan.carried_units_moved += plan.item_transfers[j].move_quantity;
                }
            }
        }
        return;
    }

    // Shared-budget containers keep their original two-phase policy.
    for (std::size_t i = order.size(); i-- > 1u;) {
        auto& donor = sim[order[i]];
        for (std::size_t d = 0; d < i && !donor.is_empty(); ++d)
            pack_into(donor, sim[order[d]], false, plan.item_transfers, limit);
    }
    for (std::size_t i = order.size(); i-- > 1u && plan.item_transfers.size() < limit;) {
        if (sim[order[i]].is_empty() || sim[order[i]].locked_or_equipped)
            continue;
        auto trial = sim;
        auto& donor = trial[order[i]];
        std::vector<TransferOp> ops;
        for (std::size_t d = 0; d < i && !donor.is_empty(); ++d)
            pack_into(donor, trial[order[d]], true, ops, limit - plan.item_transfers.size());
        if (!ops.empty() && donor.is_empty()) {
            sim = std::move(trial);
            plan.item_transfers.insert(plan.item_transfers.end(), ops.begin(), ops.end());
        }
    }
}

} // namespace

int64_t vanilla_stash_weight_for_size_tag(uint32_t tag_hash) noexcept
{
    // Binary-verified GTA VI 1.0.2.1 19-tag size-weight table
    // (prog_08D17348 0x0E4D49..0x0E4F7D, const data +0x018B..+0x01D3).
    switch (tag_hash) {
    case 0x58229D71u: return 100;
    case 0xC4836E43u: return 130;
    case 0xA26A31FFu: return 200;
    case 0x3ECCEAC2u: return 400;
    case 0x8D2B51EBu: return 1000;
    case 0x3F31C960u: return 1900;   // Marked Bills ($60/$100/$240) -> 52/bag = 98800 snap
    case 0xA2497C27u: return 2000;
    case 0x341B1FCCu: return 3000;   // Large Marked Bills ($1200) -> 33/bag = 99000 snap
    case 0x57ADE6F1u: return 5000;   // Small Jewelry & Small Narcotics -> 20/bag
    case 0x645834EAu: return 6250;
    case 0xE8B60903u: return 8000;   // Large Narcotics -> 12/bag (96%)
    case 0x3EB51C2Cu: return 8333;
    case 0x244693E3u: return 8500;
    case 0x907E0278u: return 10000;  // Large Jewelry -> 10/bag
    case 0x69C14280u: return 12500;
    case 0x1CCC1B16u: return 15000;
    case 0x598C1565u: return 20000;
    case 0xC53769A2u: return 30000;
    case 0xC656D24Cu: return 100000; // Single full-bag item -> 1/bag
    default:          return 0;
    }
}

Guid16 swap_script_guid_halves(const Guid16& guid) noexcept
{
    Guid16 out{};
    // Verified 1.0.2.1 0x010FF7B0 -> 0x005F0FF0: swaps [0..3]<->[4..7] and [8..11]<->[12..15].
    for (std::size_t i = 0u; i < 4u; ++i) {
        out.bytes[i]       = guid.bytes[i + 4u];
        out.bytes[i + 4u]  = guid.bytes[i];
        out.bytes[i + 8u]  = guid.bytes[i + 12u];
        out.bytes[i + 12u] = guid.bytes[i + 8u];
    }
    return out;
}

const char* storage_kind_name(BagStorageKind kind) noexcept
{
    switch (kind) {
    case BagStorageKind::VehicleInventoryContainer: return "veh_inv_container";
    case BagStorageKind::AttachedObjectInventory:   return "attached_obj_inv";
    case BagStorageKind::AttachedObjectLootCash:    return "attached_obj_cash";
    default:                                        return "unknown";
    }
}

int64_t TrunkBag::total_quantity() const noexcept
{
    int64_t total = 0;
    for (const auto& st : items) {
        if (st.quantity > 0)
            total += st.quantity;
    }
    return total;
}

int64_t TrunkBag::total_weighted_units() const noexcept
{
    int64_t total = 0;
    for (const auto& st : items) {
        if (st.quantity > 0 && st.unit_weight > 0)
            total += st.quantity * st.unit_weight;
    }
    return total;
}

int64_t TrunkBag::category_weight(uint32_t category) const noexcept
{
    int64_t total = 0;
    for (const auto& st : items) {
        if (st.quantity > 0 && st.unit_weight > 0 &&
            (category == 0u || st.category_hash == category || st.category_hash == 0u))
            total += st.quantity * st.unit_weight;
    }
    return total;
}

int64_t TrunkBag::remaining_category_weight(uint32_t category) const noexcept
{
    if (max_total_units <= 0)
        return INT64_MAX;
    const int64_t used = per_category ? category_weight(category) : total_weighted_units();
    if (snap_full_units > 0 && used >= snap_full_units)
        return 0;
    return (used >= max_total_units) ? 0 : (max_total_units - used);
}

bool TrunkBag::is_category_full(uint32_t category) const noexcept
{
    if (max_total_units <= 0)
        return false;
    return remaining_category_weight(category) <= 0;
}

int64_t TrunkBag::effective_weighted_units() const noexcept
{
    const int64_t raw = total_weighted_units();
    if (max_total_units > 0 && snap_full_units > 0 &&
        raw >= snap_full_units && raw < max_total_units) {
        return max_total_units;
    }
    return raw;
}

double TrunkBag::fill_ratio() const noexcept
{
    if (storage_kind == BagStorageKind::AttachedObjectLootCash) {
        if (max_loot_cash <= 0)
            return loot_cash > 0 ? 1.0 : 0.0;
        return std::clamp(static_cast<double>(loot_cash) / static_cast<double>(max_loot_cash),
                          0.0, 1.0);
    }

    if (max_total_units > 0) {
        return std::clamp(static_cast<double>(effective_weighted_units()) /
                              static_cast<double>(max_total_units),
                          0.0, 1.0);
    }

    double sum_ratio = 0.0;
    uint32_t counted = 0u;
    for (const auto& st : items) {
        if (st.quantity <= 0)
            continue;
        if (st.max_quantity > 0) {
            sum_ratio += std::clamp(static_cast<double>(st.quantity) /
                                        static_cast<double>(st.max_quantity),
                                    0.0, 1.0);
        } else {
            sum_ratio += 1.0;
        }
        ++counted;
    }
    if (max_distinct_slots > 0u) {
        return std::clamp(sum_ratio / static_cast<double>(max_distinct_slots), 0.0, 1.0);
    }
    return counted > 0u ? (sum_ratio / static_cast<double>(counted)) : 0.0;
}

bool TrunkBag::is_empty() const noexcept
{
    if (storage_kind == BagStorageKind::AttachedObjectLootCash)
        return loot_cash <= 0;
    return total_quantity() <= 0;
}

bool TrunkBag::is_full() const noexcept
{
    if (storage_kind == BagStorageKind::AttachedObjectLootCash)
        return max_loot_cash > 0 && loot_cash >= max_loot_cash;
    // An unseen category can still use an open slot.
    if (per_category) {
        if (bag_has_free_slot(*this))
            return false;
        for (const auto& st : items)
            if (st.quantity > 0 && stack_room_for_existing(*this, st) > 0)
                return false;
        return true;
    }
    if (max_total_units > 0 && effective_weighted_units() >= max_total_units)
        return true;
    if (max_distinct_slots > 0u && active_slot_count(*this) < max_distinct_slots)
        return false;
    for (const auto& st : items) {
        if (st.quantity <= 0)
            continue;
        if (st.max_quantity > 1 && st.quantity < st.max_quantity)
            return false;
        if (st.max_quantity == kUnlimitedCap && max_total_units > 0 &&
            effective_weighted_units() < max_total_units) {
            return false;
        }
    }
    return !is_empty();
}

MergePlan plan_trunk_consolidation(const std::vector<TrunkBag>& bags,
                                   const ConsolidationOptions& opts)
{
    MergePlan plan{};
    plan.bags_before = static_cast<uint32_t>(std::count_if(bags.begin(), bags.end(),
        [](const TrunkBag& bag) { return !bag.carried; }));
    plan.bags_after = plan.bags_before;
    plan.simulated_after = bags;

    if (bags.size() < 2u) {
        plan.valid = true;
        plan.has_work = false;
        plan.reason = "Fewer than 2 stash bags in trunk";
        return plan;
    }

    // Group compatible bags by storage mechanism (and bag item hash unless cross-variant enabled).
    std::map<GroupKey, std::vector<std::size_t>> groups;
    for (std::size_t i = 0u; i < bags.size(); ++i) {
        const uint32_t variant = opts.merge_across_bag_variants ? 0u : bags[i].bag_item_hash;
        const auto& bag = bags[i];
        const bool cash = bag.storage_kind == BagStorageKind::AttachedObjectLootCash;
        if (bag.carried && !bag.per_category && !cash)
            continue;
        // An attached bag and a vehicle container can both hold stash inventory.
        const auto kind = bag.per_category && !cash ? BagStorageKind::VehicleInventoryContainer
                                                   : bag.storage_kind;
        groups[{kind, variant, bag.per_category}].push_back(i);
    }

    for (const auto& [key, indices] : groups) {
        if (indices.size() < 2u)
            continue;
        if (key.kind == BagStorageKind::AttachedObjectLootCash) {
            plan_loot_cash_group(plan.simulated_after, indices, opts, plan);
        } else {
            plan_item_stack_group(plan.simulated_after, indices, opts, plan);
        }
    }

    for (const auto& op : plan.item_transfers)
        plan.total_units_moved += op.move_quantity;

    for (auto& bag : plan.simulated_after)
        compact_empty_stacks(bag);

    // Mark donor bags that started non-empty and became completely empty for removal.
    if (opts.remove_empty_bags) {
        for (std::size_t i = 0u; i < bags.size(); ++i) {
            if (!bags[i].carried && !bags[i].is_empty() && !bags[i].locked_or_equipped &&
                plan.simulated_after[i].is_empty()) {
                BagRemovalOp rem{};
                rem.bag_index = bags[i].bag_index;
                rem.storage_kind = bags[i].storage_kind;
                rem.owner_inv_id = bags[i].owner_inv_id;
                rem.bag_item_hash = bags[i].bag_item_hash;
                rem.bag_guid = bags[i].bag_guid;
                rem.entity_lo = bags[i].entity_lo;
                rem.entity_hi = bags[i].entity_hi;
                plan.bags_to_remove.push_back(rem);
            }
        }
    }

    plan.bags_freed = static_cast<uint32_t>(plan.bags_to_remove.size());
    plan.bags_after = plan.bags_before - plan.bags_freed;
    plan.has_work = !plan.item_transfers.empty() || !plan.cash_transfers.empty() ||
                    !plan.bags_to_remove.empty();

    std::string verify_err;
    if (!verify_merge_plan_conservation(bags, plan, &verify_err)) {
        plan.valid = false;
        plan.has_work = false;
        plan.item_transfers.clear();
        plan.cash_transfers.clear();
        plan.bags_to_remove.clear();
        plan.bags_after = plan.bags_before;
        plan.bags_freed = 0;
        plan.total_units_moved = plan.total_cash_moved = plan.carried_units_moved =
            plan.carried_cash_moved = 0;
        plan.reason = "Conservation check failed: " + verify_err;
        return plan;
    }

    plan.valid = true;
    plan.reason = plan.has_work ? "Consolidation plan ready" : "All trunk bags already optimal";
    return plan;
}

bool verify_merge_plan_conservation(const std::vector<TrunkBag>& before,
                                    const MergePlan& plan,
                                    std::string* out_error)
{
    auto fail = [&](std::string msg) {
        if (out_error)
            *out_error = std::move(msg);
        return false;
    };

    if (before.size() != plan.simulated_after.size())
        return fail("Bag vector size mismatch");

    std::map<uint32_t, int64_t> before_items;
    std::map<uint32_t, int64_t> after_items;
    int64_t before_cash = 0;
    int64_t after_cash = 0;

    for (const auto& bag : before) {
        if (bag.loot_cash < 0)
            return fail("Negative input loot cash");
        before_cash += bag.loot_cash;
        for (const auto& st : bag.items) {
            if (st.quantity < 0)
                return fail("Negative input item quantity");
            if (st.quantity > 0)
                before_items[st.item_hash] += st.quantity;
        }
    }

    for (std::size_t i = 0u; i < plan.simulated_after.size(); ++i) {
        const auto& bag = plan.simulated_after[i];
        if (bag.loot_cash < 0)
            return fail("Negative post-merge loot cash");
        if (bag.storage_kind == BagStorageKind::AttachedObjectLootCash &&
            bag.max_loot_cash > 0 && bag.loot_cash > bag.max_loot_cash &&
            bag.loot_cash > before[i].loot_cash) {
            return fail("Post-merge loot cash exceeds vanilla bag max");
        }
        after_cash += bag.loot_cash;

        if (bag.max_distinct_slots > 0u && active_slot_count(bag) > bag.max_distinct_slots &&
            active_slot_count(bag) > active_slot_count(before[i])) {
            return fail("Post-merge bag exceeds max_distinct_slots");
        }
        if (bag.carried && bag.loot_cash > before[i].loot_cash)
            return fail("Carried bag received cash");
        if (bag.per_category != before[i].per_category || bag.carried != before[i].carried)
            return fail("Bag role or capacity mode changed");
        if (bag.per_category) {
            for (const auto& st : bag.items) {
                const auto old_weight = before[i].category_weight(st.category_hash);
                const auto new_weight = bag.category_weight(st.category_hash);
                if (st.category_hash != 0u && new_weight > old_weight &&
                    (bag.max_total_units <= 0 || new_weight > bag.max_total_units ||
                     (bag.snap_full_units > 0 && old_weight >= bag.snap_full_units)))
                    return fail("Post-merge category exceeds its capacity");
            }
        }
        if (!bag.per_category && bag.max_total_units > 0 && bag.total_weighted_units() > bag.max_total_units &&
            bag.total_weighted_units() > before[i].total_weighted_units()) {
            return fail("Post-merge bag exceeds max_total_units");
        }
        if (!bag.per_category && bag.max_total_units > 0 && bag.snap_full_units > 0 &&
            before[i].total_weighted_units() >= bag.snap_full_units &&
            bag.total_weighted_units() > before[i].total_weighted_units()) {
            return fail("Post-merge bag added items to an already full (snapped) bag");
        }

        std::map<std::pair<uint32_t, uint32_t>, int64_t> before_pair_qty;
        for (const auto& st : before[i].items) {
            if (st.quantity > 0)
                before_pair_qty[{st.item_hash, st.slot_hash}] += st.quantity;
        }
        std::map<std::pair<uint32_t, uint32_t>, int64_t> after_pair_qty;
        for (const auto& st : bag.items) {
            if (st.quantity < 0)
                return fail("Negative post-merge stack quantity");
            if (st.max_quantity > 0 && st.quantity > st.max_quantity)
                return fail("Post-merge stack exceeds vanilla max_quantity");
            if (st.quantity > 0) {
                after_items[st.item_hash] += st.quantity;
                const auto pair_key = std::make_pair(st.item_hash, st.slot_hash);
                after_pair_qty[pair_key] += st.quantity;
                if ((bag.carried || (bag.per_category && !st.category_hash)) &&
                    after_pair_qty[pair_key] > before_pair_qty[pair_key])
                    return fail("Carried bag or unidentified category received loot");
                if (st.max_quantity > 0 && after_pair_qty[pair_key] > st.max_quantity &&
                    after_pair_qty[pair_key] > before_pair_qty[pair_key]) {
                    return fail("Post-merge bag exceeds vanilla per-slot item cap");
                }
            }
        }
    }

    if (before_cash != after_cash)
        return fail("Total loot cash not conserved");
    if (before_items != after_items)
        return fail("Total item quantities not conserved");

    // Verify transfer operations themselves are well-formed and reproduce simulated_after.
    std::map<uint32_t, std::size_t> bag_index_to_pos;
    for (std::size_t i = 0u; i < before.size(); ++i)
        bag_index_to_pos[before[i].bag_index] = i;

    std::vector<std::map<std::pair<uint32_t, uint32_t>, int64_t>> replay_items(before.size());
    std::vector<int64_t> replay_cash(before.size(), 0);
    for (std::size_t i = 0u; i < before.size(); ++i) {
        replay_cash[i] = before[i].loot_cash;
        for (const auto& st : before[i].items) {
            if (st.quantity > 0)
                replay_items[i][{st.item_hash, st.slot_hash}] += st.quantity;
        }
    }

    for (const auto& op : plan.item_transfers) {
        const auto src_it = bag_index_to_pos.find(op.src_bag_index);
        const auto dst_it = bag_index_to_pos.find(op.dst_bag_index);
        if (src_it == bag_index_to_pos.end() || dst_it == bag_index_to_pos.end())
            return fail("TransferOp references unknown bag_index");
        if (src_it->second == dst_it->second)
            return fail("TransferOp source and destination bag match");
        if (op.move_quantity <= 0)
            return fail("TransferOp has non-positive move_quantity");
        if (op.src_item_guid.is_zero())
            return fail("TransferOp has zero src_item_guid");
        if (before[dst_it->second].carried)
            return fail("TransferOp targets a carried bag");
        if (op.src_qty_after != op.src_qty_before - op.move_quantity ||
            op.dst_qty_after != op.dst_qty_before + op.move_quantity ||
            op.src_qty_after < 0) {
            return fail("TransferOp before/after quantities inconsistent");
        }
        const auto key = std::make_pair(op.item_hash, op.slot_hash);
        auto& src_qty = replay_items[src_it->second][key];
        if (src_qty < op.move_quantity)
            return fail("TransferOp drains more than source bag holds");
        src_qty -= op.move_quantity;
        replay_items[dst_it->second][key] += op.move_quantity;
    }

    for (const auto& op : plan.cash_transfers) {
        const auto src_it = bag_index_to_pos.find(op.src_bag_index);
        const auto dst_it = bag_index_to_pos.find(op.dst_bag_index);
        if (src_it == bag_index_to_pos.end() || dst_it == bag_index_to_pos.end())
            return fail("CashTransferOp references unknown bag_index");
        if (src_it->second == dst_it->second)
            return fail("CashTransferOp source and destination bag match");
        if (op.move_cash <= 0 || op.src_cash_after < 0)
            return fail("CashTransferOp has invalid cash amount");
        if (before[dst_it->second].carried)
            return fail("CashTransferOp targets a carried bag");
        if (replay_cash[src_it->second] < op.move_cash)
            return fail("CashTransferOp drains more cash than source bag holds");
        replay_cash[src_it->second] -= op.move_cash;
        replay_cash[dst_it->second] += op.move_cash;
    }

    for (std::size_t i = 0u; i < plan.simulated_after.size(); ++i) {
        if (replay_cash[i] != plan.simulated_after[i].loot_cash)
            return fail("Replayed cash transfers do not match simulated_after");
        std::map<std::pair<uint32_t, uint32_t>, int64_t> sim_pairs;
        for (const auto& st : plan.simulated_after[i].items) {
            if (st.quantity > 0)
                sim_pairs[{st.item_hash, st.slot_hash}] += st.quantity;
        }
        for (auto it = replay_items[i].begin(); it != replay_items[i].end();) {
            if (it->second == 0)
                it = replay_items[i].erase(it);
            else
                ++it;
        }
        if (replay_items[i] != sim_pairs)
            return fail("Replayed item transfers do not match simulated_after");
    }

    // Verify no removed bag still contains loot.
    std::set<uint32_t> removed_indices;
    for (const auto& rem : plan.bags_to_remove) {
        if (!removed_indices.insert(rem.bag_index).second)
            return fail("Duplicate bag removal entry");
        bool matched = false;
        for (const auto& bag : plan.simulated_after) {
            if (bag.bag_index == rem.bag_index) {
                if (bag.carried)
                    return fail("Attempted to remove a carried bag");
                if (!bag.is_empty())
                    return fail("Attempted to remove a non-empty bag");
                matched = true;
                break;
            }
        }
        if (!matched)
            return fail("Removal references unknown bag_index");
    }

    return true;
}

uint64_t compute_trunk_fingerprint(const std::vector<TrunkBag>& bags) noexcept
{
    uint64_t hash = 14695981039346656037ull;
    const uint64_t count = static_cast<uint64_t>(bags.size());
    fnv1a_mix(hash, count);
    for (const auto& bag : bags) {
        fnv1a_mix(hash, bag.storage_kind);
        fnv1a_mix(hash, bag.content_inv_id);
        fnv1a_mix(hash, bag.bag_item_hash);
        fnv1a_mix(hash, bag.bag_slot_hash);
        fnv1a_mix(hash, bag.entity_lo);
        fnv1a_mix(hash, bag.entity_hi);
        fnv1a_mix(hash, bag.bag_guid.bytes);
        fnv1a_mix(hash, bag.loot_cash);
        const uint64_t n = static_cast<uint64_t>(bag.items.size());
        fnv1a_mix(hash, n);
        for (const auto& st : bag.items) {
            fnv1a_mix(hash, st.guid.bytes);
            fnv1a_mix(hash, st.item_hash);
            fnv1a_mix(hash, st.slot_hash);
            fnv1a_mix(hash, st.quantity);
        }
    }
    return hash;
}

} // namespace trunk_combiner

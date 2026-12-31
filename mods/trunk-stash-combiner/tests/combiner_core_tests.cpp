#include "trunk_combiner/combiner_core.hpp"
#include "trunk_combiner/config.hpp"
#include "trunk_combiner/ipc_protocol.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <string>
#include <vector>

namespace {

using namespace trunk_combiner;

int g_failures = 0;

void check(bool cond, const char* expr, int line)
{
    if (!cond) {
        std::fprintf(stderr, "FAIL [line %d]: %s\n", line, expr);
        ++g_failures;
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

Guid16 make_guid(uint32_t id)
{
    Guid16 g{};
    g.bytes[0] = 0x54u;
    g.bytes[1] = 0x42u;
    g.bytes[12] = static_cast<uint8_t>((id >> 24u) & 0xFFu);
    g.bytes[13] = static_cast<uint8_t>((id >> 16u) & 0xFFu);
    g.bytes[14] = static_cast<uint8_t>((id >> 8u) & 0xFFu);
    g.bytes[15] = static_cast<uint8_t>(id & 0xFFu);
    return g;
}

TrunkBag make_inv_bag(uint32_t index, uint32_t bag_hash = 0x11223344u,
                      uint32_t max_slots = 4u, int64_t max_units = 0)
{
    TrunkBag b{};
    b.bag_index = index;
    b.storage_kind = BagStorageKind::VehicleInventoryContainer;
    b.content_inv_id = 0xB0000100;
    b.owner_inv_id = 0xB0000100;
    b.bag_guid = make_guid(100u + index);
    b.parent_guid = make_guid(1u);
    b.bag_item_hash = bag_hash;
    b.bag_slot_hash = 0x55667788u;
    b.max_distinct_slots = max_slots;
    b.max_total_units = max_units;
    return b;
}

LootStack make_stack(uint32_t id, uint32_t item_hash, uint32_t slot_hash,
                     int64_t qty, int64_t max_qty, int64_t weight = 1)
{
    LootStack s{};
    s.guid = make_guid(1000u + id);
    s.item_hash = item_hash;
    s.slot_hash = slot_hash;
    s.quantity = qty;
    s.max_quantity = max_qty;
    s.unit_weight = weight;
    return s;
}

void test_two_partial_bags_merge_into_one_and_free_slot()
{
    // Bag 0: 14/20 marked bills; Bag 1: 6/20 marked bills -> 1 full bag (20/20), 1 slot freed!
    std::vector<TrunkBag> bags;
    auto b0 = make_inv_bag(0);
    b0.items.push_back(make_stack(1, 0xA001u, 0xF001u, 14, 20));
    auto b1 = make_inv_bag(1);
    b1.items.push_back(make_stack(2, 0xA001u, 0xF001u, 6, 20));
    bags.push_back(b0);
    bags.push_back(b1);

    const MergePlan plan = plan_trunk_consolidation(bags);
    CHECK(plan.valid);
    CHECK(plan.has_work);
    CHECK(plan.bags_before == 2u);
    CHECK(plan.bags_after == 1u);
    CHECK(plan.bags_freed == 1u);
    CHECK(plan.item_transfers.size() == 1u);
    CHECK(plan.total_units_moved == 6);
    CHECK(plan.simulated_after[0].total_quantity() == 20);
    CHECK(plan.simulated_after[1].is_empty());
    CHECK(plan.bags_to_remove.size() == 1u);
    CHECK(plan.bags_to_remove[0].bag_index == 1u);
    CHECK(verify_merge_plan_conservation(bags, plan));
}

void test_three_partial_bags_pack_fullest_first_and_free_smallest()
{
    // Bag 0: 16/20 (80%), Bag 1: 6/20 (30%), Bag 2: 5/20 (25%)
    // Expected: Bag 2 drains 4 into Bag 0 (20/20 FULL) and 1 into Bag 1 (7/20), freeing Bag 2!
    std::vector<TrunkBag> bags;
    auto b0 = make_inv_bag(0);
    b0.items.push_back(make_stack(1, 0xA001u, 0xF001u, 16, 20));
    auto b1 = make_inv_bag(1);
    b1.items.push_back(make_stack(2, 0xA001u, 0xF001u, 6, 20));
    auto b2 = make_inv_bag(2);
    b2.items.push_back(make_stack(3, 0xA001u, 0xF001u, 5, 20));
    bags.push_back(b0);
    bags.push_back(b1);
    bags.push_back(b2);

    const MergePlan plan = plan_trunk_consolidation(bags);
    CHECK(plan.valid);
    CHECK(plan.has_work);
    CHECK(plan.bags_before == 3u);
    CHECK(plan.bags_after == 2u);
    CHECK(plan.bags_freed == 1u);
    CHECK(plan.simulated_after[0].total_quantity() == 20);
    CHECK(plan.simulated_after[1].total_quantity() == 7);
    CHECK(plan.simulated_after[2].is_empty());
    CHECK(plan.bags_to_remove.size() == 1u);
    CHECK(plan.bags_to_remove[0].bag_index == 2u);
    CHECK(verify_merge_plan_conservation(bags, plan));
}

void test_mixed_loot_slots_phase2_frees_donor_bag()
{
    // Bag 0 has Marked Bills (14/20 = 70%) + 1 free slot (max_slots=2).
    // Bag 1 has Jewelry (3/5 = 60%) only.
    // Phase 2 should pack Jewelry into Bag 0's free slot to empty & free Bag 1!
    std::vector<TrunkBag> bags;
    auto b0 = make_inv_bag(0, 0x11223344u, /*max_slots=*/2u);
    b0.items.push_back(make_stack(1, 0xA001u, 0xF001u, 14, 20));
    auto b1 = make_inv_bag(1, 0x11223344u, /*max_slots=*/2u);
    b1.items.push_back(make_stack(2, 0xB002u, 0xF002u, 3, 5));
    bags.push_back(b0);
    bags.push_back(b1);

    const MergePlan plan = plan_trunk_consolidation(bags);
    CHECK(plan.valid);
    CHECK(plan.has_work);
    CHECK(plan.bags_freed == 1u);
    CHECK(plan.item_transfers.size() == 1u);
    CHECK(plan.item_transfers[0].creates_new_stack);
    CHECK(plan.simulated_after[0].items.size() == 2u);
    CHECK(plan.simulated_after[1].is_empty());
    CHECK(verify_merge_plan_conservation(bags, plan));
}

void test_never_bypasses_per_slot_cap_with_duplicate_stacks()
{
    // Bag 0 already has 20/20 Marked Bills in slot 0xF001, plus 3 empty slots.
    // Bag 1 has 5/20 Marked Bills in slot 0xF001.
    // Must NOT create a duplicate (0xA001, 0xF001) stack in Bag 0!
    std::vector<TrunkBag> bags;
    auto b0 = make_inv_bag(0, 0x11223344u, /*max_slots=*/4u);
    b0.items.push_back(make_stack(1, 0xA001u, 0xF001u, 20, 20));
    auto b1 = make_inv_bag(1, 0x11223344u, /*max_slots=*/4u);
    b1.items.push_back(make_stack(2, 0xA001u, 0xF001u, 5, 20));
    bags.push_back(b0);
    bags.push_back(b1);

    const MergePlan plan = plan_trunk_consolidation(bags);
    CHECK(plan.valid);
    CHECK(!plan.has_work);
    CHECK(plan.bags_freed == 0u);
    CHECK(plan.simulated_after[0].total_quantity() == 20);
    CHECK(plan.simulated_after[1].total_quantity() == 5);
    CHECK(verify_merge_plan_conservation(bags, plan));
}

void test_no_pointless_shuffle_when_donor_cannot_be_emptied()
{
    // Bag 0 has 1/2 slots used (Item A full). Bag 1 has 2/2 slots used (Item B full, Item C full).
    // Moving only B into Bag 0 wouldn't free Bag 1 (C stays behind) and doesn't top up any stack!
    std::vector<TrunkBag> bags;
    auto b0 = make_inv_bag(0, 0x11223344u, /*max_slots=*/2u);
    b0.items.push_back(make_stack(1, 0xA001u, 0xF001u, 10, 10));
    auto b1 = make_inv_bag(1, 0x11223344u, /*max_slots=*/2u);
    b1.items.push_back(make_stack(2, 0xB002u, 0xF002u, 5, 5));
    b1.items.push_back(make_stack(3, 0xC003u, 0xF003u, 5, 5));
    bags.push_back(b0);
    bags.push_back(b1);

    const MergePlan plan = plan_trunk_consolidation(bags);
    CHECK(plan.valid);
    CHECK(!plan.has_work);
    CHECK(plan.item_transfers.empty());
    CHECK(plan.bags_freed == 0u);
}

void test_respects_vanilla_volume_limit_and_unknown_cap_safety()
{
    // Unknown max_quantity (0) must NEVER be overstacked onto an existing stack.
    std::vector<TrunkBag> bags;
    auto b0 = make_inv_bag(0, 0x11223344u, /*max_slots=*/2u, /*max_units=*/15);
    b0.items.push_back(make_stack(1, 0xA001u, 0xF001u, 12, 20, /*weight=*/1));
    b0.items.push_back(make_stack(2, 0xD004u, 0xF004u, 1, 0, /*weight=*/1)); // unknown cap!

    auto b1 = make_inv_bag(1, 0x11223344u, /*max_slots=*/2u, /*max_units=*/15);
    b1.items.push_back(make_stack(3, 0xA001u, 0xF001u, 6, 20, /*weight=*/1));
    b1.items.push_back(make_stack(4, 0xD004u, 0xF004u, 1, 0, /*weight=*/1)); // unknown cap!
    bags.push_back(b0);
    bags.push_back(b1);

    const MergePlan plan = plan_trunk_consolidation(bags);
    CHECK(plan.valid);
    CHECK(plan.has_work);
    // Bag 0 had 13/15 volume used -> only 2 units of 0xA001 can fit! Unknown-cap 0xD004 untouched!
    CHECK(plan.item_transfers.size() == 1u);
    CHECK(plan.item_transfers[0].item_hash == 0xA001u);
    CHECK(plan.item_transfers[0].move_quantity == 2);
    CHECK(plan.simulated_after[0].total_weighted_units() == 15);
    CHECK(plan.bags_freed == 0u);
    CHECK(verify_merge_plan_conservation(bags, plan));
}

void test_attached_object_loot_cash_consolidation()
{
    // Three attached loot-cash bags: $42,000, $25,000, $15,000 with $60,000 vanilla max each.
    // Total = $82,000 -> should pack into Bag 0 = $60,000 (MAX), Bag 1 = $22,000, Bag 2 = $0 (FREED!).
    std::vector<TrunkBag> bags;
    auto make_cash_bag = [](uint32_t idx, int64_t cash) {
        TrunkBag b{};
        b.bag_index = idx;
        b.storage_kind = BagStorageKind::AttachedObjectLootCash;
        b.entity_lo = 0x1000u + idx;
        b.entity_hi = 0x2000u + idx;
        b.bag_item_hash = 0x99990001u;
        b.loot_cash = cash;
        b.max_loot_cash = 60000;
        return b;
    };
    bags.push_back(make_cash_bag(0, 42000));
    bags.push_back(make_cash_bag(1, 25000));
    bags.push_back(make_cash_bag(2, 15000));

    const MergePlan plan = plan_trunk_consolidation(bags);
    CHECK(plan.valid);
    CHECK(plan.has_work);
    CHECK(plan.bags_before == 3u);
    CHECK(plan.bags_after == 2u);
    CHECK(plan.bags_freed == 1u);
    CHECK(plan.simulated_after[0].loot_cash == 60000);
    CHECK(plan.simulated_after[1].loot_cash == 22000);
    CHECK(plan.simulated_after[2].loot_cash == 0);
    CHECK(plan.bags_to_remove.size() == 1u);
    CHECK(plan.bags_to_remove[0].bag_index == 2u);
    CHECK(verify_merge_plan_conservation(bags, plan));
}

void test_never_deletes_originally_empty_bag_or_locked_bag()
{
    std::vector<TrunkBag> bags;
    auto b0 = make_inv_bag(0);
    b0.items.push_back(make_stack(1, 0xA001u, 0xF001u, 10, 20));
    auto b1 = make_inv_bag(1); // Originally empty spare bag!
    auto b2 = make_inv_bag(2);
    b2.locked_or_equipped = true;
    b2.items.push_back(make_stack(2, 0xA001u, 0xF001u, 5, 20));
    bags.push_back(b0);
    bags.push_back(b1);
    bags.push_back(b2);

    const MergePlan plan = plan_trunk_consolidation(bags);
    CHECK(plan.valid);
    CHECK(!plan.has_work);
    CHECK(plan.bags_to_remove.empty());
    CHECK(verify_merge_plan_conservation(bags, plan));
}

void test_variant_isolation_vs_cross_variant_option()
{
    std::vector<TrunkBag> bags;
    auto b0 = make_inv_bag(0, 0x11110001u);
    b0.items.push_back(make_stack(1, 0xA001u, 0xF001u, 10, 20));
    auto b1 = make_inv_bag(1, 0x22220002u); // Different bag variant hash
    b1.items.push_back(make_stack(2, 0xA001u, 0xF001u, 8, 20));
    bags.push_back(b0);
    bags.push_back(b1);

    // Default: strict same-bag-hash grouping -> no merge across different bag types.
    const MergePlan strict_plan = plan_trunk_consolidation(bags);
    CHECK(strict_plan.valid);
    CHECK(!strict_plan.has_work);

    // Opt-in cross-variant merging -> combines cleanly.
    ConsolidationOptions cross_opts{};
    cross_opts.merge_across_bag_variants = true;
    const MergePlan cross_plan = plan_trunk_consolidation(bags, cross_opts);
    CHECK(cross_plan.valid);
    CHECK(cross_plan.has_work);
    CHECK(cross_plan.bags_freed == 1u);
    CHECK(cross_plan.simulated_after[0].total_quantity() == 18);
    CHECK(verify_merge_plan_conservation(bags, cross_plan));
}

void test_config_roundtrip_and_clamping()
{
    const std::string ini = R"(
[general]
auto_combine = false
remove_empty_bags = true
dry_run = true
merge_across_bag_variants = yes
category_top_up = false

[timing]
settle_delay_ms = 99999
poll_interval_ms = 10

[caps]
stash_bag_capacity_points = 500
vanilla_loot_cash_bag_max = 9999999

[hashes]
bag_item_hashes = 0x1234ABCD, 0x5678EF01 # inline comment
bag_model_hashes = 0xF061C09618DF81F2
)";

    Config cfg{};
    parse_config_ini(ini, cfg);
    CHECK(!cfg.auto_combine);
    CHECK(cfg.remove_empty_bags);
    CHECK(cfg.dry_run);
    CHECK(cfg.merge_across_bag_variants);
    CHECK(!cfg.category_top_up);
    CHECK(cfg.settle_delay_ms == 5000u);              // clamped max
    CHECK(cfg.poll_interval_ms == 100u);              // clamped min
    CHECK(cfg.stash_bag_capacity_points == 10000);    // clamped min
    CHECK(cfg.vanilla_loot_cash_bag_max == 280000);   // clamped safely below ~$300k fence cap
    CHECK(cfg.bag_item_hashes.size() == 2u);
    CHECK(cfg.bag_item_hashes[0] == 0x1234ABCDu);
    CHECK(cfg.bag_item_hashes[1] == 0x5678EF01u);
    CHECK(cfg.bag_model_hashes.size() == 1u);
    CHECK(cfg.bag_model_hashes[0] == 0xF061C09618DF81F2ull);

    const std::string serialized = serialize_config_ini(cfg);
    Config reparsed{};
    parse_config_ini(serialized, reparsed);
    CHECK(reparsed.auto_combine == cfg.auto_combine);
    CHECK(!reparsed.category_top_up);
    CHECK(reparsed.dry_run == cfg.dry_run);
    CHECK(reparsed.settle_delay_ms == cfg.settle_delay_ms);
    CHECK(reparsed.stash_bag_capacity_points == cfg.stash_bag_capacity_points);
    CHECK(reparsed.bag_item_hashes == cfg.bag_item_hashes);
    CHECK(reparsed.bag_model_hashes == cfg.bag_model_hashes);
}

void test_ipc_json_helpers()
{
    const std::string cmd = R"({"auto_combine": false, "dry_run": true, "settle_delay_ms": 750})";
    CHECK(ipc::json_get_bool(cmd, "auto_combine") == false);
    CHECK(ipc::json_get_bool(cmd, "dry_run") == true);
    CHECK(ipc::json_get_int(cmd, "settle_delay_ms") == 750);
    CHECK(!ipc::json_get_bool(cmd, "missing_key").has_value());

    Config cfg{};
    ipc::PluginRuntimeStats stats{};
    stats.natives_live = true;
    stats.engine_1021_verified = true;
    stats.combines_completed = 3u;
    stats.total_bags_freed = 4u;
    stats.last_status = "Combined \"ok\"";
    const std::string state_json = ipc::build_state_json(cfg, stats);
    CHECK(state_json.find("\"engine_1021_verified\":true") != std::string::npos);
    CHECK(state_json.find("\"stash_bag_capacity_points\":100000") != std::string::npos);
    CHECK(state_json.find("\"total_bags_freed\":4") != std::string::npos);
    CHECK(state_json.find("Combined \\\"ok\\\"") != std::string::npos);
}

void test_gta6_unlimited_per_stack_bounded_by_bag_total_units()
{
    // Mirrors live GTA VI 1.0.2.1 Kamacho trunk:
    //   - Cross-variant duffel bags (0x8C703474, 0x970D49AE, 0x0F8B3AA4) sharing slot 0xE2F17C38
    //   - Loot stacks have vanilla max_quantity = -1 (kUnlimitedCap)
    //   - Each bag enforces a vanilla SlotDef+0x08 max_total_units cap (100 units)
    std::vector<TrunkBag> bags;
    auto b0 = make_inv_bag(0, 0x8C703474u, /*max_slots=*/0u, /*max_units=*/100);
    b0.items.push_back(make_stack(1, 0x446B2FFDu, 0xE2F17C38u, 4, kUnlimitedCap));

    auto b1 = make_inv_bag(1, 0x970D49AEu, /*max_slots=*/0u, /*max_units=*/100);
    b1.items.push_back(make_stack(2, 0x0E75D177u, 0xE2F17C38u, 6, kUnlimitedCap));
    b1.items.push_back(make_stack(3, 0x4D394EFDu, 0xE2F17C38u, 30, kUnlimitedCap));
    b1.items.push_back(make_stack(4, 0xF0C21B48u, 0xE2F17C38u, 49, kUnlimitedCap)); // total 85/100

    auto b2 = make_inv_bag(2, 0x0F8B3AA4u, /*max_slots=*/0u, /*max_units=*/100);
    b2.items.push_back(make_stack(5, 0x0E75D177u, 0xE2F17C38u, 20, kUnlimitedCap));
    b2.items.push_back(make_stack(6, 0x8F9D8CFAu, 0xE2F17C38u, 4, kUnlimitedCap)); // total 24/100

    auto b3 = make_inv_bag(3, 0x0F8B3AA4u, /*max_slots=*/0u, /*max_units=*/100);
    b3.items.push_back(make_stack(7, 0x0E75D177u, 0xE2F17C38u, 3, kUnlimitedCap));
    b3.items.push_back(make_stack(8, 0x4D394EFDu, 0xE2F17C38u, 18, kUnlimitedCap)); // total 21/100

    bags.push_back(b0);
    bags.push_back(b1);
    bags.push_back(b2);
    bags.push_back(b3);
    // Total units = 4 + 85 + 24 + 21 = 134 -> MUST pack into 2 bags (100/100 + 34/100), freeing 2 bags!

    ConsolidationOptions opts{};
    opts.merge_across_bag_variants = true;
    const MergePlan plan = plan_trunk_consolidation(bags, opts);
    CHECK(plan.valid);
    CHECK(plan.has_work);
    CHECK(plan.bags_before == 4u);
    CHECK(plan.bags_after == 2u);
    CHECK(plan.bags_freed == 2u);
    CHECK(plan.simulated_after[1].total_quantity() == 100); // Strictly capped at 100!
    CHECK(plan.simulated_after[2].total_quantity() == 34);
    CHECK(plan.simulated_after[0].is_empty());
    CHECK(plan.simulated_after[3].is_empty());
    for (const auto& rem : plan.bags_to_remove)
        CHECK(rem.bag_item_hash != 0u);
    CHECK(verify_merge_plan_conservation(bags, plan));
}

void test_refuses_unlimited_per_stack_when_bag_cap_unknown()
{
    // If both per-stack max_quantity == -1 AND bag max_total_units <= 0 (unknown),
    // planner MUST refuse to overfill so vanilla capacity can never be violated.
    std::vector<TrunkBag> bags;
    auto b0 = make_inv_bag(0, 0x970D49AEu, /*max_slots=*/0u, /*max_units=*/0);
    b0.items.push_back(make_stack(1, 0x0E75D177u, 0xE2F17C38u, 50, kUnlimitedCap));
    auto b1 = make_inv_bag(1, 0x970D49AEu, /*max_slots=*/0u, /*max_units=*/0);
    b1.items.push_back(make_stack(2, 0x0E75D177u, 0xE2F17C38u, 40, kUnlimitedCap));
    bags.push_back(b0);
    bags.push_back(b1);

    const MergePlan plan = plan_trunk_consolidation(bags);
    CHECK(plan.valid);
    CHECK(!plan.has_work);
    CHECK(plan.bags_freed == 0u);
    CHECK(verify_merge_plan_conservation(bags, plan));
}

void test_variable_capacity_bags_pack_into_largest_capacity_first()
{
    // Small bag (cap 60, 30/60 = 50%) + Large bag (cap 100, 40/100 = 40%).
    // Total = 70 fits cleanly in the 100-cap bag -> packs into 1 bag and frees the small bag!
    std::vector<TrunkBag> bags;
    auto small_bag = make_inv_bag(0, 0x8C703474u, /*max_slots=*/0u, /*max_units=*/60);
    small_bag.items.push_back(make_stack(1, 0x0E75D177u, 0xE2F17C38u, 30, kUnlimitedCap));
    auto large_bag = make_inv_bag(1, 0x970D49AEu, /*max_slots=*/0u, /*max_units=*/100);
    large_bag.items.push_back(make_stack(2, 0x0E75D177u, 0xE2F17C38u, 40, kUnlimitedCap));
    bags.push_back(small_bag);
    bags.push_back(large_bag);

    ConsolidationOptions opts{};
    opts.merge_across_bag_variants = true;
    const MergePlan plan = plan_trunk_consolidation(bags, opts);
    CHECK(plan.valid);
    CHECK(plan.has_work);
    CHECK(plan.bags_freed == 1u);
    CHECK(plan.simulated_after[0].is_empty());
    CHECK(plan.simulated_after[1].total_quantity() == 70);
    CHECK(plan.bags_to_remove.size() == 1u);
    CHECK(plan.bags_to_remove[0].bag_index == 0u);
    CHECK(plan.bags_to_remove[0].bag_item_hash == 0x8C703474u);
    CHECK(verify_merge_plan_conservation(bags, plan));
}

void test_script_guid_half_swap_matches_0x010ff7b0()
{
    Guid16 raw{};
    for (uint8_t i = 0u; i < 16u; ++i)
        raw.bytes[i] = static_cast<uint8_t>(0x10u + i);

    const Guid16 packed = swap_script_guid_halves(raw);
    // Low QWORD halves swapped: [4..7] then [0..3]; High QWORD halves swapped: [12..15] then [8..11].
    CHECK(packed.bytes[0] == 0x14u && packed.bytes[3] == 0x17u);
    CHECK(packed.bytes[4] == 0x10u && packed.bytes[7] == 0x13u);
    CHECK(packed.bytes[8] == 0x1Cu && packed.bytes[11] == 0x1Fu);
    CHECK(packed.bytes[12] == 0x18u && packed.bytes[15] == 0x1Bu);
    // Involution: applying twice restores original bytes.
    CHECK(swap_script_guid_halves(packed) == raw);
}

void test_fingerprint_detects_quantity_and_bag_changes()
{
    std::vector<TrunkBag> bags;
    auto b0 = make_inv_bag(0);
    b0.items.push_back(make_stack(1, 0xA001u, 0xF001u, 10, 20));
    bags.push_back(b0);

    const uint64_t fp1 = compute_trunk_fingerprint(bags);
    bags[0].items[0].quantity = 11;
    const uint64_t fp2 = compute_trunk_fingerprint(bags);
    CHECK(fp1 != fp2);
}

void test_vanilla_19_size_tags_exact_weights()
{
    struct Expected {
        uint32_t tag;
        int64_t weight;
    };
    constexpr Expected kCases[] = {
        {0x58229D71u, 100},
        {0xC4836E43u, 130},
        {0xA26A31FFu, 200},
        {0x3ECCEAC2u, 400},
        {0x8D2B51EBu, 1000},
        {0x3F31C960u, 1900},
        {0xA2497C27u, 2000},
        {0x341B1FCCu, 3000},
        {0x57ADE6F1u, 5000},
        {0x645834EAu, 6250},
        {0xE8B60903u, 8000},
        {0x3EB51C2Cu, 8333},
        {0x244693E3u, 8500},
        {0x907E0278u, 10000},
        {0x69C14280u, 12500},
        {0x1CCC1B16u, 15000},
        {0x598C1565u, 20000},
        {0xC53769A2u, 30000},
        {0xC656D24Cu, 100000},
    };
    for (const auto& c : kCases)
        CHECK(vanilla_stash_weight_for_size_tag(c.tag) == c.weight);
    CHECK(vanilla_stash_weight_for_size_tag(0u) == 0);
    CHECK(vanilla_stash_weight_for_size_tag(0xDEADBEEFu) == 0);
}

void test_vanilla_mixed_loot_100k_packing_and_32_percent_match()
{
    auto make_vanilla_bag = [](uint32_t idx, uint32_t variant) {
        auto b = make_inv_bag(idx, variant, /*max_slots=*/0u, kVanillaStashBagMaxWeight);
        b.snap_full_units = kVanillaStashBagSnapFullWeight;
        return b;
    };

    // Bag 0: 4 Large Narcotics (0xE8B60903 -> 8,000 pts each) = 32,000 / 100,000 (exact 32%)
    auto b0 = make_vanilla_bag(0, 0x8C703474u);
    b0.items.push_back(make_stack(1, 0x446B2FFDu, 0xE2F17C38u, 4, kUnlimitedCap,
                                  vanilla_stash_weight_for_size_tag(0xE8B60903u)));
    CHECK(b0.total_weighted_units() == 32000);
    CHECK(static_cast<int>(b0.fill_ratio() * 100.0 + 0.5) == 32);

    // Bag 1: 6 Small Jewelry (5,000) + 2 Large Jewelry (10,000) = 50,000 / 100,000 (50%)
    auto b1 = make_vanilla_bag(1, 0x970D49AEu);
    b1.items.push_back(make_stack(2, 0x0E75D177u, 0xE2F17C38u, 6, kUnlimitedCap,
                                  vanilla_stash_weight_for_size_tag(0x57ADE6F1u)));
    b1.items.push_back(make_stack(3, 0x91000001u, 0xE2F17C38u, 2, kUnlimitedCap,
                                  vanilla_stash_weight_for_size_tag(0x907E0278u)));

    // Bag 2: 9 Marked Bills (1,900) = 17,100 / 100,000 (17.1%)
    auto b2 = make_vanilla_bag(2, 0x0F8B3AA4u);
    b2.items.push_back(make_stack(4, 0xF0C21B48u, 0xE2F17C38u, 9, kUnlimitedCap,
                                  vanilla_stash_weight_for_size_tag(0x3F31C960u)));

    // Total across all 3 bags = 32,000 + 50,000 + 17,100 = 99,100 <= 100,000!
    // Must pack ALL 3 bags into Bag 1 (99,100 -> snaps to 100,000 / 100%), freeing 2 trunk slots!
    std::vector<TrunkBag> bags = {b0, b1, b2};
    ConsolidationOptions opts{};
    opts.merge_across_bag_variants = true;
    const MergePlan plan = plan_trunk_consolidation(bags, opts);
    CHECK(plan.valid);
    CHECK(plan.has_work);
    CHECK(plan.bags_before == 3u);
    CHECK(plan.bags_after == 1u);
    CHECK(plan.bags_freed == 2u);
    CHECK(plan.simulated_after[1].total_weighted_units() == 99100);
    CHECK(plan.simulated_after[1].effective_weighted_units() == 100000);
    CHECK(plan.simulated_after[1].is_full());
    CHECK(plan.simulated_after[0].is_empty());
    CHECK(plan.simulated_after[2].is_empty());
    CHECK(verify_merge_plan_conservation(bags, plan));
}

void test_vanilla_98800_snap_full_behavior()
{
    auto make_vanilla_bag = [](uint32_t idx) {
        auto b = make_inv_bag(idx, 0x970D49AEu, /*max_slots=*/0u, kVanillaStashBagMaxWeight);
        b.snap_full_units = kVanillaStashBagSnapFullWeight;
        return b;
    };

    // Case A: Bag 0 already has 52 Marked Bills (52 * 1900 = 98,800 -> vanilla snap to 100% full!).
    // Even a tiny 100-pt item in Bag 1 must NOT be moved into Bag 0.
    {
        auto b0 = make_vanilla_bag(0);
        b0.items.push_back(make_stack(1, 0xF0C21B48u, 0xE2F17C38u, 52, kUnlimitedCap, 1900));
        CHECK(b0.total_weighted_units() == 98800);
        CHECK(b0.effective_weighted_units() == 100000);
        CHECK(b0.fill_ratio() == 1.0);
        CHECK(b0.is_full());

        auto b1 = make_vanilla_bag(1);
        b1.items.push_back(make_stack(2, 0x11110001u, 0xE2F17C38u, 1, kUnlimitedCap, 100));

        const MergePlan plan = plan_trunk_consolidation({b0, b1});
        CHECK(plan.valid);
        CHECK(!plan.has_work);
        CHECK(plan.bags_freed == 0u);
    }

    // Case B: Bag 0 has 51 Marked Bills (96,900 < 98,800); Bag 1 has 5 Marked Bills.
    // Bag 0 accepts exactly 1 Marked Bill (reaching 52 = 98,800 -> snaps full), leaving 4 in Bag 1.
    {
        auto b0 = make_vanilla_bag(0);
        b0.items.push_back(make_stack(1, 0xF0C21B48u, 0xE2F17C38u, 51, kUnlimitedCap, 1900));
        auto b1 = make_vanilla_bag(1);
        b1.items.push_back(make_stack(2, 0xF0C21B48u, 0xE2F17C38u, 5, kUnlimitedCap, 1900));

        const MergePlan plan = plan_trunk_consolidation({b0, b1});
        CHECK(plan.valid);
        CHECK(plan.has_work);
        CHECK(plan.total_units_moved == 1);
        CHECK(plan.simulated_after[0].total_quantity() == 52);
        CHECK(plan.simulated_after[0].effective_weighted_units() == 100000);
        CHECK(plan.simulated_after[1].total_quantity() == 4);
        CHECK(plan.bags_freed == 0u);
        CHECK(verify_merge_plan_conservation({b0, b1}, plan));
    }
}

void test_preexisting_overfilled_bag_untouched_while_others_merge()
{
    auto make_vanilla_bag = [](uint32_t idx) {
        auto b = make_inv_bag(idx, 0x970D49AEu, /*max_slots=*/0u, kVanillaStashBagMaxWeight);
        b.snap_full_units = kVanillaStashBagSnapFullWeight;
        return b;
    };

    // Bag 0: pre-existing overfilled bag (15 * 8,000 = 120,000 > 100,000)
    // Bag 1: 10 * 5,000 = 50,000 (50%)
    // Bag 2: 4 * 8,000 = 32,000 (32%)
    // Bag 0 must NOT receive anything, while Bag 2 packs cleanly into Bag 1 (82,000) and frees Bag 2!
    auto b0 = make_vanilla_bag(0);
    b0.items.push_back(make_stack(1, 0x446B2FFDu, 0xE2F17C38u, 15, kUnlimitedCap, 8000));
    auto b1 = make_vanilla_bag(1);
    b1.items.push_back(make_stack(2, 0x0E75D177u, 0xE2F17C38u, 10, kUnlimitedCap, 5000));
    auto b2 = make_vanilla_bag(2);
    b2.items.push_back(make_stack(3, 0x446B2FFDu, 0xE2F17C38u, 4, kUnlimitedCap, 8000));

    const std::vector<TrunkBag> bags = {b0, b1, b2};
    const MergePlan plan = plan_trunk_consolidation(bags);
    CHECK(plan.valid);
    CHECK(plan.has_work);
    CHECK(plan.bags_freed == 1u);
    CHECK(plan.simulated_after[0].total_weighted_units() == 120000); // Untouched
    CHECK(plan.simulated_after[1].total_weighted_units() == 82000);
    CHECK(plan.simulated_after[2].is_empty());
    CHECK(verify_merge_plan_conservation(bags, plan));
}

void test_untagged_zero_weight_unlimited_items_refused_safely()
{
    // Untagged item (unit_weight == 0) with kUnlimitedCap (-1) must NOT be stacked blindly.
    auto b0 = make_inv_bag(0, 0x970D49AEu, /*max_slots=*/0u, kVanillaStashBagMaxWeight);
    b0.items.push_back(make_stack(1, 0xBEEF0001u, 0xE2F17C38u, 5, kUnlimitedCap, /*weight=*/0));
    auto b1 = make_inv_bag(1, 0x970D49AEu, /*max_slots=*/0u, kVanillaStashBagMaxWeight);
    b1.items.push_back(make_stack(2, 0xBEEF0001u, 0xE2F17C38u, 3, kUnlimitedCap, /*weight=*/0));

    const MergePlan plan = plan_trunk_consolidation({b0, b1});
    CHECK(plan.valid);
    CHECK(!plan.has_work);
    CHECK(plan.bags_freed == 0u);
}

TrunkBag stash(uint32_t i)
{
    auto bag = make_inv_bag(i, 0x970D49AEu, 0, kVanillaStashBagMaxWeight);
    bag.snap_full_units = kVanillaStashBagSnapFullWeight;
    bag.per_category = true;
    return bag;
}

LootStack loot(uint32_t id, uint32_t item, uint32_t category, int64_t qty, int64_t weight)
{
    auto st = make_stack(id, item, 0xE2F17C38u, qty, 99, weight);
    st.category_hash = category;
    return st;
}

void test_overfilled_jewelry_allows_other_categories()
{
    auto a = stash(0), b = stash(1);
    constexpr uint32_t jewelry = 0xCF6CFB06u;
    // F9 captured these exact quantities. The final jewelry unit must stay behind.
    a.items = {loot(1, 0x0E75D177u, jewelry, 16, 5000), loot(2, 0x4D394EFDu, jewelry, 31, 5000),
               loot(3, 0xFAEF2A6Au, jewelry, 6, 5000), loot(4, 0x38AA25DFu, jewelry, 1, 5000)};
    b.items = {loot(5, 0x1447376Bu, 0xF7F74450u, 1, 8000), loot(6, 0x38AA25DFu, jewelry, 1, 5000)};
    const auto plan = plan_trunk_consolidation({a,b});
    CHECK(plan.valid && plan.total_units_moved == 1 && plan.bags_freed == 0);
    CHECK(plan.simulated_after[0].category_weight(jewelry) == 270000);
    CHECK(plan.simulated_after[0].category_weight(0xF7F74450u) == 8000);
    CHECK(plan.simulated_after[1].total_quantity() == 1);
    CHECK(!plan_trunk_consolidation(plan.simulated_after).has_work);
    a.per_category = b.per_category = false;
    CHECK(!plan_trunk_consolidation({a,b}).has_work);
}

void test_one_trunk_slot_and_carried_bag()
{
    auto a = stash(0), carried = stash(1);
    a.items = {loot(1, 1, 10, 52, 1900), loot(2, 2, 20, 18, 5000)};
    carried.carried = true;
    carried.storage_kind = BagStorageKind::AttachedObjectInventory;
    carried.content_inv_id = 101;
    carried.items = {loot(3, 1, 10, 5, 1900), loot(4, 3, 20, 5, 5000),
                     loot(5, 4, 30, 4, 5000), loot(6, 5, 0, 1, 100)};
    const std::vector<TrunkBag> before{a,carried};
    auto plan = plan_trunk_consolidation(before);
    CHECK(plan.valid && plan.carried_units_moved == 6 && plan.total_units_moved == 6);
    CHECK(plan.bags_before == 1 && plan.bags_after == 1 && plan.bags_freed == 0);
    CHECK(plan.simulated_after[0].category_weight(10) == 98800);
    CHECK(plan.simulated_after[0].category_weight(20) == 100000);
    CHECK(plan.simulated_after[0].category_weight(30) == 20000);
    CHECK(plan.simulated_after[1].total_quantity() == 9);
    CHECK(verify_merge_plan_conservation(before, plan));
    VehicleTrunkSnapshot snap{};
    snap.bags = before;
    auto payload = ipc::build_inspect_json(snap, plan);
    CHECK(payload.find(R"("bag_count":1,)") != std::string::npos);
    CHECK(payload.find(R"("planned_carried_units":6,)") != std::string::npos);
    CHECK(payload.find(R"("carried":true)") != std::string::npos);
    CHECK(payload.find(R"("used":98800,)") != std::string::npos);
    // Preserve totals but overfill the jewelry category. The verifier must reject it.
    if (plan.simulated_after[0].items.size() == 4 && plan.simulated_after[1].items.size() == 3) {
        ++plan.simulated_after[0].items[2].quantity;
        --plan.simulated_after[1].items[1].quantity;
        CHECK(!verify_merge_plan_conservation(before, plan));
    }
}

void test_carried_split_and_stowed_donors()
{
    auto a = stash(0), b = stash(1), c = stash(2);
    a.items = {loot(1, 1, 10, 19, 5000)};
    b.items = {loot(2, 1, 10, 18, 5000), loot(3, 2, 20, 1, 1000)};
    c.carried = true;
    c.items = {loot(4, 1, 10, 7, 5000)};
    const auto plan = plan_trunk_consolidation({a,b,c});
    CHECK(plan.valid && plan.bags_before == 2 && plan.bags_after == 2);
    CHECK(plan.carried_units_moved == 3 && plan.total_units_moved == 4);
    CHECK(plan.simulated_after[2].total_quantity() == 4);
    CHECK(plan.simulated_after[0].category_weight(20) == 1000);
    CHECK(plan.simulated_after[0].category_weight(10) == 100000);
    CHECK(plan.simulated_after[1].category_weight(10) == 100000);
    CHECK(!plan_trunk_consolidation(plan.simulated_after).has_work);
    c.items = {loot(5, 3, 30, 1, 5000)};
    b.items = {loot(6, 3, 30, 1, 5000)};
    const auto emptied = plan_trunk_consolidation({a,b,c});
    CHECK(emptied.valid && emptied.bags_freed == 1 && emptied.bags_after == 1);
    CHECK(emptied.simulated_after[2].is_empty());
    CHECK(emptied.bags_to_remove.size() == 1 && emptied.bags_to_remove.front().bag_index == 1);
    CHECK(emptied.simulated_after[0].category_weight(30) == 10000);
    c.items[0].locked_or_equipped = true;
    CHECK(!plan_trunk_consolidation({a,c}).has_work);
    c.items[0].locked_or_equipped = false;
    a.max_distinct_slots = 1;
    CHECK(!plan_trunk_consolidation({a,c}).has_work);
}

void test_shared_budget_phase2_never_emits_zero_guid_donor()
{
    // Bag 0: 1/2 slots used, 80/100 weight (Item A = 80).
    // Bag 1: 1/2 slots used, 60/100 weight (Item B = 60).
    // Bag 2: 1/2 slots used, 10/100 weight (Item C = 10).
    // Phase 2 can move Item C into Bag 0 (80+10=90) or Bag 1 (60+10=70). Force Bag 0 full
    // in slot count first, or arrange so Bag 2 empties into Bag 1 (creating a zero-GUID stack
    // in Bag 1) and Bag 1 could otherwise try to empty into Bag 0.
    auto b0 = make_inv_bag(0, 0x11223344u, /*max_slots=*/3u, /*max_units=*/100);
    b0.items.push_back(make_stack(1, 0xA001u, 0xF001u, 15, 20, /*weight=*/5)); // 75/100
    // Fill Bag 0 so Item C (weight 30) doesn't fit in Bag 0, only in Bag 1!
    auto b1 = make_inv_bag(1, 0x11223344u, /*max_slots=*/3u, /*max_units=*/100);
    b1.items.push_back(make_stack(2, 0xB002u, 0xF002u, 10, 20, /*weight=*/2)); // 20/100
    auto b2 = make_inv_bag(2, 0x11223344u, /*max_slots=*/3u, /*max_units=*/100);
    b2.items.push_back(make_stack(3, 0xC003u, 0xF003u, 1, 5, /*weight=*/30)); // 30/100

    // Note: Bag 0 has 25 free, so Item C (30) moves from Bag 2 -> Bag 1 (now 50/100 with zero-GUID Item C).
    // Next, Phase 2 tries Bag 1 as donor into Bag 0. Item B (20) fits in Bag 0, Item C (30) does not,
    // AND even if Item C's weight were 10 (fits in Bag 0!), Bag 1 must NEVER emit a zero-GUID TransferOp!
    const MergePlan p1 = plan_trunk_consolidation({b0, b1, b2});
    CHECK(p1.valid);
    for (const auto& op : p1.item_transfers)
        CHECK(!op.src_item_guid.is_zero());

    // Direct regression case: Bag 0 has 25 free, Bag 1 has 10 weight (1 item), Bag 2 has 10 weight (1 item).
    // Suppose Bag 0 has a locked slot blocker so Bag 2 can't empty into Bag 0? Better:
    // Bag 0 cap 100 (weight 30 -> 70 free), Bag 1 cap 100 (weight 20 -> 80 free), Bag 2 cap 100 (weight 15).
    // Bag 2 fills Bag 0 first in normal order; force Bag 2 -> Bag 1 via max_distinct_slots on Bag 0?
    // Even simpler: Bag 0 has Item A (qty 2, weight 10 = 20, max_slots=3, max_units=50),
    // Bag 1 has Item B (qty 1, weight 10 = 10, max_slots=3, max_units=50),
    // Bag 2 has Item C (qty 1, weight 15 = 15) + Item D (qty 1, weight 20 = 20): total 35 > Bag 0's 30 free,
    // fits in Bag 1's 40 free -> Bag 2 drains completely into Bag 1 (giving Bag 1 zero-GUID C and D)!
    // Then Bag 1 (original B=10 + new C=15 + new D=20) is considered as donor for Bag 0 (30 free):
    // B + C = 25 would fit in Bag 0 if zero-GUID C were not blocked!
    auto d0 = make_inv_bag(0, 0x11223344u, /*max_slots=*/4u, /*max_units=*/50);
    d0.items.push_back(make_stack(10, 0xA001u, 0xF001u, 2, 10, /*weight=*/10)); // 20/50 (30 free)
    auto d1 = make_inv_bag(1, 0x11223344u, /*max_slots=*/4u, /*max_units=*/50);
    d1.items.push_back(make_stack(11, 0xB002u, 0xF002u, 1, 10, /*weight=*/10)); // 10/50 (40 free)
    auto d2 = make_inv_bag(2, 0x11223344u, /*max_slots=*/4u, /*max_units=*/50);
    d2.items.push_back(make_stack(12, 0xC003u, 0xF003u, 1, 10, /*weight=*/15));
    d2.items.push_back(make_stack(13, 0xD004u, 0xF004u, 1, 10, /*weight=*/20)); // 35/50
    // Sort order: d2 (70%), d0 (40%), d1 (20%) -> make d0 highest fill (50/60), d1 (10/60), d2 (35/60? no, lower than d1):
    // Use d0 (40/70 = 57%, 30 free), d1 (25/70 = 36%, 45 free), d2 (20/70 = 28%, 1 item wt 20).
    // Even direct: d0 has 1/2 slots (Item A full), d1 has 1/3 slots, d2 has 2 items (fits in d1, not d0's 1 free slot).
    auto s0 = make_inv_bag(0, 0x11223344u, /*max_slots=*/2u, /*max_units=*/100);
    s0.items.push_back(make_stack(20, 0xA001u, 0xF001u, 5, 10, /*weight=*/10)); // 50% (1 free slot)
    auto s1 = make_inv_bag(1, 0x11223344u, /*max_slots=*/4u, /*max_units=*/100);
    s1.items.push_back(make_stack(21, 0xB002u, 0xF002u, 4, 10, /*weight=*/10)); // 40% (3 free slots)
    auto s2 = make_inv_bag(2, 0x11223344u, /*max_slots=*/4u, /*max_units=*/100);
    s2.items.push_back(make_stack(22, 0xC003u, 0xF003u, 1, 10, /*weight=*/10));
    s2.items.push_back(make_stack(23, 0xD004u, 0xF004u, 1, 10, /*weight=*/10)); // 20% (2 items)
    const MergePlan p2 = plan_trunk_consolidation({s0, s1, s2});
    CHECK(p2.valid);
    CHECK(p2.bags_freed == 1u);
    for (const auto& op : p2.item_transfers)
        CHECK(!op.src_item_guid.is_zero());
    CHECK(verify_merge_plan_conservation({s0, s1, s2}, p2));
}

void test_locked_first_duplicate_stack_and_verifier_op_checks()
{
    // Destination bag has TWO stacks of (0xA001, 0xF001): first is locked (qty 5), second is unlocked (qty 6), cap 15.
    // Donor has qty 10 -> should top up unlocked sibling by exactly 4 (5 + 6 + 4 = 15), leaving 6 in donor.
    auto b0 = make_inv_bag(0, 0x11223344u, /*max_slots=*/4u);
    auto locked = make_stack(1, 0xA001u, 0xF001u, 5, 15);
    locked.locked_or_equipped = true;
    auto unlocked = make_stack(2, 0xA001u, 0xF001u, 6, 15);
    b0.items.push_back(locked);
    b0.items.push_back(unlocked);

    auto b1 = make_inv_bag(1, 0x11223344u, /*max_slots=*/4u);
    b1.items.push_back(make_stack(3, 0xA001u, 0xF001u, 10, 15));

    MergePlan plan = plan_trunk_consolidation({b0, b1});
    CHECK(plan.valid && plan.has_work);
    CHECK(plan.item_transfers.size() == 1u);
    CHECK(plan.item_transfers[0].move_quantity == 4);
    CHECK(plan.item_transfers[0].dst_item_guid == unlocked.guid);
    CHECK(verify_merge_plan_conservation({b0, b1}, plan));

    // Verifier must reject a tampered zero-GUID TransferOp.
    MergePlan bad_guid = plan;
    bad_guid.item_transfers[0].src_item_guid = {};
    CHECK(!verify_merge_plan_conservation({b0, b1}, bad_guid));

    // Verifier must reject a tampered move_quantity that diverges from simulated_after.
    MergePlan bad_qty = plan;
    bad_qty.item_transfers[0].move_quantity = 3;
    bad_qty.item_transfers[0].src_qty_after = 7;
    bad_qty.item_transfers[0].dst_qty_after = 9;
    CHECK(!verify_merge_plan_conservation({b0, b1}, bad_qty));

    // If ONLY a locked matching stack exists in dst, planner must NOT create a duplicate stack.
    auto b0_only_locked = make_inv_bag(0, 0x11223344u, /*max_slots=*/4u);
    b0_only_locked.items.push_back(locked);
    const MergePlan no_dup = plan_trunk_consolidation({b0_only_locked, b1});
    CHECK(no_dup.valid && !no_dup.has_work);
}

void test_carried_cash_moved_tracked_in_plan()
{
    TrunkBag stowed{};
    stowed.bag_index = 0u;
    stowed.storage_kind = BagStorageKind::AttachedObjectLootCash;
    stowed.entity_lo = 1u;
    stowed.loot_cash = 52000;
    stowed.max_loot_cash = 60000;

    TrunkBag carried{};
    carried.bag_index = 1u;
    carried.carried = true;
    carried.storage_kind = BagStorageKind::AttachedObjectLootCash;
    carried.entity_lo = 2u;
    carried.loot_cash = 15000;
    carried.max_loot_cash = 60000;

    const MergePlan plan = plan_trunk_consolidation({stowed, carried});
    CHECK(plan.valid && plan.has_work);
    CHECK(plan.total_cash_moved == 8000);
    CHECK(plan.carried_cash_moved == 8000);
    CHECK(plan.bags_freed == 0u);
    CHECK(verify_merge_plan_conservation({stowed, carried}, plan));
}

void test_config_hardening_gamepad_hotkeys_hud_and_categories()
{
    const std::string ini = R"(
[timing]
settle_delay_ms = -100
max_vehicle_distance_m = 99.0

[hotkeys]
combine_hotkey_vk = F6
inspect_hotkey_vk = None

[gamepad]
gamepad_enabled = true
gamepad_combine_buttons = L1+DOWN
gamepad_inspect_buttons = LB+RB

[hud]
hud_anchor = bottom_right
hud_inset_x_pct = 12.5
hud_inset_y_pct = 40.0

[categories]
0xCF6CFB06 = Fine Jewelry
0x12345678 = Gold Bars
)";

    Config cfg{};
    parse_config_ini(ini, cfg);
    CHECK(cfg.settle_delay_ms == 550u); // negative token rejected, keeps default
    CHECK(cfg.max_vehicle_distance_m == 25.0f); // clamped max
    CHECK(cfg.combine_hotkey_vk == 0x75u); // F6
    CHECK(vk_to_key_name(cfg.combine_hotkey_vk) == "F6");
    CHECK(cfg.inspect_hotkey_vk == 0u); // None
    CHECK(vk_to_key_name(cfg.inspect_hotkey_vk) == "None");
    CHECK(cfg.gamepad_enabled);
    CHECK(cfg.gamepad_combine_mask == (kGamepadLB | kGamepadDpadDown));
    CHECK(cfg.gamepad_inspect_mask == (kGamepadLB | kGamepadRB));
    CHECK(format_gamepad_chord(cfg.gamepad_combine_mask) == "LB+DPAD_DOWN");
    CHECK(format_gamepad_chord_short(cfg.gamepad_combine_mask) == "LB+DN");
    CHECK(cfg.hud_anchor == static_cast<uint8_t>(HudAnchor::BottomRight));
    CHECK(std::string(hud_anchor_name(cfg.hud_anchor)) == "bottom_right");
    CHECK(cfg.hud_inset_x_pct == 12.5f);
    CHECK(cfg.hud_inset_y_pct == 25.0f); // clamped max
    CHECK(resolve_category_label(0xCF6CFB06u, 0u, cfg) == "Fine Jewelry");
    CHECK(resolve_category_label(0x12345678u, 0u, cfg) == "Gold Bars");
    CHECK(resolve_category_label(0xF7F74450u, 0u, cfg) == "Narcotics");
    CHECK(resolve_category_label(0u, 0u, cfg) == "Unidentified");

    // Atomic file save + reload roundtrip.
    const auto tmp_path = (std::filesystem::temp_directory_path() / "trunk_combiner_unit_cfg.ini").string();
    CHECK(save_config_file(tmp_path, cfg));
    Config loaded{};
    CHECK(load_config_file(tmp_path, loaded));
    std::error_code ec;
    std::filesystem::remove(tmp_path, ec);
    CHECK(loaded.combine_hotkey_vk == 0x75u);
    CHECK(loaded.inspect_hotkey_vk == 0u);
    CHECK(loaded.gamepad_combine_mask == cfg.gamepad_combine_mask);
    CHECK(loaded.gamepad_inspect_mask == cfg.gamepad_inspect_mask);
    CHECK(loaded.hud_anchor == cfg.hud_anchor);
    CHECK(loaded.hud_inset_x_pct == 12.5f);
    CHECK(loaded.hud_inset_y_pct == 25.0f);
    CHECK(resolve_category_label(0x12345678u, 0u, loaded) == "Gold Bars");
}

void test_gamepad_chord_detector_edge_trigger()
{
    GamepadChordDetector det{};
    const uint16_t comb = kGamepadLB | kGamepadDpadDown;
    const uint16_t insp = kGamepadLB | kGamepadDpadUp;

    CHECK(det.update(0u, comb, insp) == GamepadAction::None);
    CHECK(det.update(kGamepadLB, comb, insp) == GamepadAction::None);
    CHECK(det.update(comb, comb, insp) == GamepadAction::Combine);
    // Holding the chord must NOT repeat.
    CHECK(det.update(comb, comb, insp) == GamepadAction::None);
    // Releasing DPAD_DOWN while still holding LB, then tapping DPAD_UP triggers Inspect once.
    CHECK(det.update(kGamepadLB, comb, insp) == GamepadAction::None);
    CHECK(det.update(insp, comb, insp) == GamepadAction::Inspect);
    CHECK(det.update(insp, comb, insp) == GamepadAction::None);
}

void test_ipc_json_hardening_and_rich_category_inspect()
{
    // Keys embedded inside string values must NOT be matched as real JSON fields.
    const std::string tricky =
        R"({"last_status":"fake \"dry_run\":true here","dry_run":false,"hud_inset_x_pct":12.5,"combine_hotkey_name":"F6"})";
    CHECK(ipc::json_get_bool(tricky, "dry_run") == false);
    CHECK(ipc::json_get_float(tricky, "hud_inset_x_pct").value_or(0.0) == 12.5);
    CHECK(ipc::json_get_string(tricky, "combine_hotkey_name").value_or("") == "F6");

    Config cfg{};
    cfg.category_labels[0x12345678u] = "Gold Bars";
    auto bag = stash(0);
    bag.locked_or_equipped = true;
    bag.lock_reason = "incomplete_scan";
    bag.items = {
        loot(1, 0x1111u, 0x12345678u, 3, 10000),
        loot(2, 0x2222u, 0u, 2, 100), // unidentified category
    };
    VehicleTrunkSnapshot snap{};
    snap.vehicle_valid = true;
    snap.distance_to_player = std::numeric_limits<float>::quiet_NaN();
    snap.bags = {bag};
    const MergePlan plan = plan_trunk_consolidation(snap.bags);
    const std::string json = ipc::build_inspect_json(snap, plan, cfg);
    CHECK(json.find("\"distance_m\":0,") != std::string::npos); // NaN sanitized
    CHECK(json.find("\"locked\":true") != std::string::npos);
    CHECK(json.find("\"lock_reason\":\"incomplete_scan\"") != std::string::npos);
    CHECK(json.find("\"name\":\"Gold Bars\"") != std::string::npos);
    CHECK(json.find("\"remaining\":69800") != std::string::npos); // 100000 - (30000 + 200 unid)
    CHECK(json.find("\"unidentified_items\":2") != std::string::npos);
    CHECK(json.find("\"unidentified_weight\":200") != std::string::npos);
}

} // namespace

int main()
{
    test_two_partial_bags_merge_into_one_and_free_slot();
    test_three_partial_bags_pack_fullest_first_and_free_smallest();
    test_mixed_loot_slots_phase2_frees_donor_bag();
    test_never_bypasses_per_slot_cap_with_duplicate_stacks();
    test_no_pointless_shuffle_when_donor_cannot_be_emptied();
    test_respects_vanilla_volume_limit_and_unknown_cap_safety();
    test_attached_object_loot_cash_consolidation();
    test_never_deletes_originally_empty_bag_or_locked_bag();
    test_variant_isolation_vs_cross_variant_option();
    test_config_roundtrip_and_clamping();
    test_ipc_json_helpers();
    test_gta6_unlimited_per_stack_bounded_by_bag_total_units();
    test_refuses_unlimited_per_stack_when_bag_cap_unknown();
    test_variable_capacity_bags_pack_into_largest_capacity_first();
    test_script_guid_half_swap_matches_0x010ff7b0();
    test_fingerprint_detects_quantity_and_bag_changes();
    test_overfilled_jewelry_allows_other_categories();
    test_one_trunk_slot_and_carried_bag();
    test_carried_split_and_stowed_donors();
    test_vanilla_19_size_tags_exact_weights();
    test_vanilla_mixed_loot_100k_packing_and_32_percent_match();
    test_vanilla_98800_snap_full_behavior();
    test_preexisting_overfilled_bag_untouched_while_others_merge();
    test_untagged_zero_weight_unlimited_items_refused_safely();
    test_shared_budget_phase2_never_emits_zero_guid_donor();
    test_locked_first_duplicate_stack_and_verifier_op_checks();
    test_carried_cash_moved_tracked_in_plan();
    test_config_hardening_gamepad_hotkeys_hud_and_categories();
    test_gamepad_chord_detector_edge_trigger();
    test_ipc_json_hardening_and_rich_category_inspect();

    if (g_failures > 0) {
        std::fprintf(stderr, "TOTAL FAILURES: %d\n", g_failures);
        return EXIT_FAILURE;
    }
    std::printf("All trunk_bag_combiner unit tests PASSED (30/30).\n");
    return EXIT_SUCCESS;
}

#include "trunk_combiner/vehicle_trunk_scanner.hpp"

#include <vise_natives.hpp>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
using namespace trunk_combiner;

constexpr uint32_t slot = 0xE2F17C38u;
constexpr uint32_t vehicle_inv = 0xC0000003u;
constexpr Guid16 source{{1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16}};
constexpr Guid16 parent{{17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32}};

void check(bool ok, int line)
{
    if (!ok) {
        std::fprintf(stderr, "Inventory transfer regression at line %d\n", line);
        std::exit(EXIT_FAILURE);
    }
}
#define CHECK(expr) check((expr), __LINE__)

struct Probe {
    unsigned calls = 0;
    unsigned reject_at = 0;
    unsigned remove_calls = 0;
    uint32_t source_inventory = 101;
    uint64_t quantity = 2;
    uint32_t mock_bag_child_count = 0;
};

vise_status_t VISE_CALL invoke(void* ctx, uint64_t hash, vise_native_ctx_v1* call)
{
    auto& probe = *static_cast<Probe*>(ctx);
    if (hash == vise::natives::INVENTORY::INVENTORY_GET_INVENTORY_ITEM) {
        auto* out_rec = reinterpret_cast<uint8_t*>(call->args[2]);
        std::memset(out_rec, 0, 128u);
        std::memcpy(out_rec + 0x38u, &probe.mock_bag_child_count, sizeof(probe.mock_bag_child_count));
        call->return_count = 1u;
        call->returns[0] = 1u;
        return VISE_OK;
    }
    if (hash == vise::natives::INVENTORY::_REMOVE_INVENTORY_ITEM_BY_GUID) {
        ++probe.remove_calls;
        call->return_count = 1u;
        call->returns[0] = 1u;
        return VISE_OK;
    }
    ++probe.calls;
    CHECK(hash == vise::natives::INVENTORY::_INVENTORY_TRANSFER_ITEM);
    CHECK(call->arg_count == 7u);
    const auto* a = call->args;
    CHECK(a[0] == probe.source_inventory && a[1] == vehicle_inv);
    // Check scalar positions before reading any pointers. In 1.1.0 the game
    // was given the loot slot hash in place of the second GUID pointer.
    CHECK(a[3] == probe.quantity);
    CHECK(a[5] == slot);
    CHECK(a[2] && a[4] && a[4] != slot && a[6]);
    constexpr uint8_t packed_source[] = {5,6,7,8,1,2,3,4,13,14,15,16,9,10,11,12};
    constexpr uint8_t packed_parent[] = {21,22,23,24,17,18,19,20,29,30,31,32,25,26,27,28};
    CHECK(std::memcmp(reinterpret_cast<void*>(a[2]), packed_source, 16) == 0);
    CHECK(std::memcmp(reinterpret_cast<void*>(a[4]), packed_parent, 16) == 0);
    std::memset(reinterpret_cast<void*>(a[6]), 0x5a, 16);
    call->return_count = 1;
    call->returns[0] = probe.calls == probe.reject_at ? 0 : 1;
    return VISE_OK;
}
} // namespace

int main()
{
    Probe probe{};
    vise_host_api_v1 api{};
    api.size = sizeof(api);
    api.abi_major = VISE_ABI_MAJOR;
    api.abi_minor = VISE_ABI_MINOR;
    api.ctx = &probe;
    api.invoke_native = invoke;
    const vise::Host host(&api);
    VehicleTrunkSnapshot snap{};
    snap.bags.resize(2);
    auto& dst = snap.bags[0];
    auto& src = snap.bags[1];
    dst.bag_guid = parent;
    dst.content_inv_id = static_cast<int32_t>(vehicle_inv);
    src.bag_index = 1;
    src.content_inv_id = 101;
    src.carried = true;
    src.per_category = dst.per_category = true;
    src.max_total_units = dst.max_total_units = 100000;
    LootStack jewelry{};
    jewelry.guid = source;
    jewelry.item_hash = 0x38AA25DFu;
    jewelry.category_hash = 0xCF6CFB06u;
    jewelry.slot_hash = slot;
    jewelry.quantity = 6;
    jewelry.max_quantity = 99;
    jewelry.unit_weight = 5000;
    src.items.push_back(jewelry);
    jewelry.item_hash = 0x0E75D177u;
    jewelry.guid.bytes[0] = 42;
    jewelry.quantity = 18;
    dst.items.push_back(jewelry);

    auto plan = plan_trunk_consolidation(snap.bags);
    CHECK(plan.valid && plan.item_transfers.size() == 1);
    CHECK(plan.item_transfers.front().creates_new_stack);
    ScarlettInventoryEngine engine{};
    Config cfg{};
    cfg.dry_run = true;
    auto report = execute_merge_plan(host, engine, snap, plan, cfg);
    CHECK(report.ok && report.carried_units_moved == 2 && probe.calls == 0);
    cfg.dry_run = false;
    report = execute_merge_plan(host, engine, snap, plan, cfg);
    CHECK(report.ok && report.carried_units_moved == 2 && probe.calls == 1);

    // A new stack inside the same vehicle uses the same native argument order.
    probe.source_inventory = vehicle_inv;
    src.content_inv_id = dst.content_inv_id;
    src.carried = false;
    plan = plan_trunk_consolidation(snap.bags);
    report = execute_merge_plan(host, engine, snap, plan, cfg);
    CHECK(report.ok && report.units_moved == 2 && probe.calls == 2);

    // Six planned moves, one success, one rejection. Further moves and
    // deletion must not be dispatched after the first rejection.
    plan.item_transfers.resize(6, plan.item_transfers.front());
    plan.cash_transfers.emplace_back();
    plan.bags_to_remove.emplace_back();
    probe.calls = 0;
    probe.reject_at = 2;
    report = execute_merge_plan(host, engine, snap, plan, cfg);
    CHECK(!report.ok && probe.calls == 2 && report.transfers_applied == 1);
    CHECK(report.transfers_failed == 1 && report.units_moved == 2 && report.bags_freed == 0);
    auto op = plan.item_transfers.front();
    op.dst_parent_guid = {};
    CHECK(!inv_natives::transfer_item_native(host, op));
    op.dst_parent_guid = parent;
    op.move_quantity = op.src_qty_before + 1;
    CHECK(!inv_natives::transfer_item_native(host, op));
    CHECK(probe.calls == 2);
    probe.quantity = 0x100000002ull;
    op.src_qty_before = op.move_quantity = static_cast<int64_t>(probe.quantity);
    CHECK(inv_natives::transfer_item_native(host, op));

    // Verify InvItemRecord128 un-swaps script-packed GUIDs into canonical raw order.
    {
        InvItemRecord128 rec{};
        const Guid16 script_g = swap_script_guid_halves(source);
        const Guid16 script_p = swap_script_guid_halves(parent);
        std::memcpy(rec.raw.data() + 0x00u, script_g.bytes.data(), 16u);
        std::memcpy(rec.raw.data() + 0x14u, script_p.bytes.data(), 16u);
        CHECK(rec.guid() == source);
        CHECK(rec.parent_guid() == parent);
    }

    // Verify ScarlettInventoryEngine::read_ysc_entity_array handles valid & invalid buffers.
    {
        alignas(16) uint8_t buf[0x28 + 32]{};
        const uint32_t cnt = 2u, cap = 2u, esize = 16u;
        const uint64_t h0_lo = 0x1111u, h0_hi = 0x2222u, h1_lo = 0x3333u, h1_hi = 0x4444u;
        std::memcpy(buf + 0x08u, &cnt, 4u);
        std::memcpy(buf + 0x0Cu, &cap, 4u);
        std::memcpy(buf + 0x10u, &esize, 4u);
        std::memcpy(buf + 0x28u, &h0_lo, 8u);
        std::memcpy(buf + 0x30u, &h0_hi, 8u);
        std::memcpy(buf + 0x38u, &h1_lo, 8u);
        std::memcpy(buf + 0x40u, &h1_hi, 8u);
        std::vector<vise::NativeHandle> out;
        CHECK(ScarlettInventoryEngine::read_ysc_entity_array(
            reinterpret_cast<uint64_t>(buf), out));
        CHECK(out.size() == 2u && out[0].lo == h0_lo && out[1].hi == h1_hi);
        // Bad element size rejected cleanly.
        const uint32_t bad_esize = 8u;
        std::memcpy(buf + 0x10u, &bad_esize, 4u);
        CHECK(!ScarlettInventoryEngine::read_ysc_entity_array(
            reinterpret_cast<uint64_t>(buf), out));
    }

    // Native-only fallback bag removal: defers while child_count > 0, then confirms via retry.
    {
        probe.calls = 0;
        probe.reject_at = 0;
        probe.remove_calls = 0;
        probe.quantity = 2;
        probe.source_inventory = vehicle_inv;
        probe.mock_bag_child_count = 1u;

        src.bag_guid = source;
        src.owner_inv_id = static_cast<int32_t>(vehicle_inv);
        src.content_inv_id = static_cast<int32_t>(vehicle_inv);
        src.carried = false;
        src.items[0].quantity = 2;

        auto rem_plan = plan_trunk_consolidation(snap.bags);
        CHECK(rem_plan.valid && rem_plan.bags_to_remove.size() == 1u);
        auto rem_report = execute_merge_plan(host, engine, snap, rem_plan, cfg);
        CHECK(!rem_report.ok && rem_report.removals_unconfirmed == 1u);
        CHECK(rem_report.pending_removals.size() == 1u && probe.remove_calls == 0u);

        // Once the async transaction finishes draining the bag, retry confirms removal.
        probe.mock_bag_child_count = 0u;
        uint32_t newly_freed = 0u;
        confirm_or_retry_removals(host, engine, rem_report.pending_removals, newly_freed);
        CHECK(newly_freed == 1u && rem_report.pending_removals.empty() && probe.remove_calls == 1u);
    }

    return EXIT_SUCCESS;
}

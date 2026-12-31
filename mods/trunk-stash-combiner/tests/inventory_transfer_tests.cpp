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
    uint32_t source_inventory = 101;
    uint64_t quantity = 2;
};

vise_status_t VISE_CALL invoke(void* ctx, uint64_t hash, vise_native_ctx_v1* call)
{
    auto& probe = *static_cast<Probe*>(ctx);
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
    return EXIT_SUCCESS;
}

-- Offline VISE mod-test suite for trunk_bag_combiner Luau companion.
-- Run with: python <VISE>/scripts/vise-manage.py test ./mods/trunk-stash-combiner/package

local T = require("vise_test")

T.test("emits initial state handshake and responds to F8 / F9 hotkeys", function()
    T.wait(50)
    local initial = T.events("trunk_combiner:cmd_get_state")
    T.truthy(#initial >= 1)

    T.clear_events()
    T.press("F8")
    T.wait(50)
    local combine_evts = T.events("trunk_combiner:cmd_combine")
    T.equal(#combine_evts, 1)
    T.equal(combine_evts[1].payload.dry_run, false)

    T.clear_events()
    T.press("F9")
    T.wait(50)
    local inspect_evts = T.events("trunk_combiner:cmd_inspect")
    T.equal(#inspect_evts, 1)

    -- A late inspection must not unlock the original F8 request.
    vise.events.emit("trunk_combiner:inspect_data", { veh_valid = true, bag_count = 2 })
    T.press("F8")
    T.wait(50)
    T.equal(#T.events("trunk_combiner:cmd_combine"), 0)
    vise.events.emit("trunk_combiner:result", { ok = true, bags_before = 2, bags_after = 2 })
    T.wait(50)
    T.press("F8")
    T.wait(50)
    T.equal(#T.events("trunk_combiner:cmd_combine"), 1)
    vise.events.emit("trunk_combiner:result", { ok = true, bags_before = 2, bags_after = 2 })
end)

T.test("handles plugin state, result, and inspect broadcasts without errors", function()
    vise.events.emit("trunk_combiner:state", {
        natives_live = true,
        engine_1021_verified = true,
        tx_pipeline_ready = true,
        commit_hook_active = true,
        auto_combine = true,
        combines_completed = 2,
        total_bags_freed = 2,
        last_status = "Ready",
    })
    vise.events.emit("trunk_combiner:result", {
        ok = true,
        dry_run = false,
        bags_before = 3,
        bags_after = 2,
        bags_freed = 1,
        units_moved = 12,
        cash_moved = 0,
        summary = "Combined 3 -> 2 bags (1 slot freed)",
    })
    vise.events.emit("trunk_combiner:inspect_data", {
        veh_valid = true,
        veh_model = "0xF061C09618DF81F2", -- vise-validate: model-hash
        veh_inv_id = 123,
        boot_angle = 1.0,
        bag_count = 2,
        planned_transfers = 1,
        planned_bags_freed = 1,
        bags = {
            { idx = 0, kind = "veh_inv_container", item_hash = "0x11223344", stacks = 2, units = 18, weight_pts = 90000, max_weight_pts = 100000, fill_pct = 90 },
            { idx = 1, kind = "attached_obj_cash", item_hash = "0x55667788", cash = 42500, weight_pts = 0, max_weight_pts = 0, fill_pct = 71 },
        },
    })
    T.wait(50)
    T.logged("trunk_bag_combiner Luau UI loaded")
end)

-- Offline VISE mod-test suite for trunk_bag_combiner Luau companion.
-- Run with: python <VISE>/scripts/vise-manage.py test ./mods/trunk-stash-combiner/package

local T = require("vise_test")

T.test("emits initial state handshake and responds to configurable hotkeys", function()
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

    -- A late inspection must not unlock the original combine request.
    vise.events.emit("trunk_combiner:inspect_data", { veh_valid = true, bag_count = 2 })
    T.press("F8")
    T.wait(50)
    T.equal(#T.events("trunk_combiner:cmd_combine"), 0)
    vise.events.emit("trunk_combiner:result", { ok = true, bags_before = 2, bags_after = 2 })
    T.wait(50)

    -- Rebind hotkeys from plugin state and verify the new key triggers instead of F8.
    vise.events.emit("trunk_combiner:state", {
        combine_hotkey_name = "F6",
        inspect_hotkey_name = "F7",
        settle_delay_ms = 4000,
        hud_anchor = 2,
        hud_inset_x_pct = 12.5,
        hud_inset_y_pct = 5,
    })
    T.clear_events()
    T.press("F8")
    T.wait(50)
    T.equal(#T.events("trunk_combiner:cmd_combine"), 0)

    T.press("F6")
    T.wait(50)
    T.equal(#T.events("trunk_combiner:cmd_combine"), 1)
    vise.events.emit("trunk_combiner:result", { ok = true, bags_before = 2, bags_after = 2 })

    T.clear_events()
    T.press("F7")
    T.wait(50)
    T.equal(#T.events("trunk_combiner:cmd_inspect"), 1)

    -- Restore default F8/F9 for subsequent tests.
    vise.events.emit("trunk_combiner:state", {
        combine_hotkey_name = "F8",
        inspect_hotkey_name = "F9",
    })
end)

T.test("handles plugin state, carried cash results, and rich category inspection safely", function()
    vise.events.emit("trunk_combiner:state", {
        natives_live = true,
        gameplay_ready = true,
        engine_1021_verified = true,
        tx_pipeline_ready = true,
        commit_hook_active = true,
        engine_faulted = false,
        auto_combine = true,
        category_top_up = true,
        gamepad_enabled = true,
        gamepad_connected = true,
        last_input_gamepad = true,
        gamepad_combine_chord = "LB+DPAD_DOWN",
        gamepad_inspect_chord = "LB+DPAD_UP",
        gamepad_combine_short = "LB+DN",
        gamepad_inspect_short = "LB+UP",
        hud_anchor = 1,
        hud_inset_x_pct = 25,
        hud_inset_y_pct = 4,
        combines_completed = 2,
        total_bags_freed = 2,
        last_status = "Ready",
    })
    vise.events.emit("trunk_combiner:result", {
        ok = true,
        dry_run = false,
        has_carried = true,
        bags_before = 1,
        bags_after = 1,
        bags_freed = 0,
        transfers_applied = 1,
        units_moved = 0,
        carried_units_moved = 0,
        cash_moved = 5000,
        carried_cash_moved = 5000,
        summary = "Combined 1 -> 1 bags (0 slot(s) freed, $5000 packed)",
    })
    vise.events.emit("trunk_combiner:result", {
        ok = true,
        dry_run = false,
        has_carried = false,
        bags_before = 0,
        bags_after = 0,
        bags_freed = 0,
        transfers_applied = 0,
        summary = "No compatible loot fits in the available trunk bags",
    })
    vise.events.emit("trunk_combiner:inspect_data", {
        veh_valid = true,
        veh_model = "0xF061C09618DF81F2", -- vise-validate: model-hash
        veh_inv_id = 123,
        boot_angle = 1.0,
        bag_count = 2,
        has_carried = true,
        planned_transfers = 1,
        planned_bags_freed = 0,
        planned_carried_units = 2,
        planned_carried_cash = 0,
        bags = {
            {
                idx = 0,
                carried = false,
                locked = false,
                kind = "veh_inv_container",
                item_hash = "0x11223344",
                stacks = 2,
                units = 18,
                weight_pts = 90000,
                max_weight_pts = 100000,
                fill_pct = 90,
                unidentified_items = 1,
                unidentified_weight = 100,
                categories = {
                    { hash = "0xCF6CFB06", name = "Jewelry", used = 90000, remaining = 10000, max = 100000, items = 18, stacks = 2, size_tag = 0x57ADE6F1, full = false },
                },
            },
            {
                idx = 1,
                carried = false,
                locked = true,
                lock_reason = "incomplete_scan",
                kind = "veh_inv_container",
                item_hash = "0x55667788",
                stacks = 1,
                units = 1,
                weight_pts = 0,
                max_weight_pts = 0,
                fill_pct = 0,
                categories = {
                    { hash = "0x12345678", name = "Gold Bars", used = 5000, remaining = 0, max = 0, items = 1, stacks = 1, size_tag = 0, full = false },
                },
            },
        },
    })
    T.wait(50)
    T.logged("trunk_bag_combiner Luau UI loaded")
end)

-- Trunk Stash Combiner — VISE Luau HUD, Menu & Live Trunk Inspector Companion
--
-- Pairs with plugins/trunk_bag_combiner.asi over VISE's ABI 1.3 event bus:
--   - Configurable hotkeys (default F8 combine / F9 inspect) + optional XInput gamepad chords
--   - VISE Menu -> "Trunk Stash Combiner" floating panel for live settings, HUD layout & inspector

local EVT_CMD_COMBINE       = "trunk_combiner:cmd_combine"
local EVT_CMD_INSPECT       = "trunk_combiner:cmd_inspect"
local EVT_CMD_SET_CONFIG    = "trunk_combiner:cmd_set_config"
local EVT_CMD_GET_STATE     = "trunk_combiner:cmd_get_state"
local EVT_CMD_RESET_STATS   = "trunk_combiner:cmd_reset_stats"
local EVT_CMD_RELOAD_CONFIG = "trunk_combiner:cmd_reload_config"
local EVT_UI_DISCONNECT     = "trunk_combiner:ui_disconnect"

local EVT_STATE             = "trunk_combiner:state"
local EVT_RESULT            = "trunk_combiner:result"
local EVT_INSPECT_DATA      = "trunk_combiner:inspect_data"

local HOTKEY_PRESETS = {
    "None",
    "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12",
    "Insert", "Home", "End", "PageUp", "PageDown",
}

local GAMEPAD_PRESETS = {
    "None",
    "LB+DPAD_DOWN",
    "LB+DPAD_UP",
    "LB+DPAD_LEFT",
    "LB+DPAD_RIGHT",
    "LB+RB",
    "RB+DPAD_DOWN",
    "RB+DPAD_UP",
    "L3+R3",
}

local HUD_ANCHOR_LABELS = {
    [0] = "Right-Mid",
    [1] = "Top-Right",
    [2] = "Bottom-Right",
    [3] = "Top-Left",
    [4] = "Bottom-Left",
}

local function format_int(amount: number?): string
    local n = math.floor(tonumber(amount) or 0)
    local sign = ""
    if n < 0 then
        sign = "-"
        n = -n
    end
    local out = tostring(n)
    while true do
        local next_s, k = string.gsub(out, "^(%d+)(%d%d%d)", "%1,%2")
        out = next_s
        if k == 0 then
            break
        end
    end
    return sign .. out
end

local function format_cash(amount: number?): string
    local n = math.floor(tonumber(amount) or 0)
    if n < 0 then
        return "-$" .. format_int(-n)
    end
    return "$" .. format_int(n)
end

local function cycle_option(list: { string }, current: string, step: number): string
    local idx = 1
    for i, val in ipairs(list) do
        if val == current then
            idx = i
            break
        end
    end
    local next_idx = ((idx - 1 + step) % #list) + 1
    return list[next_idx]
end

local function kind_label(kind: string?): string
    if kind == "veh_inv_container" then
        return "Trunk Inv"
    elseif kind == "attached_obj_inv" then
        return "Attached Inv"
    elseif kind == "attached_obj_cash" then
        return "Loot Cash"
    end
    return "Container"
end

local function format_lock_suffix(bag: any): string
    if bag.locked ~= true then
        return ""
    end
    local reason = tostring(bag.lock_reason or "")
    if reason ~= "" then
        return " [LOCKED: " .. reason .. "]"
    end
    return " [LOCKED]"
end

local function format_bag_line(bag: any): string
    local idx = tonumber(bag.idx) or 0
    local kind = if bag.carried then "Carried" else kind_label(bag.kind)
    local item_h = tostring(bag.item_hash or "0x00000000")
    local cash = tonumber(bag.cash) or 0
    local units = tonumber(bag.units) or 0
    local stacks = tonumber(bag.stacks) or 0
    local fill_pct = tonumber(bag.fill_pct)
    local max_weight_pts = tonumber(bag.max_weight_pts) or 0
    local lock_txt = format_lock_suffix(bag)

    if bag.kind == "attached_obj_cash" then
        return string.format("#%d [%s] %s  %s%s", idx, kind, item_h, format_cash(cash), lock_txt)
    end
    if type(bag.categories) == "table" then
        local cat_cnt = #bag.categories
        local header = if bag.carried then "Carried bag" else "Bag #" .. idx
        return string.format("%s  |  %d item(s), %d cat(s)%s", header, units, cat_cnt, lock_txt)
    end
    if max_weight_pts > 0 and fill_pct ~= nil then
        return string.format(
            "#%d [%s] %s  %d%% (%d stack(s), %d unit(s))%s",
            idx,
            kind,
            item_h,
            math.floor(fill_pct + 0.5),
            stacks,
            units,
            lock_txt
        )
    end
    return string.format("#%d [%s] %s  %d stack(s), %d unit(s)%s", idx, kind, item_h, stacks, units, lock_txt)
end

local function engine_badge(st: any): string
    if not st.plugin_connected then
        return "Waiting for trunk_bag_combiner.asi..."
    end
    if not st.natives_live then
        return "Offline Host (UI Preview)"
    end
    local suffix = ""
    if st.engine_faulted and type(st.fault_summary) == "string" and st.fault_summary ~= "" then
        suffix = " [Fault: " .. st.fault_summary .. "]"
    end
    if st.engine_1021_verified and st.tx_pipeline_ready then
        if st.commit_hook_active then
            return "1.0.2.1 Verified (TX + Stow Hook)" .. suffix
        end
        return "1.0.2.1 Verified (TX + Poll)" .. suffix
    end
    if st.engine_1021_verified then
        return "1.0.2.1 Verified (Direct Inv)" .. suffix
    end
    return "Native Fallback Mode" .. suffix
end

local function load_bool(key: string, default_val: boolean): boolean
    local saved = vise.storage.get(key)
    if type(saved) == "boolean" then
        return saved
    end
    return default_val
end

local function load_int(key: string, default_val: number, min_v: number, max_v: number): number
    local saved = vise.storage.get(key)
    if type(saved) == "number" then
        return math.clamp(math.floor(saved), min_v, max_v)
    end
    return default_val
end

local function load_num(key: string, default_val: number, min_v: number, max_v: number): number
    local saved = vise.storage.get(key)
    if type(saved) == "number" then
        return math.clamp(saved, min_v, max_v)
    end
    return default_val
end

local function load_str(key: string, default_val: string): string
    local saved = vise.storage.get(key)
    if type(saved) == "string" and saved ~= "" then
        return saved
    end
    return default_val
end

local legacy_inset = load_num("hud_inset", 0, 0, 30)

local state = vise.hot.take() or {
    plugin_connected = false,
    natives_live = false,
    gameplay_ready = false,
    engine_1021_verified = false,
    tx_pipeline_ready = false,
    commit_hook_active = false,
    engine_faulted = false,
    fault_summary = "",

    auto_combine = load_bool("auto_combine", true),
    remove_empty_bags = load_bool("remove_empty_bags", true),
    dry_run = load_bool("dry_run", false),
    notify_hud = load_bool("notify_hud", true),
    auto_detect_bags = load_bool("auto_detect_bags", true),
    verbose_log = load_bool("verbose_log", false),
    supports_categories = false,
    category_top_up = load_bool("category_top_up", true),
    merge_across_bag_variants = load_bool("merge_across_bag_variants", true),
    settle_delay_ms = load_int("settle_delay_ms", 550, 150, 5000),
    max_vehicle_distance_m = load_num("max_vehicle_distance_m", 7.5, 2.0, 25.0),
    stash_bag_capacity_points = load_int("stash_bag_capacity_points", 100000, 10000, 10000000),
    show_compact_badge = load_bool("show_compact_badge", false),

    combine_hotkey_name = load_str("combine_hotkey_name", "F8"),
    inspect_hotkey_name = load_str("inspect_hotkey_name", "F9"),

    gamepad_enabled = load_bool("gamepad_enabled", true),
    gamepad_connected = false,
    last_input_gamepad = false,
    gamepad_combine_chord = load_str("gamepad_combine_chord", "LB+DPAD_DOWN"),
    gamepad_inspect_chord = load_str("gamepad_inspect_chord", "LB+DPAD_UP"),
    gamepad_combine_short = "LB+DN",
    gamepad_inspect_short = "LB+UP",

    hud_anchor = load_int("hud_anchor", 0, 0, 4),
    hud_inset_x_pct = load_num("hud_inset_x_pct", legacy_inset, 0, 30),
    hud_inset_y_pct = load_num("hud_inset_y_pct", legacy_inset, 0, 25),

    combines_completed = 0,
    total_bags_freed = 0,
    total_units_moved = 0,
    total_cash_moved = 0,
    last_status = "Initializing...",

    inspect = nil,
}

state.hud_anchor = math.clamp(math.floor(tonumber(state.hud_anchor) or 0), 0, 4)
state.hud_inset_x_pct = math.clamp(tonumber(state.hud_inset_x_pct) or 0, 0, 30)
state.hud_inset_y_pct = math.clamp(tonumber(state.hud_inset_y_pct) or 0, 0, 25)

vise.hot.keep(function()
    return state
end)

local pending_combine = false
local pending_combine_dry = false
local pending_inspect = false
local pending_push_config = false
local pending_reset_stats = false
local pending_reload_config = false
local handshake_sent = false

local inspect_requested = false
local STRIP_SECONDS = 4.5
local BUSY_DELAY = 0.15
local toast = nil
local waiting = nil

local function active_combine_badge(): string
    if state.last_input_gamepad and state.gamepad_enabled and state.gamepad_combine_short ~= "OFF" then
        return state.gamepad_combine_short
    end
    if state.combine_hotkey_name ~= "" and state.combine_hotkey_name ~= "None" then
        return state.combine_hotkey_name
    end
    if state.gamepad_enabled and state.gamepad_combine_short ~= "OFF" then
        return state.gamepad_combine_short
    end
    return "PACK"
end

local function active_inspect_badge(): string
    if state.last_input_gamepad and state.gamepad_enabled and state.gamepad_inspect_short ~= "OFF" then
        return state.gamepad_inspect_short
    end
    if state.inspect_hotkey_name ~= "" and state.inspect_hotkey_name ~= "None" then
        return state.inspect_hotkey_name
    end
    if state.gamepad_enabled and state.gamepad_inspect_short ~= "OFF" then
        return state.gamepad_inspect_short
    end
    return "INSP"
end

-- Keep the current opacity across changes so the strip never flashes or jumps.
local function show_strip(next_strip)
    if state.notify_hud then
        next_strip.age = 0
        next_strip.alpha = if toast then toast.alpha else 0
        toast = next_strip
    end
end

local function count_label(count, noun)
    return count .. " " .. noun .. (if count == 1 then "" else "S")
end

local function status(title, tone, accent)
    show_strip({title = title, tone = tone, accent = accent})
end

local function save_local_prefs()
    vise.storage.set("auto_combine", state.auto_combine)
    vise.storage.set("remove_empty_bags", state.remove_empty_bags)
    vise.storage.set("dry_run", state.dry_run)
    vise.storage.set("notify_hud", state.notify_hud)
    vise.storage.set("auto_detect_bags", state.auto_detect_bags)
    vise.storage.set("verbose_log", state.verbose_log)
    vise.storage.set("category_top_up", state.category_top_up)
    vise.storage.set("merge_across_bag_variants", state.merge_across_bag_variants)
    vise.storage.set("settle_delay_ms", state.settle_delay_ms)
    vise.storage.set("max_vehicle_distance_m", state.max_vehicle_distance_m)
    vise.storage.set("stash_bag_capacity_points", state.stash_bag_capacity_points)
    vise.storage.set("show_compact_badge", state.show_compact_badge)
    vise.storage.set("combine_hotkey_name", state.combine_hotkey_name)
    vise.storage.set("inspect_hotkey_name", state.inspect_hotkey_name)
    vise.storage.set("gamepad_enabled", state.gamepad_enabled)
    vise.storage.set("gamepad_combine_chord", state.gamepad_combine_chord)
    vise.storage.set("gamepad_inspect_chord", state.gamepad_inspect_chord)
    vise.storage.set("hud_anchor", state.hud_anchor)
    vise.storage.set("hud_inset_x_pct", state.hud_inset_x_pct)
    vise.storage.set("hud_inset_y_pct", state.hud_inset_y_pct)
end

vise.events.on(EVT_STATE, function(payload: any)
    if type(payload) ~= "table" then
        return
    end
    state.plugin_connected = true
    if type(payload.natives_live) == "boolean" then
        state.natives_live = payload.natives_live
    end
    if type(payload.gameplay_ready) == "boolean" then
        state.gameplay_ready = payload.gameplay_ready
    end
    if type(payload.engine_1021_verified) == "boolean" then
        state.engine_1021_verified = payload.engine_1021_verified
    end
    if type(payload.tx_pipeline_ready) == "boolean" then
        state.tx_pipeline_ready = payload.tx_pipeline_ready
    end
    if type(payload.commit_hook_active) == "boolean" then
        state.commit_hook_active = payload.commit_hook_active
    end
    if type(payload.engine_faulted) == "boolean" then
        state.engine_faulted = payload.engine_faulted
    end
    if type(payload.fault_summary) == "string" then
        state.fault_summary = payload.fault_summary
    end
    if type(payload.auto_combine) == "boolean" then
        state.auto_combine = payload.auto_combine
    end
    if type(payload.remove_empty_bags) == "boolean" then
        state.remove_empty_bags = payload.remove_empty_bags
    end
    if type(payload.dry_run) == "boolean" then
        state.dry_run = payload.dry_run
    end
    if type(payload.notify_hud) == "boolean" then
        state.notify_hud = payload.notify_hud
        if not state.notify_hud then
            toast = nil
        end
    end
    if type(payload.auto_detect_bags) == "boolean" then
        state.auto_detect_bags = payload.auto_detect_bags
    end
    if type(payload.verbose_log) == "boolean" then
        state.verbose_log = payload.verbose_log
    end
    if type(payload.category_top_up) == "boolean" then
        state.supports_categories = true
        state.category_top_up = payload.category_top_up
    end
    if type(payload.merge_across_bag_variants) == "boolean" then
        state.merge_across_bag_variants = payload.merge_across_bag_variants
    end
    if type(payload.settle_delay_ms) == "number" then
        state.settle_delay_ms = math.clamp(math.floor(payload.settle_delay_ms), 150, 5000)
    end
    if type(payload.max_vehicle_distance_m) == "number" then
        state.max_vehicle_distance_m = math.clamp(payload.max_vehicle_distance_m, 2.0, 25.0)
    end
    if type(payload.stash_bag_capacity_points) == "number" then
        state.stash_bag_capacity_points = math.clamp(math.floor(payload.stash_bag_capacity_points), 10000, 10000000)
    end
    if type(payload.combine_hotkey_name) == "string" then
        state.combine_hotkey_name = payload.combine_hotkey_name
    end
    if type(payload.inspect_hotkey_name) == "string" then
        state.inspect_hotkey_name = payload.inspect_hotkey_name
    end
    if type(payload.gamepad_enabled) == "boolean" then
        state.gamepad_enabled = payload.gamepad_enabled
    end
    if type(payload.gamepad_connected) == "boolean" then
        state.gamepad_connected = payload.gamepad_connected
    end
    if type(payload.last_input_gamepad) == "boolean" then
        state.last_input_gamepad = payload.last_input_gamepad
    end
    if type(payload.gamepad_combine_chord) == "string" then
        state.gamepad_combine_chord = payload.gamepad_combine_chord
    end
    if type(payload.gamepad_inspect_chord) == "string" then
        state.gamepad_inspect_chord = payload.gamepad_inspect_chord
    end
    if type(payload.gamepad_combine_short) == "string" then
        state.gamepad_combine_short = payload.gamepad_combine_short
    end
    if type(payload.gamepad_inspect_short) == "string" then
        state.gamepad_inspect_short = payload.gamepad_inspect_short
    end
    if type(payload.hud_anchor) == "number" then
        state.hud_anchor = math.clamp(math.floor(payload.hud_anchor), 0, 4)
    end
    if type(payload.hud_inset_x_pct) == "number" then
        state.hud_inset_x_pct = math.clamp(payload.hud_inset_x_pct, 0, 30)
    end
    if type(payload.hud_inset_y_pct) == "number" then
        state.hud_inset_y_pct = math.clamp(payload.hud_inset_y_pct, 0, 25)
    end
    if type(payload.combines_completed) == "number" then
        state.combines_completed = payload.combines_completed
    end
    if type(payload.total_bags_freed) == "number" then
        state.total_bags_freed = payload.total_bags_freed
    end
    if type(payload.total_units_moved) == "number" then
        state.total_units_moved = payload.total_units_moved
    end
    if type(payload.total_cash_moved) == "number" then
        state.total_cash_moved = payload.total_cash_moved
    end
    if type(payload.last_status) == "string" then
        state.last_status = payload.last_status
    end
end)

local function show_error(payload, summary)
    local failed = tonumber(payload.transfers_failed) or 0
    local done = tonumber(payload.transfers_applied) or 0
    if failed > 0 and done > 0 then
        status("PARTIAL COMBINE", "warning", string.format("%d / %d DONE", done, done + failed))
    elseif string.find(summary, "within trunk range", 1, true) then
        status("NO VEHICLE IN RANGE")
    elseif string.find(summary, "loading", 1, true) then
        status("GAME LOADING")
    elseif string.find(summary, "offline host", 1, true) then
        status("GAME OFFLINE", "warning")
    else
        status("UNABLE TO COMBINE", "warning")
    end
end

vise.events.on(EVT_RESULT, function(payload: any)
    if type(payload) ~= "table" then
        return
    end
    state.plugin_connected = true
    -- A background result can arrive after a manual combine was queued, before its own reply.
    if waiting and payload.automatic == true then
        return
    end
    state.last_status = tostring(payload.summary or "Trunk scan complete")
    waiting = nil
    -- The plugin sends an automatic inspector refresh immediately after the result.
    inspect_requested = false
    if (tonumber(payload.removals_unconfirmed) or 0) > 0 then
        status("LOOT PACKED", "warning", "CHECK SLOTS")
        return
    end
    if payload.ok ~= true or (tonumber(payload.transfers_failed) or 0) > 0 then
        show_error(payload, state.last_status)
        return
    end

    local before = tonumber(payload.bags_before)
    local freed = tonumber(payload.bags_freed) or 0
    local after = tonumber(payload.bags_after) or (before and before - freed)
    local carried_units = tonumber(payload.carried_units_moved) or 0
    local carried_cash = tonumber(payload.carried_cash_moved) or 0
    local moved = (tonumber(payload.transfers_applied) or 0) > 0
        or (tonumber(payload.units_moved) or 0) > 0 or (tonumber(payload.cash_moved) or 0) > 0
    local preview = payload.dry_run == true
    local has_carried = payload.has_carried == true
    if not before or before < 0 or freed < 0 or after ~= before - freed or (freed > 0 and after < 1) then
        status("RESULT UNAVAILABLE", "warning")
    elseif freed == 0 and not moved then
        local title = if before == 0 then "NO STASH BAGS"
            elseif has_carried then "NO MATCHING SPACE"
            elseif before == 1 then "ONE STASH BAG"
            else "STASH OPTIMIZED"
        status(title, if preview then "preview" else nil, if preview then "DRY RUN" else nil)
    elseif carried_units > 0 and freed == 0 then
        status(count_label(carried_units, "ITEM"), if preview then "preview" else "success",
            if preview then "DRY RUN" else "STOWED")
    elseif carried_cash > 0 and freed == 0 then
        status(format_cash(carried_cash), if preview then "preview" else "success",
            if preview then "DRY RUN" else "STOWED")
    elseif preview then
        if freed > 0 then
            show_strip({preview = {bags = before, freed = freed}})
        else
            status("REPACK ONLY", "preview", "DRY RUN")
        end
    else
        local gain = if freed > 0 then "+" .. count_label(freed, "SLOT") else "REPACKED"
        status(count_label(after, "BAG"), "success", gain)
    end
end)

vise.events.on(EVT_INSPECT_DATA, function(payload: any)
    if type(payload) ~= "table" then
        return
    end
    state.plugin_connected = true
    state.inspect = payload
    -- Combine results are followed by a silent inventory refresh on this same event.
    if not inspect_requested or waiting then
        return
    end
    inspect_requested = false
    show_strip({inspection = payload})
end)

-- VISE builds the UI kit atlas asynchronously from the player's installed fonts.
-- Keep just the larger condensed face and its ASCII glyph offsets.
local face = nil
local font_retry = 0
local function prepare_font(dt)
    if face or not vise.gameui or not vise.gameui.game_atlas or not vise.ui.draw_game_atlas then
        return
    end
    font_retry -= dt
    if font_retry > 0 then
        return
    end
    font_retry = 1
    local atlas = vise.gameui.game_atlas()
    if not atlas then
        return
    end
    for _, font in ipairs(atlas.fonts) do
        if font.face == "condensed" and font.cap > 0 and (not face or font.size > face.size) then
            face = font
        end
    end
    if face then
        face.width, face.height, face.index = atlas.width, atlas.height, {}
        for i = 1, #face.glyphs, 7 do
            face.index[face.glyphs[i]] = i
        end
    end
end

vise.on_tick(function(dt: number)
    if state.notify_hud and state.natives_live then
        prepare_font(dt)
    end
    local elapsed = math.max(0, dt)
    if not state.notify_hud then
        toast = nil
    elseif toast then
        toast.age += elapsed
        if toast.age >= STRIP_SECONDS then
            toast = nil
        else
            toast.alpha = math.min(1, toast.alpha + elapsed / 0.16, (STRIP_SECONDS - toast.age) / 0.32)
        end
    end
    -- Skip the busy message for fast replies. Never delay the command or its result.
    if waiting then
        local previous = waiting.elapsed
        waiting.elapsed += elapsed
        if waiting.elapsed >= STRIP_SECONDS then
            waiting = nil
            status("NO RESPONSE FROM PLUGIN", "warning")
        elseif previous < BUSY_DELAY and waiting.elapsed >= BUSY_DELAY then
            if waiting.preview then
                status("PREVIEWING STASH...", "preview", "DRY RUN")
            else
                status("COMBINING STASH...")
            end
        end
    end

    if not handshake_sent then
        handshake_sent = true
        vise.events.emit(EVT_CMD_GET_STATE, {})
    end

    local combine_key = state.combine_hotkey_name
    if combine_key ~= "" and combine_key ~= "None" and vise.input.just_pressed(combine_key) and not pending_combine then
        state.last_input_gamepad = false
        pending_combine = true
        pending_combine_dry = false
    end
    local inspect_key = state.inspect_hotkey_name
    if inspect_key ~= "" and inspect_key ~= "None" and vise.input.just_pressed(inspect_key) then
        state.last_input_gamepad = false
        pending_inspect = true
    end

    if pending_push_config then
        pending_push_config = false
        -- A change to packing options can invalidate a displayed slot prediction.
        if toast and toast.inspection then
            toast = nil
        end
        save_local_prefs()
        vise.events.emit(EVT_CMD_SET_CONFIG, {
            auto_combine = state.auto_combine,
            remove_empty_bags = state.remove_empty_bags,
            dry_run = state.dry_run,
            notify_hud = state.notify_hud,
            auto_detect_bags = state.auto_detect_bags,
            verbose_log = state.verbose_log,
            category_top_up = state.category_top_up,
            merge_across_bag_variants = state.merge_across_bag_variants,
            settle_delay_ms = state.settle_delay_ms,
            max_vehicle_distance_m = state.max_vehicle_distance_m,
            stash_bag_capacity_points = state.stash_bag_capacity_points,
            combine_hotkey_name = state.combine_hotkey_name,
            inspect_hotkey_name = state.inspect_hotkey_name,
            gamepad_enabled = state.gamepad_enabled,
            gamepad_combine_chord = state.gamepad_combine_chord,
            gamepad_inspect_chord = state.gamepad_inspect_chord,
            hud_anchor = state.hud_anchor,
            hud_inset_x_pct = state.hud_inset_x_pct,
            hud_inset_y_pct = state.hud_inset_y_pct,
        })
    end

    if pending_reload_config then
        pending_reload_config = false
        vise.events.emit(EVT_CMD_RELOAD_CONFIG, {})
    end

    if pending_reset_stats then
        pending_reset_stats = false
        vise.events.emit(EVT_CMD_RESET_STATS, {})
    end

    if pending_inspect then
        pending_inspect = false
        inspect_requested = not waiting and not pending_combine
        vise.events.emit(EVT_CMD_INSPECT, {})
    end

    if pending_combine then
        pending_combine = false
        local dry = pending_combine_dry or state.dry_run
        pending_combine_dry = false
        -- The request lock also applies to menu commands and a hidden HUD.
        if not waiting then
            inspect_requested = false
            waiting = { elapsed = 0, preview = dry }
            vise.events.emit(EVT_CMD_COMBINE, { dry_run = dry })
        end
    end
end)

vise.ui.on_menu(function()
    vise.ui.push_color("title_bg", 0.22, 0.08, 0.30, 0.96)
    vise.ui.push_color("border", 0.20, 0.86, 0.68, 0.85)
    vise.ui.push_color("text", 0.95, 0.97, 0.99, 1.00)
    vise.ui.push_color("button", 0.16, 0.36, 0.34, 0.92)
    vise.ui.push_color("button_hover", 0.22, 0.72, 0.60, 0.96)

    vise.ui.window("Trunk Stash Combiner", function()
        vise.ui.text("Engine: " .. engine_badge(state))
        local cap_pts = tonumber(state.stash_bag_capacity_points) or 100000
        local cap_label = if cap_pts == 100000 then "100,000 pts (Vanilla 1.0.2.1)"
            else format_int(cap_pts) .. " pts (Custom)"
        if state.supports_categories and state.category_top_up then
            vise.ui.text("Capacity per category: " .. cap_label)
        else
            vise.ui.text("Bag Capacity: " .. cap_label)
        end
        vise.ui.text("Status: " .. state.last_status)
        vise.ui.separator()

        local next_auto, auto_changed = vise.ui.checkbox("Auto-Combine on Trunk Stow", state.auto_combine)
        if auto_changed then
            state.auto_combine = next_auto
            pending_push_config = true
        end

        local next_rem, rem_changed = vise.ui.checkbox("Remove Emptied Bags (Free Slots)", state.remove_empty_bags)
        if rem_changed then
            state.remove_empty_bags = next_rem
            pending_push_config = true
        end

        local next_dry, dry_changed = vise.ui.checkbox("Dry-Run Preview Mode (No Edits)", state.dry_run)
        if dry_changed then
            state.dry_run = next_dry
            pending_push_config = true
        end

        if state.supports_categories then
            local per_category, changed_category =
                vise.ui.checkbox("Top Up by Category (Manual Includes Carried Bag)", state.category_top_up)
            if changed_category then
                state.category_top_up = per_category
                state.inspect = nil
                pending_push_config = true
            end
        end

        local next_var, var_changed =
            vise.ui.checkbox("Merge Across Bag Variants", state.merge_across_bag_variants)
        if var_changed then
            state.merge_across_bag_variants = next_var
            pending_push_config = true
        end

        local next_det, det_changed = vise.ui.checkbox("Auto-Detect Trunk Bags", state.auto_detect_bags)
        if det_changed then
            state.auto_detect_bags = next_det
            pending_push_config = true
        end

        local next_verb, verb_changed = vise.ui.checkbox("Verbose Log", state.verbose_log)
        if verb_changed then
            state.verbose_log = next_verb
            pending_push_config = true
        end

        local next_settle, settle_changed =
            vise.ui.slider_int("Stow Settle Delay (ms)", state.settle_delay_ms, 150, 5000)
        if settle_changed then
            state.settle_delay_ms = next_settle
            pending_push_config = true
        end

        if vise.ui.slider_float then
            local next_dist, dist_changed =
                vise.ui.slider_float("Max Trunk Range (m)", state.max_vehicle_distance_m, 2.0, 25.0)
            if dist_changed then
                state.max_vehicle_distance_m = math.clamp(next_dist, 2.0, 25.0)
                pending_push_config = true
            end
        end

        vise.ui.text("Stash Capacity (pts): " .. format_int(state.stash_bag_capacity_points))
        if vise.ui.button("-10k##cap") then
            state.stash_bag_capacity_points = math.max(10000, state.stash_bag_capacity_points - 10000)
            pending_push_config = true
        end
        vise.ui.same_line()
        if vise.ui.button("+10k##cap") then
            state.stash_bag_capacity_points = math.min(10000000, state.stash_bag_capacity_points + 10000)
            pending_push_config = true
        end
        vise.ui.same_line()
        if vise.ui.button("Vanilla 100k") then
            state.stash_bag_capacity_points = 100000
            pending_push_config = true
        end

        vise.ui.separator()
        vise.ui.text("Hotkeys & Controller:")
        if vise.ui.button("<##hk_comb") then
            state.combine_hotkey_name = cycle_option(HOTKEY_PRESETS, state.combine_hotkey_name, -1)
            pending_push_config = true
        end
        vise.ui.same_line()
        if vise.ui.button(">##hk_comb") then
            state.combine_hotkey_name = cycle_option(HOTKEY_PRESETS, state.combine_hotkey_name, 1)
            pending_push_config = true
        end
        vise.ui.same_line()
        vise.ui.text("Combine Key: " .. state.combine_hotkey_name)

        if vise.ui.button("<##hk_insp") then
            state.inspect_hotkey_name = cycle_option(HOTKEY_PRESETS, state.inspect_hotkey_name, -1)
            pending_push_config = true
        end
        vise.ui.same_line()
        if vise.ui.button(">##hk_insp") then
            state.inspect_hotkey_name = cycle_option(HOTKEY_PRESETS, state.inspect_hotkey_name, 1)
            pending_push_config = true
        end
        vise.ui.same_line()
        vise.ui.text("Inspect Key: " .. state.inspect_hotkey_name)

        local next_gp, gp_changed = vise.ui.checkbox(
            "Gamepad Chords (" .. (if state.gamepad_connected then "Controller Connected" else "No XInput Pad") .. ")##gamepad_enabled",
            state.gamepad_enabled
        )
        if gp_changed then
            state.gamepad_enabled = next_gp
            pending_push_config = true
        end
        if state.gamepad_enabled then
            if vise.ui.button("<##gp_comb") then
                state.gamepad_combine_chord = cycle_option(GAMEPAD_PRESETS, state.gamepad_combine_chord, -1)
                pending_push_config = true
            end
            vise.ui.same_line()
            if vise.ui.button(">##gp_comb") then
                state.gamepad_combine_chord = cycle_option(GAMEPAD_PRESETS, state.gamepad_combine_chord, 1)
                pending_push_config = true
            end
            vise.ui.same_line()
            vise.ui.text("Pad Combine: " .. state.gamepad_combine_chord)

            if vise.ui.button("<##gp_insp") then
                state.gamepad_inspect_chord = cycle_option(GAMEPAD_PRESETS, state.gamepad_inspect_chord, -1)
                pending_push_config = true
            end
            vise.ui.same_line()
            if vise.ui.button(">##gp_insp") then
                state.gamepad_inspect_chord = cycle_option(GAMEPAD_PRESETS, state.gamepad_inspect_chord, 1)
                pending_push_config = true
            end
            vise.ui.same_line()
            vise.ui.text("Pad Inspect: " .. state.gamepad_inspect_chord)
        end

        vise.ui.separator()
        vise.ui.text("HUD Positioning:")
        local next_hud, hud_changed = vise.ui.checkbox("HUD Toast Notifications", state.notify_hud)
        if hud_changed then
            state.notify_hud = next_hud
            pending_push_config = true
        end
        if state.notify_hud then
            if vise.ui.button("<##anchor") then
                state.hud_anchor = (state.hud_anchor - 1) % 5
                pending_push_config = true
            end
            vise.ui.same_line()
            if vise.ui.button(">##anchor") then
                state.hud_anchor = (state.hud_anchor + 1) % 5
                pending_push_config = true
            end
            vise.ui.same_line()
            vise.ui.text("Dock Anchor: " .. (HUD_ANCHOR_LABELS[state.hud_anchor] or "Right-Mid"))

            local slider = vise.ui.slider_float or vise.ui.slider_int
            local next_ix, ix_changed = slider("HUD Horizontal Inset (%)", state.hud_inset_x_pct, 0, 30)
            if ix_changed then
                state.hud_inset_x_pct = math.clamp(next_ix, 0, 30)
                pending_push_config = true
            end
            local next_iy, iy_changed = slider("HUD Vertical Inset (%)", state.hud_inset_y_pct, 0, 25)
            if iy_changed then
                state.hud_inset_y_pct = math.clamp(next_iy, 0, 25)
                pending_push_config = true
            end
            if vise.ui.button("16:9 (0%)") then
                state.hud_inset_x_pct = 0
                pending_push_config = true
            end
            vise.ui.same_line()
            if vise.ui.button("21:9 (12.5%)") then
                state.hud_inset_x_pct = 12.5
                pending_push_config = true
            end
            vise.ui.same_line()
            if vise.ui.button("32:9 (25%)") then
                state.hud_inset_x_pct = 25
                pending_push_config = true
            end
        end

        local next_badge, badge_changed = vise.ui.checkbox("Show Corner Status Badge", state.show_compact_badge)
        if badge_changed then
            state.show_compact_badge = next_badge
            save_local_prefs()
        end

        vise.ui.separator()
        if vise.ui.button("Combine Trunk [" .. active_combine_badge() .. "]##combine_btn") then
            pending_combine = true
            pending_combine_dry = false
        end
        vise.ui.same_line()
        if vise.ui.button("Dry-Run Preview") then
            pending_combine = true
            pending_combine_dry = true
        end
        vise.ui.same_line()
        if vise.ui.button("Inspect [" .. active_inspect_badge() .. "]##inspect_btn") then
            pending_inspect = true
        end

        vise.ui.separator()
        vise.ui.text(string.format(
            "Session: %d combine(s) | %d slot(s) freed | %d item(s) | %s",
            state.combines_completed,
            state.total_bags_freed,
            state.total_units_moved,
            format_cash(state.total_cash_moved)
        ))
        if vise.ui.button("Reset Stats") then
            pending_reset_stats = true
        end
        vise.ui.same_line()
        if vise.ui.button("Reload INI") then
            pending_reload_config = true
        end

        vise.ui.separator()
        vise.ui.text("Live Trunk Inspector:")
        local insp = state.inspect
        if insp == nil then
            vise.ui.text("  Press [" .. active_inspect_badge() .. "] or click Inspect near a vehicle.")
        elseif insp.veh_valid ~= true then
            vise.ui.text("  No vehicle detected within trunk range.")
        else
            vise.ui.text(string.format(
                "  Model %s | InvID %d | Boot %.0f%% | Bags %d",
                tostring(insp.veh_model or "0x0"),
                tonumber(insp.veh_inv_id) or -1,
                (tonumber(insp.boot_angle) or 0) * 100.0,
                tonumber(insp.bag_count) or 0
            ))
            vise.ui.text(string.format(
                "  Merge Preview: %d transfer(s), %d slot(s) freed",
                tonumber(insp.planned_transfers) or 0,
                tonumber(insp.planned_bags_freed) or 0
            ))
            if insp.has_carried then
                local cash = tonumber(insp.planned_carried_cash) or 0
                local units = tonumber(insp.planned_carried_units) or 0
                local amount = if cash > 0 then format_cash(cash)
                    elseif units > 0 then string.format("%d item(s)", units)
                    else "nothing fits"
                vise.ui.text("  From carried bag: " .. amount)
            end
            if insp.bags_truncated == true then
                vise.ui.text("  (Showing first 16 bags; see vise.log for full dump)")
            end
            if type(insp.bags) == "table" then
                for _, bag in ipairs(insp.bags) do
                    vise.ui.text("  " .. format_bag_line(bag))
                    local max_pts = tonumber(bag.max_weight_pts) or 0
                    for _, cat in ipairs(bag.categories or {}) do
                        local name = tostring(cat.name or cat.hash or "Unknown")
                        if name == cat.hash then
                            if cat.hash == "0xCF6CFB06" then
                                name = "Jewelry"
                            elseif cat.hash == "0xF7F74450" then
                                name = "Narcotics"
                            elseif cat.size_tag == 0x3F31C960 or cat.size_tag == 0x341B1FCC then
                                name = "Bills"
                            end
                        end
                        local used = tonumber(cat.used) or 0
                        local rem = tonumber(cat.remaining)
                        local cat_items = tonumber(cat.items)
                        local detail
                        if cat.full then
                            detail = "Full"
                        elseif max_pts > 0 then
                            local pct = string.format("%.1f%%", 100 * used / max_pts)
                            if rem ~= nil and rem > 0 then
                                detail = string.format("%s (+%s pts free)", pct, format_int(rem))
                            else
                                detail = pct
                            end
                        else
                            detail = format_int(used) .. " pts"
                        end
                        if cat_items ~= nil and cat_items > 0 then
                            vise.ui.text(string.format("      %s (%d)  -  %s", name, cat_items, detail))
                        else
                            vise.ui.text("      " .. name .. "  -  " .. detail)
                        end
                    end
                    local unid_items = tonumber(bag.unidentified_items) or 0
                    if unid_items > 0 then
                        local unid_wt = tonumber(bag.unidentified_weight) or 0
                        vise.ui.text(string.format(
                            "      Unidentified (%d)  -  %s pts (skipped)",
                            unid_items,
                            format_int(unid_wt)
                        ))
                    end
                end
            end
        end
    end, {
        x = 56,
        y = 56,
        w = 460,
        h = 560,
        bg = { 0.06, 0.06, 0.11, 0.94 },
    })

    vise.ui.pop_color(5)
end)

local WHITE = { 0.99, 0.99, 1 }
local INK = { 0.07, 0.07, 0.10 }
local DISC = { 0.16, 0.16, 0.20 }
local MINT = { 0.35, 0.96, 0.84 }
local CORAL = { 1, 0.56, 0.54 }
local GOLD = { 1, 0.82, 0.43 }

-- Anchor by cap height so the numbers and labels share a baseline.
local function lettering(text, x, cy, cap, limit, right, color, alpha)
    local width = 0
    local font = face
    if font then
        for i = 1, #text do
            local index = font.index[string.byte(text, i)]
            if not index then
                font = nil
                break
            end
            width += font.glyphs[index + 6]
        end
    end

    local r, g, b = color[1], color[2], color[3]
    if font and width > 0 then
        local scale = math.min(cap / font.cap, limit / width)
        local pen = x - (if right then width * scale else 0)
        local top = cy - (font.cap_top + font.cap / 2) * scale
        local glyphs = font.glyphs
        for i = 1, #text do
            local code = string.byte(text, i)
            local k = font.index[code]
            if code ~= 32 then
                local u, v, w, h = glyphs[k+1], glyphs[k+2], glyphs[k+3], glyphs[k+4]
                if not vise.ui.draw_game_atlas(pen + glyphs[k+5] * scale, top, w * scale, h * scale,
                    u / font.width, v / font.height, (u+w) / font.width, (v+h) / font.height,
                    r, g, b, alpha) then
                    font = nil
                    break
                end
            end
            pen += glyphs[k+6] * scale
        end
        if font then
            return
        end
    end

    -- The overlay can display the toast while the game atlas is still uploading.
    local size = cap * 1.32
    local measured = vise.ui.measure_text_px(text, size, 2)
    if measured > limit and measured > 0 then
        size *= limit / measured
    end
    vise.ui.draw_text_px(x, cy - size / 2, text, size,
        r, g, b, alpha, 2, if right then 2 else 0)
end

local function bag_icon(x, y, s, a)
    local function rect(dx, dy, w, h, radius, c)
        vise.ui.draw_rect(x + dx*s, y + dy*s, w*s, h*s, c[1], c[2], c[3], a, radius*s)
    end
    rect(-28, -28, 56, 56, 28, DISC)
    vise.ui.draw_rect_outline(x - 7*s, y - 14*s, 14*s, 11*s, 1, 1, 1, a, 4*s, 3*s)
    rect(-18, -8, 36, 20, 5, WHITE)
    rect(-10, -8, 3, 20, 0, DISC)
    rect(7, -8, 3, 20, 0, DISC)
end

local function bag_arrow(x, y, s, a)
    local function line(x1, y1, x2, y2, c, thickness)
        vise.ui.draw_line(x + x1*s, y + y1*s, x + x2*s, y + y2*s,
            c[1], c[2], c[3], a, thickness*s)
    end
    line(-15, 0, 14, 0, WHITE, 5)
    line(4, -11, 16, 1, WHITE, 5)
    line(4, 11, 16, -1, WHITE, 5)
end

local function draw_plan(bags, freed, preview, x, cy, s, a, carried)
    local function label(text, offset, cap, width, right, color)
        lettering(text, x + offset*s, cy, cap*s, width*s, right, color or WHITE, a)
    end
    bag_icon(x + 43*s, cy, 0.93*s, a)
    if freed > 0 then
        local mid = if bags > 9 then 149 else 133
        label(tostring(bags), if bags > 9 then 78 else 84, 32, 43, false)
        bag_arrow(x + mid*s, cy, s, a)
        label(count_label(bags - freed, "BAG"), mid + 28, 32, 248 - mid, false)
    else
        label(count_label(bags, "BAG"), 82, 32, 181, false)
    end
    vise.ui.draw_rect(x + 287*s, cy - 21*s, math.max(1, 1.5*s), 42*s, 1, 1, 1, 0.28*a)
    if preview then
        label("DRY RUN", 537, 30, 210, true, GOLD)
    else
        local badge = active_combine_badge()
        local pill_w = if #badge > 3 then 78 else 47
        vise.ui.draw_rect(x + 306*s, cy - 20*s, pill_w*s, 40*s, 1, 1, 1, a, 5*s)
        label(badge, 312, 22, pill_w - 12, false, INK)
        local action = if (tonumber(carried) or 0) > 0 then "TOP UP " .. carried
            elseif carried == "cash" then "TOP UP"
            elseif freed == 0 then "REPACK" else "FREE " .. count_label(freed, "SLOT")
        label(action, 537, 30, 537 - (312 + pill_w), true)
    end
end

local function draw_inspection(snap, x, cy, s, a)
    local bags = tonumber(snap.bag_count)
    local freed = tonumber(snap.planned_bags_freed)
    local transfers = tonumber(snap.planned_transfers)
    local message
    if snap.veh_valid ~= true or not bags or bags < 0 then
        message = "TRUNK UNAVAILABLE"
    elseif bags == 0 or (bags == 1 and not snap.has_carried) then
        message = if bags == 0 then "NO STASH BAGS" else "STOW ANOTHER BAG TO COMBINE"
    elseif not transfers or not freed or transfers < 0 or freed < 0 or freed >= bags then
        message = "PREVIEW UNAVAILABLE"
    elseif transfers == 0 then
        message = "NO MATCHING SPACE"
    else
        draw_plan(bags, freed, state.dry_run, x, cy, s, a,
            if (tonumber(snap.planned_carried_cash) or 0) > 0 then "cash" else snap.planned_carried_units)
        return
    end
    lettering(message, x + 18*s, cy, 31*s, 521*s, false, WHITE, a)
end

local function draw_check(x, cy, s, a)
    local ui = vise.ui
    ui.draw_rect(x - 24*s, cy - 24*s, 48*s, 48*s, MINT[1], MINT[2], MINT[3], a, 24*s)
    ui.draw_line(x - 12*s, cy, x - 3*s, cy + 9*s, INK[1], INK[2], INK[3], a, 5*s)
    ui.draw_line(x - 5*s, cy + 9*s, x + 13*s, cy - 9*s, INK[1], INK[2], INK[3], a, 5*s)
end

local function compute_toast_origin(vw, vh, s, a)
    local card_w = 557 * s
    local card_h = 74 * s
    local ix = vw * (state.hud_inset_x_pct / 100)
    local iy = vh * (state.hud_inset_y_pct / 100)
    local slide = 10 * s * (1 - a) ^ 2
    local margin = 43 * s
    local x, y
    if state.hud_anchor == 1 then -- Top-Right
        x = vw - ix - card_w - margin
        y = iy + margin - slide
    elseif state.hud_anchor == 2 then -- Bottom-Right
        x = vw - ix - card_w - margin
        y = vh - iy - card_h - margin + slide
    elseif state.hud_anchor == 3 then -- Top-Left
        x = ix + margin
        y = iy + margin - slide
    elseif state.hud_anchor == 4 then -- Bottom-Left
        x = ix + margin
        y = vh - iy - card_h - margin + slide
    else -- Right-Mid (classic dock)
        x = vw - ix - 600 * s
        y = vh - iy - 653 * s + slide
    end
    x = math.clamp(math.round(x), 8, math.max(8, math.round(vw - card_w - 8)))
    y = math.clamp(math.round(y), 8, math.max(8, math.round(vh - card_h - 8)))
    return x, y
end

local function draw_toast(card, vw, vh)
    local s = math.min(vh / 1440, vw / 2560)
    local a = card.alpha
    local x, y = compute_toast_origin(vw, vh, s, a)
    local cy = y + 37*s
    local ui = vise.ui
    if not ui.draw_rect_gradient(x, y, 557*s, 74*s, 0.29, 0.29, 0.32, 0.96*a,
        0.12, 0.12, 0.17, 0.99*a, 0) then
        ui.draw_rect(x, y, 557*s, 74*s, 0.16, 0.16, 0.20, 0.98*a)
    end
    if card.inspection then
        draw_inspection(card.inspection, x, cy, s, a)
    elseif card.preview then
        draw_plan(card.preview.bags, card.preview.freed, true, x, cy, s, a)
    else
        local left = 19
        local tint = if card.tone == "warning" then CORAL elseif card.tone == "preview" then GOLD else MINT
        if card.tone == "success" then
            draw_check(x + 43*s, cy, s, a)
            left = 84
        end
        local limit = (if card.accent then 333 else 537) - left
        lettering(card.title, x + left*s, cy, 32*s, limit*s, false,
            if card.tone == "warning" then CORAL else WHITE, a)
        if card.accent then
            lettering(card.accent, x + 537*s, cy, 32*s, 184*s, true, tint, a)
        end
    end
end

vise.ui.on_hud(function()
    local vw, vh = vise.ui.viewport_size()
    if vw <= 0 or vh <= 0 then
        return
    end

    -- Hide the persistent corner status badge during loading screens, cutscenes, or switches.
    local show_badge = state.show_compact_badge and (not state.natives_live or state.gameplay_ready)
    if show_badge then
        local bx = math.round(24 + vw * (state.hud_inset_x_pct / 100))
        local by = math.round(24 + vh * (state.hud_inset_y_pct / 100))
        local bw = 292
        local bh = 54
        bx = math.clamp(bx, 8, math.max(8, vw - bw - 8))
        by = math.clamp(by, 8, math.max(8, vh - bh - 8))
        vise.ui.draw_rect(bx, by, bw, bh, 0.06, 0.06, 0.11, 0.82, 8.0)
        vise.ui.draw_rect(bx, by, 4, bh, 0.18, 0.86, 0.66, 0.95, 2.0)
        local mode_txt = if state.auto_combine then "AUTO ON" else "MANUAL"
        if state.dry_run then
            mode_txt = mode_txt .. " (DRY)"
        end
        vise.ui.draw_text(bx + 12, by + 7, "TRUNK COMBINER  " .. mode_txt, 0.30, 0.92, 0.76, 1.0)
        vise.ui.draw_text(
            bx + 12,
            by + 29,
            string.format(
                "Slots freed: %d  |  [%s] Pack  [%s] Inspect",
                state.total_bags_freed,
                active_combine_badge(),
                active_inspect_badge()
            ),
            0.88,
            0.92,
            0.96,
            0.95
        )
    end

    if state.notify_hud and toast then
        draw_toast(toast, vw, vh)
    end
end)

vise.on_unload(function(_reason: string)
    save_local_prefs()
    vise.events.emit(EVT_UI_DISCONNECT, {})
end)

vise.log("trunk_bag_combiner Luau UI loaded (F8 combine, F9 inspect)")

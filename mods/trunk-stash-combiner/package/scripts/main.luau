-- Trunk Stash Combiner — VISE Luau HUD, Menu & Live Trunk Inspector Companion
--
-- Pairs with plugins/trunk_bag_combiner.asi over VISE's ABI 1.3 event bus:
--   - F8 : Combine nearest vehicle trunk immediately
--   - F9 : Inspect nearest vehicle trunk (updates live UI + dumps hashes to vise.log)
--   - VISE Menu -> "Trunk Stash Combiner" floating panel for live settings & inspector

local EVT_CMD_COMBINE     = "trunk_combiner:cmd_combine"
local EVT_CMD_INSPECT     = "trunk_combiner:cmd_inspect"
local EVT_CMD_SET_CONFIG  = "trunk_combiner:cmd_set_config"
local EVT_CMD_GET_STATE   = "trunk_combiner:cmd_get_state"
local EVT_CMD_RESET_STATS = "trunk_combiner:cmd_reset_stats"

local EVT_STATE           = "trunk_combiner:state"
local EVT_RESULT          = "trunk_combiner:result"
local EVT_INSPECT_DATA    = "trunk_combiner:inspect_data"

local function format_cash(amount: number?): string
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
    return sign .. "$" .. out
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

local function format_bag_line(bag: any): string
    local idx = tonumber(bag.idx) or 0
    local kind = if bag.carried then "Carried" else kind_label(bag.kind)
    local item_h = tostring(bag.item_hash or "0x00000000")
    local cash = tonumber(bag.cash) or 0
    local units = tonumber(bag.units) or 0
    local stacks = tonumber(bag.stacks) or 0
    local fill_pct = tonumber(bag.fill_pct)
    local max_weight_pts = tonumber(bag.max_weight_pts) or 0

    if bag.kind == "attached_obj_cash" then
        return string.format("#%d [%s] %s  %s", idx, kind, item_h, format_cash(cash))
    end
    if type(bag.categories) == "table" then
        return string.format("%s  |  %d items", if bag.carried then "Carried bag" else "Bag #" .. idx, units)
    end
    if max_weight_pts > 0 and fill_pct ~= nil then
        return string.format(
            "#%d [%s] %s  %d%% (%d stack(s), %d unit(s))",
            idx,
            kind,
            item_h,
            math.floor(fill_pct + 0.5),
            stacks,
            units
        )
    end
    return string.format("#%d [%s] %s  %d stack(s), %d unit(s)", idx, kind, item_h, stacks, units)
end

local function engine_badge(st: any): string
    if not st.plugin_connected then
        return "Waiting for trunk_bag_combiner.asi..."
    end
    if not st.natives_live then
        return "Offline Host (UI Preview)"
    end
    if st.engine_1021_verified and st.tx_pipeline_ready then
        if st.commit_hook_active then
            return "1.0.2.1 Verified (TX + Stow Hook)"
        end
        return "1.0.2.1 Verified (TX + Poll)"
    end
    if st.engine_1021_verified then
        return "1.0.2.1 Verified (Direct Inv)"
    end
    return "Native Fallback Mode"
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

local state = vise.hot.take() or {
    plugin_connected = false,
    natives_live = false,
    engine_1021_verified = false,
    tx_pipeline_ready = false,
    commit_hook_active = false,

    auto_combine = load_bool("auto_combine", true),
    remove_empty_bags = load_bool("remove_empty_bags", true),
    dry_run = load_bool("dry_run", false),
    notify_hud = load_bool("notify_hud", true),
    supports_categories = false,
    category_top_up = load_bool("category_top_up", true),
    merge_across_bag_variants = load_bool("merge_across_bag_variants", true),
    settle_delay_ms = load_int("settle_delay_ms", 550, 150, 2500),
    stash_bag_capacity_points = 100000,
    show_compact_badge = load_bool("show_compact_badge", false),

    combines_completed = 0,
    total_bags_freed = 0,
    total_units_moved = 0,
    total_cash_moved = 0,
    last_status = "Initializing...",

    inspect = nil,
}

-- VISE exposes the viewport but no game safe-zone bounds. Keep the adjustment local.
local saved_inset = tonumber(state.hud_inset or vise.storage.get("hud_inset")) or 0
state.hud_inset = math.clamp(saved_inset, 0, 10)

vise.hot.keep(function()
    return state
end)

local pending_combine = false
local pending_combine_dry = false
local pending_inspect = false
local pending_push_config = false
local pending_reset_stats = false
local handshake_sent = false

local inspect_requested = false
local STRIP_SECONDS = 4.5
local BUSY_DELAY = 0.15
local toast = nil
local waiting = nil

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
    vise.storage.set("category_top_up", state.category_top_up)
    vise.storage.set("merge_across_bag_variants", state.merge_across_bag_variants)
    vise.storage.set("settle_delay_ms", state.settle_delay_ms)
    vise.storage.set("show_compact_badge", state.show_compact_badge)
    vise.storage.set("hud_inset", state.hud_inset)
end

vise.events.on(EVT_STATE, function(payload: any)
    if type(payload) ~= "table" then
        return
    end
    state.plugin_connected = true
    if type(payload.natives_live) == "boolean" then
        state.natives_live = payload.natives_live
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
    if type(payload.category_top_up) == "boolean" then
        state.supports_categories = true
        state.category_top_up = payload.category_top_up
    end
    if type(payload.merge_across_bag_variants) == "boolean" then
        state.merge_across_bag_variants = payload.merge_across_bag_variants
    end
    if type(payload.settle_delay_ms) == "number" then
        state.settle_delay_ms = math.clamp(math.floor(payload.settle_delay_ms), 150, 2500)
    end
    if type(payload.stash_bag_capacity_points) == "number" then
        state.stash_bag_capacity_points = math.floor(payload.stash_bag_capacity_points)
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
    -- A background result can arrive after F8 was queued, before its own reply.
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
    local moved = (tonumber(payload.transfers_applied) or 0) > 0
        or (tonumber(payload.units_moved) or 0) > 0 or (tonumber(payload.cash_moved) or 0) > 0
    local preview = payload.dry_run == true
    if not before or before < 0 or freed < 0 or after ~= before - freed or (freed > 0 and after < 1) then
        status("RESULT UNAVAILABLE", "warning")
    elseif freed == 0 and not moved then
        local title = if before == 0 then "NO STASH BAGS" elseif before == 1 then "ONE STASH BAG" else "STASH OPTIMIZED"
        if state.inspect and state.inspect.has_carried then title = "NO MATCHING SPACE" end
        status(title, if preview then "preview" else nil, if preview then "DRY RUN" else nil)
    elseif (tonumber(payload.carried_units_moved) or 0) > 0 and freed == 0 then
        status(count_label(payload.carried_units_moved, "ITEM"), if preview then "preview" else "success",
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

    if vise.input.just_pressed("F8") and not pending_combine then
        pending_combine = true
        pending_combine_dry = false
    end
    if vise.input.just_pressed("F9") then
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
            category_top_up = state.category_top_up,
            merge_across_bag_variants = state.merge_across_bag_variants,
            settle_delay_ms = state.settle_delay_ms,
        })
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
        local cap_label = if cap_pts == 100000 then "100,000 pts (Vanilla 1.0.2.1)" else string.format("%d pts (Custom)", cap_pts)
        if state.supports_categories and state.category_top_up then
            vise.ui.text(string.format("Capacity per category: %d pts", cap_pts))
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
                vise.ui.checkbox("Top Up by Category (F8 Includes Carried Bag)", state.category_top_up)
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

        local next_hud, hud_changed = vise.ui.checkbox("HUD Toast Notifications", state.notify_hud)
        if hud_changed then
            state.notify_hud = next_hud
            pending_push_config = true
        end
        if state.notify_hud then
            local slider = vise.ui.slider_float or vise.ui.slider_int
            local inset, changed = slider("Extra HUD Inset (%)", state.hud_inset, 0, 10)
            if changed then
                state.hud_inset = inset
                vise.storage.set("hud_inset", inset)
            end
        end

        local next_badge, badge_changed = vise.ui.checkbox("Show Corner Status Badge", state.show_compact_badge)
        if badge_changed then
            state.show_compact_badge = next_badge
            save_local_prefs()
        end

        local next_settle, settle_changed =
            vise.ui.slider_int("Stow Settle Delay (ms)", state.settle_delay_ms, 150, 2500)
        if settle_changed then
            state.settle_delay_ms = next_settle
            pending_push_config = true
        end

        vise.ui.separator()
        if vise.ui.button("Combine Trunk [F8]") then
            pending_combine = true
            pending_combine_dry = false
        end
        vise.ui.same_line()
        if vise.ui.button("Dry-Run Preview") then
            pending_combine = true
            pending_combine_dry = true
        end
        vise.ui.same_line()
        if vise.ui.button("Inspect Trunk [F9]") then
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

        vise.ui.separator()
        vise.ui.text("Live Trunk Inspector:")
        local insp = state.inspect
        if insp == nil then
            vise.ui.text("  Press [F9] or click Inspect Trunk near a vehicle.")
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
                local amount = if cash > 0 then format_cash(cash) else string.format("%d items", tonumber(insp.planned_carried_units) or 0)
                vise.ui.text("  From carried bag: " .. amount)
            end
            if type(insp.bags) == "table" then
                for _, bag in ipairs(insp.bags) do
                    vise.ui.text("  " .. format_bag_line(bag))
                    for _, cat in ipairs(bag.categories or {}) do
                        local name = cat.hash
                        if cat.hash == "0xCF6CFB06" then
                            name = "Jewelry"
                        elseif cat.hash == "0xF7F74450" then
                            name = "Narcotics"
                        elseif cat.size_tag == 0x3F31C960 or cat.size_tag == 0x341B1FCC then
                            name = "Bills"
                        end
                        local fill = if cat.full then "Full" else string.format("%.1f%%", 100 * cat.used / bag.max_weight_pts)
                        vise.ui.text("      " .. name .. "   " .. fill)
                    end
                end
            end
        end
    end, {
        x = 56,
        y = 56,
        w = 430,
        h = 460,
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
local OUTLINE = { { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 },
    { -0.7, -0.7 }, { 0.7, -0.7 }, { -0.7, 0.7 }, { 0.7, 0.7 } }

-- Anchor by cap height so the numbers and labels share a baseline.
local function lettering(text, x, cy, cap, limit, right, color, alpha, stroke)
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

    local size = nil
    local function paint(dx, dy, tint)
        local r, g, b = tint[1], tint[2], tint[3]
        if font then
            local scale = math.min(cap / font.cap, limit / width)
            local pen = x + dx - (if right then width * scale else 0)
            local top = cy + dy - (font.cap_top + font.cap / 2) * scale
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
        if not size then
            size = cap * 1.32
            local measured = vise.ui.measure_text_px(text, size, 2)
            if measured > limit then
                size *= limit / measured
            end
        end
        vise.ui.draw_text_px(x + dx, cy + dy - size / 2, text, size,
            r, g, b, alpha, 2, if right then 2 else 0)
    end
    if stroke then
        for _, offset in ipairs(OUTLINE) do
            paint(offset[1] * stroke, offset[2] * stroke, INK)
        end
    end
    paint(0, 0, color)
end

local function row_icon(icon, x, y, s, a)
    local function rect(dx, dy, w, h, radius, c)
        vise.ui.draw_rect(x + dx*s, y + dy*s, w*s, h*s, c[1], c[2], c[3], a, radius*s)
    end
    rect(-28, -28, 56, 56, 28, DISC)
    if icon == "bag" then
        vise.ui.draw_rect_outline(x - 7*s, y - 14*s, 14*s, 11*s, 1, 1, 1, a, 4*s, 3*s)
        rect(-18, -8, 36, 20, 5, WHITE)
        rect(-10, -8, 3, 20, 0, DISC)
        rect(7, -8, 3, 20, 0, DISC)
    elseif icon == "slots" then
        rect(-14, -14, 12, 12, 1, WHITE)
        rect(2, -14, 12, 12, 1, WHITE)
        rect(-14, 2, 12, 12, 1, WHITE)
        vise.ui.draw_rect_outline(x + 2*s, y + 2*s, 12*s, 12*s, 1, 1, 1, a, s, 2*s)
    elseif icon == "box" then
        rect(-15, -13, 30, 26, 2, WHITE)
        rect(-4, -13, 8, 10, 0, DISC)
        rect(-10, 6, 9, 3, 0, DISC)
    else
        lettering("$", x - 9*s, y, 28*s, 22*s, false, WHITE, a)
    end
end

local function bag_arrow(x, y, s, a, on_dark)
    local function line(x1, y1, x2, y2, c, thickness)
        vise.ui.draw_line(x + x1*s, y + y1*s, x + x2*s, y + y2*s,
            c[1], c[2], c[3], a, thickness*s)
    end
    if not on_dark then
        line(-18, 0, 15, 0, INK, 11)
        line(2, -13, 17, 2, INK, 11)
        line(2, 13, 17, -2, INK, 11)
    end
    line(-15, 0, 14, 0, WHITE, 5)
    line(4, -11, 16, 1, WHITE, 5)
    line(4, 11, 16, -1, WHITE, 5)
end

local function draw_plan(bags, freed, preview, x, cy, s, a, carried)
    local function label(text, offset, cap, width, right, color)
        lettering(text, x + offset*s, cy, cap*s, width*s, right, color or WHITE, a)
    end
    row_icon("bag", x + 43*s, cy, 0.93*s, a)
    if freed > 0 then
        local mid = if bags > 9 then 149 else 133
        label(tostring(bags), if bags > 9 then 78 else 84, 32, 43, false)
        bag_arrow(x + mid*s, cy, s, a, true)
        label(count_label(bags - freed, "BAG"), mid + 28, 32, 248 - mid, false)
    else
        label(count_label(bags, "BAG"), 82, 32, 181, false)
    end
    vise.ui.draw_rect(x + 287*s, cy - 21*s, math.max(1, 1.5*s), 42*s, 1, 1, 1, 0.28*a)
    if preview then
        label("DRY RUN", 537, 30, 210, true, GOLD)
    else
        vise.ui.draw_rect(x + 310*s, cy - 20*s, 47*s, 40*s, 1, 1, 1, a, 5*s)
        label("F8", 317, 23, 33, false, INK)
        local action = if (tonumber(carried) or 0) > 0 then "TOP UP " .. carried
            elseif carried == "cash" then "TOP UP"
            elseif freed == 0 then "REPACK" else "FREE " .. count_label(freed, "SLOT")
        label(action, 537, 30, 164, true)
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

local function draw_toast(card, vw, vh)
    -- One dock point for F9, the in-flight request and the final outcome.
    local s = math.min(vh / 1440, vw / 2560)
    local a = card.alpha
    local inset = state.hud_inset / 100
    local x = math.round(vw * (1-inset) - 600*s)
    local y = math.round(vh * (1-inset) - 653*s + 10*s*(1-a)^2)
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

    if state.show_compact_badge then
        local bx = 24
        local by = 24
        local bw = 276
        local bh = 54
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
            string.format("Slots freed: %d  |  [F8] Pack  [F9] Inspect", state.total_bags_freed),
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
end)

vise.log("trunk_bag_combiner Luau UI loaded (F8 combine, F9 inspect)")

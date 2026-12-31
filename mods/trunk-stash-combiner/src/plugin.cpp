// Trunk Stash Combiner for VISE. Coordinates hotkeys, gamepad chords, passive scans and Luau events.
#include "trunk_combiner/combiner_core.hpp"
#include "trunk_combiner/config.hpp"
#include "trunk_combiner/ipc_protocol.hpp"
#include "trunk_combiner/scarlett_inventory.hpp"
#include "trunk_combiner/vehicle_trunk_scanner.hpp"

#include <gta6_mods/user_config_store.hpp>
#include <vise.hpp>
#include <vise_natives.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#endif

namespace {

using namespace trunk_combiner;

// Signature of CInventoryTransaction::Commit (1.0.2.1 RVA 0x00DAABA0).
using CommitTxFn = void(uint64_t query, uint32_t* tx_id, uint64_t* tx);

struct ToastState {
    std::string text;
    double remaining_seconds = 0.0;
    bool is_error = false;
};

enum class ManualRequest { Idle, Preview, Combine };

#if defined(_WIN32)
// Minimal XInput ABI structs (avoids requiring Xinput.lib at link time).
struct XInputGamepadPod {
    uint16_t wButtons;
    uint8_t bLeftTrigger;
    uint8_t bRightTrigger;
    int16_t sThumbLX;
    int16_t sThumbLY;
    int16_t sThumbRX;
    int16_t sThumbRY;
};

struct XInputStatePod {
    uint32_t dwPacketNumber;
    XInputGamepadPod Gamepad;
};

using XInputGetStateFn = DWORD(WINAPI*)(DWORD dwUserIndex, XInputStatePod* pState);

class DynamicXInput {
public:
    void init() noexcept
    {
        if (tried_load_)
            return;
        tried_load_ = true;
        dll_ = LoadLibraryA("xinput1_4.dll");
        if (!dll_)
            dll_ = LoadLibraryA("xinput9_1_0.dll");
        if (dll_) {
            get_state_ = reinterpret_cast<XInputGetStateFn>(
                GetProcAddress(dll_, "XInputGetState"));
        }
    }

    void shutdown() noexcept
    {
        get_state_ = nullptr;
        if (dll_) {
            FreeLibrary(dll_);
            dll_ = nullptr;
        }
        tried_load_ = false;
        active_user_ = -1;
    }

    // Reads active controller buttons. Returns true if a controller is connected.
    bool poll(double elapsed_ms, uint16_t& out_buttons) noexcept
    {
        out_buttons = 0u;
        if (!get_state_)
            return false;

        if (active_user_ >= 0) {
            XInputStatePod st{};
            if (get_state_(static_cast<DWORD>(active_user_), &st) == ERROR_SUCCESS) {
                out_buttons = st.Gamepad.wButtons;
                return true;
            }
            active_user_ = -1;
        }

        // Throttle scanning disconnected slots so empty ports never add overhead.
        if (elapsed_ms < next_probe_ms_)
            return false;
        next_probe_ms_ = elapsed_ms + 1500.0;

        for (DWORD i = 0u; i < 4u; ++i) {
            XInputStatePod st{};
            if (get_state_(i, &st) == ERROR_SUCCESS) {
                active_user_ = static_cast<int32_t>(i);
                out_buttons = st.Gamepad.wButtons;
                return true;
            }
        }
        return false;
    }

private:
    bool tried_load_ = false;
    HMODULE dll_ = nullptr;
    XInputGetStateFn get_state_ = nullptr;
    int32_t active_user_ = -1;
    double next_probe_ms_ = 0.0;
};
#endif

struct PendingRemovalCleanup {
    bool active = false;
    bool triggered_manually = false;
    vise::NativeHandle vehicle{};
    std::vector<BagRemovalOp> removals;
    ExecutionReport report{};
    uint32_t attempts = 0u;
    double next_check_ms = 0.0;
};

struct PluginContext {
    vise::Host host{nullptr};
    vise_handle_t tick_handle{};
    vise_handle_t key_handle{};
    vise_handle_t hud_handle{};
    vise_handle_t hook_handle{};
    std::array<vise_handle_t, 7> event_handles{};

    CommitTxFn* orig_commit_tx = nullptr;
    std::atomic<uint64_t> commit_seq{0u};
    uint64_t last_seen_commit_seq = 0u;

    std::atomic<ManualRequest> manual_request{ManualRequest::Idle};
    std::atomic<bool> inspect_requested{false};
    std::atomic<bool> state_broadcast_requested{false};
    std::atomic<bool> reload_config_requested{false};
    std::atomic<bool> luau_ui_connected{false};
    std::atomic<bool> last_input_gamepad{false};

    // Atomic mirrors for cross-thread callbacks (on_key window thread & on_hud_draw render thread).
    std::atomic<bool> atomic_notify_hud{true};
    std::atomic<uint32_t> atomic_combine_vk{0x77u};
    std::atomic<uint32_t> atomic_inspect_vk{0x78u};
    std::atomic<uint8_t> atomic_hud_anchor{0u};
    std::atomic<float> atomic_hud_inset_x{0.0f};
    std::atomic<float> atomic_hud_inset_y{0.0f};

    Config cfg{};
    gta6_mods::UserConfigLocation config_loc{};
    std::string config_path;
    ScarlettInventoryEngine engine{};
    ipc::PluginRuntimeStats stats{};
    bool logged_engine_fault = false;

#if defined(_WIN32)
    DynamicXInput xinput{};
#endif
    GamepadChordDetector gamepad_detector{};

    // Stow-settle & deferred async-removal state machine (script tick thread only).
    double elapsed_ms = 0.0;
    double gameplay_ready_since_ms = -1.0;
    double next_poll_ms = 0.0;
    double next_passive_scan_ms = 0.0;
    double pending_combine_at_ms = -1.0;
    uint64_t pending_fingerprint = 0u;
    double last_combine_ms = -100000.0;
    uint32_t prev_carry_slots = 0u;
    vise::NativeHandle last_vehicle{};
    uint64_t last_trunk_fingerprint = 0u;
    PendingRemovalCleanup pending_cleanup{};

    std::mutex toast_mu;
    ToastState toast{};
};

PluginContext g_mod{};

void sync_atomic_cfg() noexcept
{
    g_mod.atomic_notify_hud.store(g_mod.cfg.notify_hud, std::memory_order_relaxed);
    g_mod.atomic_combine_vk.store(g_mod.cfg.combine_hotkey_vk, std::memory_order_relaxed);
    g_mod.atomic_inspect_vk.store(g_mod.cfg.inspect_hotkey_vk, std::memory_order_relaxed);
    g_mod.atomic_hud_anchor.store(g_mod.cfg.hud_anchor, std::memory_order_relaxed);
    g_mod.atomic_hud_inset_x.store(g_mod.cfg.hud_inset_x_pct, std::memory_order_relaxed);
    g_mod.atomic_hud_inset_y.store(g_mod.cfg.hud_inset_y_pct, std::memory_order_relaxed);
}

void request_combine(bool dry) noexcept
{
    // Keep the first request's mode until its result has been delivered.
    auto expected = ManualRequest::Idle;
    g_mod.manual_request.compare_exchange_strong(
        expected, dry ? ManualRequest::Preview : ManualRequest::Combine);
}

// Runs on whichever game thread commits an inventory transaction.
// Touches ONLY an atomic counter and forwards immediately to the original.
void on_inventory_commit_detour(uint64_t query, uint32_t* tx_id, uint64_t* tx)
{
    g_mod.commit_seq.fetch_add(1u, std::memory_order_relaxed);
    if (g_mod.orig_commit_tx)
        g_mod.orig_commit_tx(query, tx_id, tx);
}

gta6_mods::UserConfigLocation resolve_trunk_config_location()
{
    std::filesystem::path runner_root = std::filesystem::current_path();
    std::filesystem::path dll_dir = runner_root;
#if defined(_WIN32)
    HMODULE mod = nullptr;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                               GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&resolve_trunk_config_location), &mod) != 0 &&
        mod != nullptr) {
        wchar_t path_buf[MAX_PATH]{};
        const DWORD len = GetModuleFileNameW(mod, path_buf, MAX_PATH);
        if (len > 0u && len < MAX_PATH) {
            dll_dir = std::filesystem::path(path_buf).parent_path();
            runner_root = (dll_dir.filename() == L"plugins" && dll_dir.has_parent_path())
                              ? dll_dir.parent_path()
                              : dll_dir;
        }
    }
#endif
    const std::array<std::filesystem::path, 3> legacy = {
        runner_root / "trunk_bag_combiner.ini",
        runner_root / "mods" / "trunk_bag_combiner" / "trunk_bag_combiner.ini",
        dll_dir / "trunk_bag_combiner.ini",
    };
    return gta6_mods::resolve_user_config(
        runner_root, "trunk_bag_combiner", "trunk_bag_combiner.ini", legacy);
}

void log_multiline(vise::Host host, const std::string& text) noexcept
{
    std::size_t pos = 0u;
    while (pos < text.size()) {
        const std::size_t nl = text.find('\n', pos);
        const std::size_t end = (nl == std::string::npos) ? text.size() : nl;
        if (end > pos)
            host.log(VISE_LOG_INFO, std::string_view(text.data() + pos, end - pos));
        if (nl == std::string::npos)
            break;
        pos = nl + 1u;
    }
}

void push_fallback_toast(std::string_view msg, bool is_error = false)
{
    std::lock_guard<std::mutex> lock(g_mod.toast_mu);
    g_mod.toast.text.assign(msg);
    g_mod.toast.remaining_seconds = 4.5;
    g_mod.toast.is_error = is_error;
}

void emit_json(std::string_view event_name, const std::string& json) noexcept
{
    if (!g_mod.host.has_events())
        return;
    (void)g_mod.host.emit_event(event_name, json, VISE_EVENT_EMIT_EXCLUDE_SELF);
}

void sync_engine_status()
{
    g_mod.stats.tx_pipeline_ready = g_mod.engine.has_tx_pipeline();
    g_mod.stats.engine_faulted = g_mod.engine.is_faulted();
    g_mod.stats.fault_summary = g_mod.engine.fault_summary();
    g_mod.stats.last_input_gamepad = g_mod.last_input_gamepad.load(std::memory_order_relaxed);
    if (g_mod.stats.engine_faulted && !g_mod.logged_engine_fault) {
        g_mod.logged_engine_fault = true;
        g_mod.host.log(VISE_LOG_WARN,
                       "trunk_bag_combiner: SEH fault isolated in subsystem(s): " +
                           g_mod.stats.fault_summary + " (using safe fallback)");
    }
}

void broadcast_state()
{
    sync_engine_status();
    emit_json(ipc::kEventState, ipc::build_state_json(g_mod.cfg, g_mod.stats));
}

uint32_t query_player_carry_slots() noexcept
{
    if (!g_mod.host.has_natives())
        return 0u;
    vise::NativeCall ped_call{};
    if (g_mod.host.invoke_native(vise::natives::PLAYER::PLAYER_PED_ID, ped_call) != VISE_OK)
        return 0u;
    const auto ped = ped_call.return_handle();
    if (!ped.valid())
        return 0u;
    vise::NativeCall carry_call{};
    carry_call.push_handle(ped);
    if (g_mod.host.invoke_native(vise::natives::ENTITY::_GET_NUMBER_OF_FILLED_CARRY_SLOTS, carry_call) != VISE_OK)
        return 0u;
    return carry_call.return_u32();
}

void run_inspect_now()
{
    if (!g_mod.host.has_natives()) {
        g_mod.stats.last_status = "Natives unavailable (offline host)";
        emit_json(ipc::kEventInspectData, "{\"veh_valid\":false,\"bag_count\":0,\"bags\":[]}");
        broadcast_state();
        return;
    }

    if (!is_gameplay_ready(g_mod.host)) {
        g_mod.stats.last_status = "Waiting for gameplay to finish loading";
        emit_json(ipc::kEventInspectData, "{\"veh_valid\":false,\"bag_count\":0,\"bags\":[]}");
        broadcast_state();
        return;
    }

    float dist = 0.0f;
    const auto veh = find_player_trunk_vehicle(g_mod.host, g_mod.cfg, &dist);
    VehicleTrunkSnapshot snap =
        scan_vehicle_trunk(g_mod.host, g_mod.engine, veh, g_mod.cfg, /*collect_diagnostics=*/true, /*include_carried=*/true);
    snap.distance_to_player = dist;

    ConsolidationOptions opts{};
    opts.remove_empty_bags = g_mod.cfg.remove_empty_bags;
    opts.merge_across_bag_variants = g_mod.cfg.merge_across_bag_variants;
    const MergePlan preview = plan_trunk_consolidation(snap.bags, opts);

    const std::string dump = format_inspect_report(snap, preview, g_mod.cfg);
    log_multiline(g_mod.host, dump);

    g_mod.stats.last_status = snap.vehicle_valid
                                  ? ("Inspected trunk (" + std::to_string(preview.bags_before) + " bag(s))")
                                  : "No vehicle trunk nearby";

    emit_json(ipc::kEventInspectData, ipc::build_inspect_json(snap, preview, g_mod.cfg));
    broadcast_state();

    if (g_mod.cfg.notify_hud && !g_mod.luau_ui_connected.load(std::memory_order_relaxed))
        push_fallback_toast(g_mod.stats.last_status, !snap.vehicle_valid);
}

void process_pending_removal_cleanup()
{
    auto& pc = g_mod.pending_cleanup;
    if (!pc.active || g_mod.elapsed_ms < pc.next_check_ms)
        return;

    ++pc.attempts;
    uint32_t newly_freed = 0u;
    confirm_or_retry_removals(g_mod.host, g_mod.engine, pc.removals, newly_freed);
    if (newly_freed > 0u) {
        pc.report.bags_freed += newly_freed;
        pc.report.removals_unconfirmed =
            (pc.report.removals_unconfirmed >= newly_freed)
                ? (pc.report.removals_unconfirmed - newly_freed)
                : 0u;
        pc.report.bags_after = pc.report.bags_before - pc.report.bags_freed;
        g_mod.stats.total_bags_freed += newly_freed;
    }

    constexpr uint32_t kMaxCleanupAttempts = 3u;
    if (!pc.removals.empty() && pc.attempts < kMaxCleanupAttempts) {
        pc.next_check_ms = g_mod.elapsed_ms + 150.0;
        return;
    }

    pc.active = false;
    pc.removals.clear();
    if (newly_freed > 0u) {
        pc.report.ok = (pc.report.transfers_failed == 0u && pc.report.removals_unconfirmed == 0u);
        char buf[192]{};
        if (pc.report.ok) {
            std::snprintf(buf, sizeof(buf),
                          "Combined %u -> %u bags (%u slot(s) freed, %lld item(s) packed)",
                          pc.report.bags_before, pc.report.bags_after, pc.report.bags_freed,
                          static_cast<long long>(pc.report.units_moved));
        } else {
            std::snprintf(buf, sizeof(buf),
                          "Loot packed (%lld items, $%lld). Slots freed: %u confirmed, %u unconfirmed.",
                          static_cast<long long>(pc.report.units_moved),
                          static_cast<long long>(pc.report.cash_moved),
                          pc.report.bags_freed, pc.report.removals_unconfirmed);
        }
        pc.report.summary = buf;
        g_mod.stats.last_status = pc.report.summary;

        ConsolidationOptions opts{};
        opts.remove_empty_bags = g_mod.cfg.remove_empty_bags;
        opts.merge_across_bag_variants = g_mod.cfg.merge_across_bag_variants;
        const VehicleTrunkSnapshot after_snap =
            scan_vehicle_trunk(g_mod.host, g_mod.engine, pc.vehicle, g_mod.cfg, false, pc.triggered_manually);
        g_mod.last_trunk_fingerprint = after_snap.fingerprint;

        emit_json(ipc::kEventResult, ipc::build_result_json(pc.report));
        emit_json(ipc::kEventInspectData,
                  ipc::build_inspect_json(after_snap, plan_trunk_consolidation(after_snap.bags, opts), g_mod.cfg));
        broadcast_state();
    }
}

void run_combine_now(bool force_dry_run, bool triggered_manually)
{
    if (!g_mod.host.has_natives()) {
        ExecutionReport offline{};
        offline.ok = false;
        offline.automatic = !triggered_manually;
        offline.summary = "Natives unavailable (offline host)";
        g_mod.stats.last_status = offline.summary;
        emit_json(ipc::kEventResult, ipc::build_result_json(offline));
        broadcast_state();
        return;
    }

    if (!is_gameplay_ready(g_mod.host)) {
        if (triggered_manually) {
            ExecutionReport loading{};
            loading.ok = false;
            loading.summary = "Wait until gameplay finishes loading first";
            g_mod.stats.last_status = loading.summary;
            emit_json(ipc::kEventResult, ipc::build_result_json(loading));
            broadcast_state();
        }
        return;
    }

    float dist = 0.0f;
    const auto veh = find_player_trunk_vehicle(g_mod.host, g_mod.cfg, &dist);
    if (!veh.valid()) {
        if (triggered_manually) {
            ExecutionReport none{};
            none.ok = false;
            none.summary = "Stand within trunk range of a vehicle first";
            g_mod.stats.last_status = none.summary;
            emit_json(ipc::kEventResult, ipc::build_result_json(none));
            broadcast_state();
            if (g_mod.cfg.notify_hud && !g_mod.luau_ui_connected.load(std::memory_order_relaxed))
                push_fallback_toast(none.summary, true);
        }
        return;
    }

    if (!triggered_manually && veh != g_mod.last_vehicle)
        return;
    VehicleTrunkSnapshot snap = scan_vehicle_trunk(g_mod.host, g_mod.engine, veh, g_mod.cfg,
                                                   false, triggered_manually);
    snap.distance_to_player = dist;
    // If the contents changed again during the settle delay, let the next
    // passive scan observe and settle the new snapshot before editing anything.
    if (!triggered_manually && snap.fingerprint != g_mod.pending_fingerprint)
        return;

    ConsolidationOptions opts{};
    opts.remove_empty_bags = g_mod.cfg.remove_empty_bags;
    opts.merge_across_bag_variants = g_mod.cfg.merge_across_bag_variants;
    const MergePlan plan = plan_trunk_consolidation(snap.bags, opts);

    if (!plan.has_work && !triggered_manually) {
        g_mod.last_vehicle = veh;
        g_mod.last_trunk_fingerprint = snap.fingerprint;
        return;
    }

    Config run_cfg = g_mod.cfg;
    if (force_dry_run)
        run_cfg.dry_run = true;

    ExecutionReport report = execute_merge_plan(g_mod.host, g_mod.engine, snap, plan, run_cfg);
    report.automatic = !triggered_manually;
    g_mod.last_combine_ms = g_mod.elapsed_ms;
    g_mod.last_vehicle = veh;

    // Refresh post-merge fingerprint so we don't immediately re-trigger on our own edit.
    const VehicleTrunkSnapshot after_snap =
        scan_vehicle_trunk(g_mod.host, g_mod.engine, veh, g_mod.cfg, false, triggered_manually);
    g_mod.last_trunk_fingerprint = after_snap.fingerprint;

    if (report.transfers_failed == 0u && !report.dry_run && report.transfers_applied > 0u) {
        ++g_mod.stats.combines_completed;
        g_mod.stats.total_bags_freed += report.bags_freed;
        g_mod.stats.total_units_moved += report.units_moved;
        g_mod.stats.total_cash_moved += report.cash_moved;
    }
    g_mod.stats.last_status = report.summary;

    // Schedule deferred confirmation if an async inventory TX had not settled yet.
    if (!report.dry_run && report.transfers_failed == 0u && !report.pending_removals.empty()) {
        g_mod.pending_cleanup.active = true;
        g_mod.pending_cleanup.triggered_manually = triggered_manually;
        g_mod.pending_cleanup.vehicle = veh;
        g_mod.pending_cleanup.removals = report.pending_removals;
        g_mod.pending_cleanup.report = report;
        g_mod.pending_cleanup.attempts = 0u;
        g_mod.pending_cleanup.next_check_ms = g_mod.elapsed_ms + 120.0;
    } else {
        g_mod.pending_cleanup.active = false;
        g_mod.pending_cleanup.removals.clear();
    }

    if (report.transfers_applied > 0u || triggered_manually || !report.ok || g_mod.cfg.verbose_log) {
        g_mod.host.log(report.ok ? VISE_LOG_INFO : VISE_LOG_WARN,
                       "trunk_bag_combiner: " + report.summary);
        emit_json(ipc::kEventResult, ipc::build_result_json(report));
        emit_json(ipc::kEventInspectData,
                  ipc::build_inspect_json(after_snap, plan_trunk_consolidation(after_snap.bags, opts), g_mod.cfg));
        broadcast_state();
        if (g_mod.cfg.notify_hud && !g_mod.luau_ui_connected.load(std::memory_order_relaxed))
            push_fallback_toast(report.summary, !report.ok);
    }
}

void VISE_CALL on_event(void* /*user*/, vise_str_view_t name_v, vise_str_view_t payload_v)
{
    try {
        const std::string_view name = vise::view(name_v);
        const std::string_view payload = vise::view(payload_v);

        if (name == ipc::kEventUiDisconnect) {
            g_mod.luau_ui_connected.store(false, std::memory_order_relaxed);
            return;
        }

        g_mod.luau_ui_connected.store(true, std::memory_order_relaxed);

        if (name == ipc::kEventCmdCombine) {
            g_mod.last_input_gamepad.store(false, std::memory_order_relaxed);
            const bool dry = ipc::json_get_bool(payload, "dry_run").value_or(false);
            request_combine(dry);
        } else if (name == ipc::kEventCmdInspect) {
            g_mod.last_input_gamepad.store(false, std::memory_order_relaxed);
            g_mod.inspect_requested.store(true, std::memory_order_relaxed);
        } else if (name == ipc::kEventCmdGetState) {
            g_mod.state_broadcast_requested.store(true, std::memory_order_relaxed);
        } else if (name == ipc::kEventCmdReloadConfig) {
            g_mod.reload_config_requested.store(true, std::memory_order_relaxed);
        } else if (name == ipc::kEventCmdResetStats) {
            g_mod.stats.combines_completed = 0u;
            g_mod.stats.total_bags_freed = 0u;
            g_mod.stats.total_units_moved = 0;
            g_mod.stats.total_cash_moved = 0;
            g_mod.stats.last_status = "Session stats cleared";
            g_mod.state_broadcast_requested.store(true, std::memory_order_relaxed);
        } else if (name == ipc::kEventCmdSetConfig) {
            if (auto v = ipc::json_get_bool(payload, "auto_combine"))
                g_mod.cfg.auto_combine = *v;
            if (auto v = ipc::json_get_bool(payload, "remove_empty_bags"))
                g_mod.cfg.remove_empty_bags = *v;
            if (auto v = ipc::json_get_bool(payload, "dry_run"))
                g_mod.cfg.dry_run = *v;
            if (auto v = ipc::json_get_bool(payload, "notify_hud"))
                g_mod.cfg.notify_hud = *v;
            if (auto v = ipc::json_get_bool(payload, "auto_detect_bags"))
                g_mod.cfg.auto_detect_bags = *v;
            if (auto v = ipc::json_get_bool(payload, "verbose_log"))
                g_mod.cfg.verbose_log = *v;
            if (auto v = ipc::json_get_bool(payload, "merge_across_bag_variants"))
                g_mod.cfg.merge_across_bag_variants = *v;
            if (auto v = ipc::json_get_bool(payload, "category_top_up"))
                g_mod.cfg.category_top_up = *v;
            if (auto v = ipc::json_get_int(payload, "settle_delay_ms")) {
                g_mod.cfg.settle_delay_ms =
                    static_cast<uint32_t>(std::clamp<int64_t>(*v, 150, 5000));
            }
            if (auto v = ipc::json_get_float(payload, "max_vehicle_distance_m")) {
                g_mod.cfg.max_vehicle_distance_m =
                    static_cast<float>(std::clamp(*v, 2.0, 25.0));
            }
            if (auto v = ipc::json_get_int(payload, "stash_bag_capacity_points")) {
                g_mod.cfg.stash_bag_capacity_points =
                    std::clamp<int64_t>(*v, 10000, 10000000);
            }
            if (auto v = ipc::json_get_int(payload, "combine_hotkey_vk")) {
                if (*v >= 0 && *v <= 255)
                    g_mod.cfg.combine_hotkey_vk = static_cast<uint32_t>(*v);
            } else if (auto s = ipc::json_get_string(payload, "combine_hotkey_name")) {
                uint32_t vk = 0u;
                if (key_name_to_vk(*s, vk))
                    g_mod.cfg.combine_hotkey_vk = vk;
            }
            if (auto v = ipc::json_get_int(payload, "inspect_hotkey_vk")) {
                if (*v >= 0 && *v <= 255)
                    g_mod.cfg.inspect_hotkey_vk = static_cast<uint32_t>(*v);
            } else if (auto s = ipc::json_get_string(payload, "inspect_hotkey_name")) {
                uint32_t vk = 0u;
                if (key_name_to_vk(*s, vk))
                    g_mod.cfg.inspect_hotkey_vk = vk;
            }
            if (auto v = ipc::json_get_bool(payload, "gamepad_enabled"))
                g_mod.cfg.gamepad_enabled = *v;
            if (auto s = ipc::json_get_string(payload, "gamepad_combine_chord")) {
                uint16_t mask = 0u;
                if (parse_gamepad_chord(*s, mask))
                    g_mod.cfg.gamepad_combine_mask = mask;
            }
            if (auto s = ipc::json_get_string(payload, "gamepad_inspect_chord")) {
                uint16_t mask = 0u;
                if (parse_gamepad_chord(*s, mask))
                    g_mod.cfg.gamepad_inspect_mask = mask;
            }
            if (auto v = ipc::json_get_int(payload, "hud_anchor")) {
                g_mod.cfg.hud_anchor =
                    static_cast<uint8_t>(std::clamp<int64_t>(*v, 0, kHudAnchorMax));
            } else if (auto s = ipc::json_get_string(payload, "hud_anchor_name")) {
                uint8_t anchor = 0u;
                if (parse_hud_anchor(*s, anchor))
                    g_mod.cfg.hud_anchor = anchor;
            }
            if (auto v = ipc::json_get_float(payload, "hud_inset_x_pct")) {
                g_mod.cfg.hud_inset_x_pct = static_cast<float>(std::clamp(*v, 0.0, 30.0));
            }
            if (auto v = ipc::json_get_float(payload, "hud_inset_y_pct")) {
                g_mod.cfg.hud_inset_y_pct = static_cast<float>(std::clamp(*v, 0.0, 25.0));
            }
            sync_atomic_cfg();
            if (!g_mod.config_loc.primary_path.empty()) {
                (void)gta6_mods::save_user_config_mirrored(
                    g_mod.config_loc, serialize_config_ini(g_mod.cfg));
            }
            g_mod.state_broadcast_requested.store(true, std::memory_order_relaxed);
        }
    } catch (...) {
    }
}

void VISE_CALL on_key(void* /*user*/, uint32_t vk_code, int32_t down, uint32_t modifiers)
{
    if (down == 0 || (modifiers & VISE_KEY_MOD_REPEAT) != 0u)
        return;
    // Ignore chorded system/editor shortcuts (Ctrl/Alt/Shift + key).
    if ((modifiers & (VISE_KEY_MOD_CTRL | VISE_KEY_MOD_ALT | VISE_KEY_MOD_SHIFT)) != 0u)
        return;
    // Let the Luau UI handle hotkeys when connected to avoid double-firing.
    if (g_mod.luau_ui_connected.load(std::memory_order_relaxed))
        return;

    const uint32_t combine_vk = g_mod.atomic_combine_vk.load(std::memory_order_relaxed);
    const uint32_t inspect_vk = g_mod.atomic_inspect_vk.load(std::memory_order_relaxed);
    if (combine_vk != 0u && vk_code == combine_vk) {
        g_mod.last_input_gamepad.store(false, std::memory_order_relaxed);
        request_combine(false);
    } else if (inspect_vk != 0u && vk_code == inspect_vk) {
        g_mod.last_input_gamepad.store(false, std::memory_order_relaxed);
        g_mod.inspect_requested.store(true, std::memory_order_relaxed);
    }
}

void VISE_CALL on_hud_draw(void* /*user*/, const vise_draw_api_v1* draw)
{
    if (!g_mod.atomic_notify_hud.load(std::memory_order_relaxed) ||
        g_mod.luau_ui_connected.load(std::memory_order_relaxed)) {
        return;
    }
    constexpr uint32_t kDrawAbi14MinSize =
        static_cast<uint32_t>(offsetof(vise_draw_api_v1, measure_text) + sizeof(draw->measure_text));
    if (!draw || draw->size < kDrawAbi14MinSize || !draw->draw_rect || !draw->draw_text)
        return;

    std::string text;
    double rem = 0.0;
    bool is_err = false;
    {
        std::lock_guard<std::mutex> lock(g_mod.toast_mu);
        if (g_mod.toast.remaining_seconds <= 0.0 || g_mod.toast.text.empty())
            return;
        text = g_mod.toast.text;
        rem = g_mod.toast.remaining_seconds;
        is_err = g_mod.toast.is_error;
    }

    const float alpha = static_cast<float>(std::clamp(rem, 0.0, 1.0));
    const float w = 440.0f;
    const float h = 44.0f;
    const float vw = draw->viewport_width;
    const float vh = draw->viewport_height;
    const float inset_x = vw * (g_mod.atomic_hud_inset_x.load(std::memory_order_relaxed) / 100.0f);
    const float inset_y = vh * (g_mod.atomic_hud_inset_y.load(std::memory_order_relaxed) / 100.0f);
    const auto anchor = static_cast<HudAnchor>(g_mod.atomic_hud_anchor.load(std::memory_order_relaxed));

    float x = (vw > w + 32.0f) ? (vw - inset_x - w - 24.0f) : 24.0f;
    float y = 24.0f + inset_y;
    switch (anchor) {
    case HudAnchor::TopLeft:
        x = 24.0f + inset_x;
        y = 24.0f + inset_y;
        break;
    case HudAnchor::BottomLeft:
        x = 24.0f + inset_x;
        y = std::max(24.0f, vh - inset_y - h - 24.0f);
        break;
    case HudAnchor::BottomRight:
        x = std::max(24.0f, vw - inset_x - w - 24.0f);
        y = std::max(24.0f, vh - inset_y - h - 24.0f);
        break;
    case HudAnchor::RightMid:
        x = std::max(24.0f, vw - inset_x - w - 24.0f);
        y = std::max(24.0f, vh * 0.52f - inset_y);
        break;
    case HudAnchor::TopRight:
    default:
        x = std::max(24.0f, vw - inset_x - w - 24.0f);
        y = 24.0f + inset_y;
        break;
    }

    draw->draw_rect(draw->ctx, x, y, w, h, 0.06f, 0.07f, 0.11f, 0.86f * alpha, 8.0f);
    if (is_err)
        draw->draw_rect(draw->ctx, x, y, 4.0f, h, 0.94f, 0.28f, 0.34f, alpha, 2.0f);
    else
        draw->draw_rect(draw->ctx, x, y, 4.0f, h, 0.18f, 0.86f, 0.64f, alpha, 2.0f);

    draw->draw_text(draw->ctx, x + 14.0f, y + 13.0f, vise::view(text), 0.92f,
                    0.95f, 0.97f, 1.0f, alpha, VISE_TEXT_ALIGN_LEFT);
}

void poll_gamepad_triggers(bool gameplay_ready)
{
#if defined(_WIN32)
    if (!g_mod.cfg.gamepad_enabled) {
        g_mod.gamepad_detector.reset();
        if (g_mod.stats.gamepad_connected) {
            g_mod.stats.gamepad_connected = false;
            g_mod.state_broadcast_requested.store(true, std::memory_order_relaxed);
        }
        return;
    }

    uint16_t buttons = 0u;
    const bool connected = g_mod.xinput.poll(g_mod.elapsed_ms, buttons);
    if (connected != g_mod.stats.gamepad_connected) {
        g_mod.stats.gamepad_connected = connected;
        g_mod.state_broadcast_requested.store(true, std::memory_order_relaxed);
    }
    if (!connected) {
        g_mod.gamepad_detector.reset();
        return;
    }

    // Do not fire controller chords while paused in menus, loading, or seated inside a vehicle.
    if (!gameplay_ready || g_mod.host.is_menu_open() || is_player_in_any_vehicle(g_mod.host)) {
        g_mod.gamepad_detector.reset();
        return;
    }

    const GamepadAction act = g_mod.gamepad_detector.update(
        buttons, g_mod.cfg.gamepad_combine_mask, g_mod.cfg.gamepad_inspect_mask);
    if (act == GamepadAction::Combine) {
        g_mod.last_input_gamepad.store(true, std::memory_order_relaxed);
        request_combine(false);
    } else if (act == GamepadAction::Inspect) {
        g_mod.last_input_gamepad.store(true, std::memory_order_relaxed);
        g_mod.inspect_requested.store(true, std::memory_order_relaxed);
    }
#else
    (void)gameplay_ready;
#endif
}

void VISE_CALL on_tick(void* /*user*/, double dt_seconds)
{
    try {
        if (dt_seconds > 0.0 && dt_seconds < 10.0) {
            g_mod.elapsed_ms += dt_seconds * 1000.0;
            std::lock_guard<std::mutex> lock(g_mod.toast_mu);
            if (g_mod.toast.remaining_seconds > 0.0)
                g_mod.toast.remaining_seconds = std::max(0.0, g_mod.toast.remaining_seconds - dt_seconds);
        }

        g_mod.stats.natives_live = g_mod.host.has_natives();

        if (g_mod.reload_config_requested.exchange(false, std::memory_order_relaxed)) {
            if (!g_mod.config_path.empty()) {
                Config reloaded{};
                if (load_config_file(g_mod.config_path, reloaded)) {
                    g_mod.cfg = std::move(reloaded);
                    sync_atomic_cfg();
                    (void)gta6_mods::save_user_config_mirrored(
                        g_mod.config_loc, serialize_config_ini(g_mod.cfg));
                    g_mod.stats.last_status = "Reloaded trunk_bag_combiner.ini";
                } else {
                    g_mod.stats.last_status = "Could not read trunk_bag_combiner.ini";
                }
            }
            g_mod.state_broadcast_requested.store(true, std::memory_order_relaxed);
        }

        const bool gameplay_ready = g_mod.stats.natives_live && is_gameplay_ready(g_mod.host);
        if (gameplay_ready != g_mod.stats.gameplay_ready) {
            g_mod.stats.gameplay_ready = gameplay_ready;
            g_mod.state_broadcast_requested.store(true, std::memory_order_relaxed);
        }

        poll_gamepad_triggers(gameplay_ready);

        if (g_mod.pending_cleanup.active && gameplay_ready)
            process_pending_removal_cleanup();

        if (g_mod.state_broadcast_requested.exchange(false, std::memory_order_relaxed))
            broadcast_state();

        if (g_mod.inspect_requested.exchange(false, std::memory_order_relaxed))
            run_inspect_now();

        const auto request = g_mod.manual_request.load();
        if (request != ManualRequest::Idle) {
            struct ReleaseRequest {
                ~ReleaseRequest() { g_mod.manual_request.store(ManualRequest::Idle); }
            } release_request;
            g_mod.pending_combine_at_ms = -1.0;
            run_combine_now(request == ManualRequest::Preview, /*triggered_manually=*/true);
            return;
        }

        if (!g_mod.cfg.auto_combine || !g_mod.stats.natives_live) {
            g_mod.pending_combine_at_ms = -1.0;
            g_mod.last_vehicle = {};
            return;
        }

        // Never probe vehicles, inventories, or ItemSets during loading screens,
        // cutscenes, character switches, or before the player ped is active.
        if (!gameplay_ready) {
            g_mod.gameplay_ready_since_ms = -1.0;
            g_mod.last_vehicle = {};
            g_mod.pending_combine_at_ms = -1.0;
            g_mod.prev_carry_slots = 0u;
            return;
        }
        if (g_mod.gameplay_ready_since_ms < 0.0)
            g_mod.gameplay_ready_since_ms = g_mod.elapsed_ms;

        // Wait a 3-second settle grace window after initial load / player switch
        // before starting background auto-combine checks.
        constexpr double kGameplayStartupGraceMs = 3000.0;
        if ((g_mod.elapsed_ms - g_mod.gameplay_ready_since_ms) < kGameplayStartupGraceMs)
            return;

        // Trigger 1: Verified 1.0.2.1 CInventoryTransaction::Commit hook observed a transaction.
        const uint64_t cur_commit = g_mod.commit_seq.load(std::memory_order_relaxed);
        const bool commit_fired = (cur_commit != g_mod.last_seen_commit_seq);
        if (commit_fired)
            g_mod.last_seen_commit_seq = cur_commit;

        const bool pending = g_mod.pending_combine_at_ms >= 0.0;
        const bool cooldown_ready =
            (g_mod.elapsed_ms - g_mod.last_combine_ms) >= static_cast<double>(g_mod.cfg.combine_cooldown_ms);
        const bool settled_ready =
            pending && g_mod.elapsed_ms >= g_mod.pending_combine_at_ms && cooldown_ready;
        if (!commit_fired && !settled_ready && g_mod.elapsed_ms < g_mod.next_poll_ms)
            return;
        g_mod.next_poll_ms = g_mod.elapsed_ms + static_cast<double>(g_mod.cfg.poll_interval_ms);

        const auto carry_now = query_player_carry_slots();
        const bool carry_dropped = carry_now < g_mod.prev_carry_slots;
        g_mod.prev_carry_slots = carry_now;
        const auto veh = is_player_in_any_vehicle(g_mod.host)
            ? vise::NativeHandle{} : find_player_trunk_vehicle(g_mod.host, g_mod.cfg);
        if (veh != g_mod.last_vehicle || !veh.valid()) {
            // Loading or approaching a vehicle is not a stow. Also cancel
            // any queued work for a vehicle the player has just left.
            g_mod.pending_combine_at_ms = -1.0;
            g_mod.last_vehicle = {};
            if (!veh.valid())
                return;
        } else if (pending) {
            if (settled_ready) {
                g_mod.pending_combine_at_ms = -1.0;
                run_combine_now(/*force_dry_run=*/false, /*triggered_manually=*/false);
            }
            return;
        }

        // Carry and commit events accelerate the scan. They cannot authorize
        // a write without a change to this particular trunk.
        constexpr double kPassiveScanIntervalMs = 1000.0;
        if (!commit_fired && !carry_dropped && g_mod.elapsed_ms < g_mod.next_passive_scan_ms)
            return;
        g_mod.next_passive_scan_ms = g_mod.elapsed_ms + kPassiveScanIntervalMs;
        const auto snap = scan_vehicle_trunk(g_mod.host, g_mod.engine, veh, g_mod.cfg);
        if (snap.bags.size() >= 2u && veh == g_mod.last_vehicle &&
            snap.fingerprint != g_mod.last_trunk_fingerprint) {
            g_mod.pending_fingerprint = snap.fingerprint;
            g_mod.pending_combine_at_ms = g_mod.elapsed_ms + g_mod.cfg.settle_delay_ms;
        } else {
            // Establish a read-only baseline even with just one stowed bag.
            g_mod.last_vehicle = snap.bags.empty() ? vise::NativeHandle{} : veh;
            g_mod.last_trunk_fingerprint = snap.fingerprint;
        }
    } catch (...) {
    }
}

void unregister_all() noexcept
{
    if (!g_mod.host)
        return;
    if (vise_handle_valid(g_mod.tick_handle))
        (void)g_mod.host.unregister_tick(g_mod.tick_handle);
    if (vise_handle_valid(g_mod.key_handle))
        (void)g_mod.host.unregister_key(g_mod.key_handle);
    if (vise_handle_valid(g_mod.hud_handle))
        (void)g_mod.host.unregister_hud(g_mod.hud_handle);
    if (vise_handle_valid(g_mod.hook_handle))
        (void)g_mod.host.unregister_hook(g_mod.hook_handle);
    for (auto& eh : g_mod.event_handles) {
        if (vise_handle_valid(eh))
            (void)g_mod.host.unsubscribe_event(eh);
        eh = {};
    }
    g_mod.tick_handle = {};
    g_mod.key_handle = {};
    g_mod.hud_handle = {};
    g_mod.hook_handle = {};
}

} // namespace

VISE_PLUGIN_ENTRY(const vise_host_api_v1* host, vise_plugin_info_v1* info)
{
    if (!host || !info)
        return VISE_ERR_INVALID_ARG;
    constexpr uint32_t kHostAbi11MinSize =
        static_cast<uint32_t>(offsetof(vise_host_api_v1, resolve_native_name) +
                              sizeof(host->resolve_native_name));
    if (host->abi_major != VISE_ABI_MAJOR || host->abi_minor < 1u || host->size < kHostAbi11MinSize)
        return VISE_ERR_ABI_MISMATCH;

    const vise::Host api(host);
    if (g_mod.host)
        return VISE_ERR_ALREADY_REGISTERED;
    if (const auto st = vise::fill_info(info, "trunk_bag_combiner", TRUNK_VERSION, "Unofficial GTA VI QoL");
        st != VISE_OK) {
        return st;
    }
    info->abi_minor = (host->abi_minor < VISE_ABI_MINOR) ? host->abi_minor : VISE_ABI_MINOR;

    g_mod.host = api;
    g_mod.cfg = {};
    g_mod.config_loc = resolve_trunk_config_location();
    g_mod.config_path = g_mod.config_loc.primary_path.string();
    const bool loaded = !g_mod.config_loc.load_path.empty() &&
                        load_config_file(g_mod.config_loc.load_path.string(), g_mod.cfg);
    if (!loaded || g_mod.config_loc.needs_persist) {
        // Persist user config outside the package folder + mirror to %LOCALAPPDATA%.
        (void)gta6_mods::save_user_config_mirrored(
            g_mod.config_loc, serialize_config_ini(g_mod.cfg));
    }
    sync_atomic_cfg();

#if defined(_WIN32)
    g_mod.xinput.init();
#endif
    g_mod.gamepad_detector.reset();
    g_mod.pending_cleanup = {};
    g_mod.logged_engine_fault = false;
    g_mod.elapsed_ms = 0.0;
    g_mod.gameplay_ready_since_ms = -1.0;
    g_mod.next_poll_ms = 0.0;
    g_mod.next_passive_scan_ms = 0.0;
    g_mod.pending_combine_at_ms = -1.0;
    g_mod.pending_fingerprint = 0u;
    g_mod.last_combine_ms = -100000.0;
    g_mod.prev_carry_slots = 0u;
    g_mod.last_vehicle = {};
    g_mod.last_trunk_fingerprint = 0u;
    g_mod.manual_request.store(ManualRequest::Idle, std::memory_order_relaxed);
    g_mod.inspect_requested.store(false, std::memory_order_relaxed);
    g_mod.reload_config_requested.store(false, std::memory_order_relaxed);
    g_mod.luau_ui_connected.store(false, std::memory_order_relaxed);
    g_mod.last_input_gamepad.store(false, std::memory_order_relaxed);

    g_mod.stats = {};
    g_mod.stats.natives_live = api.has_natives();

    // Probe matched 1.0.2.1 game image for binary-verified CInventory engine access.
    vise_target_image_info_v1 img{};
    img.size = sizeof(img);
    if (api.target_image(&img) == VISE_OK && img.base_address != 0u) {
        std::string resolve_msg;
        g_mod.engine.resolve(static_cast<uintptr_t>(img.base_address), img.image_size, &resolve_msg);
        g_mod.stats.engine_1021_verified = g_mod.engine.is_verified();
        g_mod.stats.tx_pipeline_ready = g_mod.engine.has_tx_pipeline();
        api.log(VISE_LOG_INFO, "trunk_bag_combiner: " + resolve_msg);
    } else {
        api.log(VISE_LOG_INFO,
                "trunk_bag_combiner: no target image matched yet (offline or native-only mode)");
    }

    // Optional ABI 1.6 hook on CInventoryTransaction::Commit (0x00DAABA0) with byte-verified prologue.
    if (g_mod.cfg.enable_commit_hook && api.has_hooks()) {
        const auto hst = api.register_hook(
            Scarlett1021Rvas::kCommitTransaction,
            &on_inventory_commit_detour,
            &g_mod.orig_commit_tx,
            &g_mod.hook_handle,
            Scarlett1021Rvas::kCommitPrologue);
        if (hst == VISE_OK) {
            g_mod.stats.commit_hook_active = true;
            api.log(VISE_LOG_INFO,
                    "trunk_bag_combiner: hooked 1.0.2.1 CInventoryTransaction::Commit for instant stow detection");
        } else {
            api.log(VISE_LOG_INFO,
                    "trunk_bag_combiner: commit hook skipped (using carry-slot & trunk-diff polling)");
        }
    }

    if (api.has_events()) {
        constexpr std::array<std::string_view, 7> kEvents = {
            ipc::kEventCmdCombine,
            ipc::kEventCmdInspect,
            ipc::kEventCmdSetConfig,
            ipc::kEventCmdGetState,
            ipc::kEventCmdResetStats,
            ipc::kEventCmdReloadConfig,
            ipc::kEventUiDisconnect,
        };
        for (std::size_t i = 0u; i < kEvents.size(); ++i)
            (void)api.subscribe_event(kEvents[i], &on_event, nullptr, &g_mod.event_handles[i]);
    }

    if (api.has_keyboard())
        (void)api.register_key(&on_key, nullptr, &g_mod.key_handle);

    if (api.has_overlay_draw())
        (void)api.register_hud(&on_hud_draw, nullptr, &g_mod.hud_handle);

    const auto tick_st = api.register_tick(&on_tick, nullptr, &g_mod.tick_handle);
    if (tick_st != VISE_OK) {
        unregister_all();
#if defined(_WIN32)
        g_mod.xinput.shutdown();
#endif
        g_mod.host = vise::Host(nullptr);
        return tick_st;
    }

    g_mod.stats.last_status = "Ready";
    g_mod.state_broadcast_requested.store(true, std::memory_order_relaxed);
    api.log(VISE_LOG_INFO, "trunk_bag_combiner v" TRUNK_VERSION " initialized");
    return VISE_OK;
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* host)
{
    if (g_mod.host.get() != host)
        return;
    unregister_all();
#if defined(_WIN32)
    g_mod.xinput.shutdown();
#endif
    g_mod.engine.reset();
    g_mod.pending_cleanup = {};
    g_mod.host.log(VISE_LOG_INFO, "trunk_bag_combiner: shutdown complete");
    g_mod.host = vise::Host(nullptr);
}

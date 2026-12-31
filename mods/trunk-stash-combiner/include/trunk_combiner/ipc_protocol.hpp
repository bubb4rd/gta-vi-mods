#pragma once

#include "trunk_combiner/combiner_core.hpp"
#include "trunk_combiner/config.hpp"
#include "trunk_combiner/vehicle_trunk_scanner.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace trunk_combiner::ipc {

inline constexpr std::string_view kEventCmdCombine      = "trunk_combiner:cmd_combine";
inline constexpr std::string_view kEventCmdInspect      = "trunk_combiner:cmd_inspect";
inline constexpr std::string_view kEventCmdSetConfig    = "trunk_combiner:cmd_set_config";
inline constexpr std::string_view kEventCmdGetState     = "trunk_combiner:cmd_get_state";
inline constexpr std::string_view kEventCmdResetStats   = "trunk_combiner:cmd_reset_stats";
inline constexpr std::string_view kEventCmdReloadConfig = "trunk_combiner:cmd_reload_config";
inline constexpr std::string_view kEventUiDisconnect    = "trunk_combiner:ui_disconnect";

inline constexpr std::string_view kEventState           = "trunk_combiner:state";
inline constexpr std::string_view kEventResult          = "trunk_combiner:result";
inline constexpr std::string_view kEventInspectData     = "trunk_combiner:inspect_data";

struct PluginRuntimeStats {
    bool natives_live = false;
    bool gameplay_ready = false;
    bool engine_1021_verified = false;
    bool tx_pipeline_ready = false;
    bool commit_hook_active = false;
    bool engine_faulted = false;
    bool gamepad_connected = false;
    bool last_input_gamepad = false;
    uint32_t combines_completed = 0u;
    uint32_t total_bags_freed = 0u;
    int64_t total_units_moved = 0;
    int64_t total_cash_moved = 0;
    std::string fault_summary;
    std::string last_status = "Idle";
};

[[nodiscard]] std::string escape_json(std::string_view s);

[[nodiscard]] std::string build_state_json(const Config& cfg, const PluginRuntimeStats& stats);

[[nodiscard]] std::string build_result_json(const ExecutionReport& report);

[[nodiscard]] std::string build_inspect_json(const VehicleTrunkSnapshot& snap,
                                             const MergePlan& preview,
                                             const Config& cfg = {});

// Lightweight, zero-dependency JSON field extractors for flat command objects.
[[nodiscard]] std::optional<bool> json_get_bool(std::string_view json, std::string_view key);
[[nodiscard]] std::optional<int64_t> json_get_int(std::string_view json, std::string_view key);
[[nodiscard]] std::optional<double> json_get_float(std::string_view json, std::string_view key);
[[nodiscard]] std::optional<std::string> json_get_string(std::string_view json, std::string_view key);

} // namespace trunk_combiner::ipc

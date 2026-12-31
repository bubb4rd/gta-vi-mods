#include "trunk_combiner/ipc_protocol.hpp"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <set>

namespace trunk_combiner::ipc {

std::string escape_json(std::string_view s)
{
    std::string out;
    out.reserve(s.size() + 8u);
    for (char ch : s) {
        const unsigned char u = static_cast<unsigned char>(ch);
        switch (ch) {
        case '"':  out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n";  break;
        case '\r': out += "\\r";  break;
        case '\t': out += "\\t";  break;
        default:
            if (u >= 0x20u && u != 0x7Fu) {
                out.push_back(ch);
            } else {
                out.push_back(' ');
            }
            break;
        }
    }
    return out;
}

std::string build_state_json(const Config& cfg, const PluginRuntimeStats& stats)
{
    std::ostringstream ss;
    ss << "{"
       << "\"natives_live\":" << (stats.natives_live ? "true" : "false") << ","
       << "\"engine_1021_verified\":" << (stats.engine_1021_verified ? "true" : "false") << ","
       << "\"tx_pipeline_ready\":" << (stats.tx_pipeline_ready ? "true" : "false") << ","
       << "\"commit_hook_active\":" << (stats.commit_hook_active ? "true" : "false") << ","
       << "\"auto_combine\":" << (cfg.auto_combine ? "true" : "false") << ","
       << "\"remove_empty_bags\":" << (cfg.remove_empty_bags ? "true" : "false") << ","
       << "\"dry_run\":" << (cfg.dry_run ? "true" : "false") << ","
       << "\"notify_hud\":" << (cfg.notify_hud ? "true" : "false") << ","
       << "\"merge_across_bag_variants\":" << (cfg.merge_across_bag_variants ? "true" : "false") << ","
       << "\"category_top_up\":" << (cfg.category_top_up ? "true" : "false") << ","
       << "\"settle_delay_ms\":" << cfg.settle_delay_ms << ","
       << "\"stash_bag_capacity_points\":" << cfg.stash_bag_capacity_points << ","
       << "\"combines_completed\":" << stats.combines_completed << ","
       << "\"total_bags_freed\":" << stats.total_bags_freed << ","
       << "\"total_units_moved\":" << stats.total_units_moved << ","
       << "\"total_cash_moved\":" << stats.total_cash_moved << ","
       << "\"last_status\":\"" << escape_json(stats.last_status) << "\""
       << "}";
    return ss.str();
}

std::string build_result_json(const ExecutionReport& report)
{
    std::ostringstream ss;
    ss << "{"
       << "\"ok\":" << (report.ok ? "true" : "false") << ","
       << "\"dry_run\":" << (report.dry_run ? "true" : "false") << ","
       << "\"automatic\":" << (report.automatic ? "true" : "false") << ","
       << "\"vehicle_inv_id\":" << report.vehicle_inv_id << ","
       << "\"bags_before\":" << report.bags_before << ","
       << "\"bags_after\":" << report.bags_after << ","
       << "\"bags_freed\":" << report.bags_freed << ","
       << "\"removals_unconfirmed\":" << report.removals_unconfirmed << ","
       << "\"transfers_applied\":" << report.transfers_applied << ","
       << "\"transfers_failed\":" << report.transfers_failed << ","
       << "\"carried_units_moved\":" << report.carried_units_moved << ","
       << "\"units_moved\":" << report.units_moved << ","
       << "\"cash_moved\":" << report.cash_moved << ","
       << "\"summary\":\"" << escape_json(report.summary) << "\""
       << "}";
    return ss.str();
}

std::string build_inspect_json(const VehicleTrunkSnapshot& snap, const MergePlan& preview)
{
    int64_t carried_cash = 0;
    for (const auto& op : preview.cash_transfers) {
        if (op.src_bag_index < snap.bags.size() && snap.bags[op.src_bag_index].carried)
            carried_cash += op.move_cash;
    }
    char model_hex[24]{};
    std::snprintf(model_hex, sizeof(model_hex), "0x%016llX",
                  static_cast<unsigned long long>(snap.vehicle_model_hash64));

    std::ostringstream ss;
    ss << "{"
       << "\"veh_valid\":" << (snap.vehicle_valid ? "true" : "false") << ","
       << "\"veh_model\":\"" << model_hex << "\","
       << "\"distance_m\":" << snap.distance_to_player << ","
       << "\"boot_angle\":" << snap.boot_door_angle << ","
       << "\"can_have_inv\":" << (snap.can_have_inventory ? "true" : "false") << ","
       << "\"veh_inv_id\":" << snap.vehicle_inv_id << ","
       << "\"root_containers\":" << snap.root_containers_found << ","
       << "\"attached_objects\":" << snap.attached_objects_found << ","
       << "\"bag_count\":" << preview.bags_before << ","
       << "\"has_carried\":" << (snap.bags.size() > preview.bags_before ? "true" : "false") << ","
       << "\"planned_carried_units\":" << preview.carried_units_moved << ","
       << "\"planned_transfers\":" << (preview.item_transfers.size() + preview.cash_transfers.size()) << ","
       << "\"planned_units\":" << preview.total_units_moved << ","
       << "\"planned_carried_cash\":" << carried_cash << ","
       << "\"planned_cash\":" << preview.total_cash_moved << ","
       << "\"planned_bags_freed\":" << preview.bags_freed << ","
       << "\"bags\":[";

    const std::size_t max_bags = snap.bags.size() < 16u ? snap.bags.size() : 16u;
    for (std::size_t i = 0u; i < max_bags; ++i) {
        const auto& b = snap.bags[i];
        if (i > 0u)
            ss << ",";
        char ih[16]{};
        char sh[16]{};
        std::snprintf(ih, sizeof(ih), "0x%08X", b.bag_item_hash);
        std::snprintf(sh, sizeof(sh), "0x%08X", b.bag_slot_hash);
        const int fill_pct = static_cast<int>(b.fill_ratio() * 100.0 + 0.5);
        ss << "{"
           << "\"idx\":" << b.bag_index << ","
           << "\"carried\":" << (b.carried ? "true" : "false") << ","
           << "\"kind\":\"" << storage_kind_name(b.storage_kind) << "\","
           << "\"inv_id\":" << b.content_inv_id << ","
           << "\"item_hash\":\"" << ih << "\","
           << "\"slot_hash\":\"" << sh << "\","
           << "\"stacks\":" << b.items.size() << ","
           << "\"units\":" << b.total_quantity() << ","
           << "\"weight_pts\":" << b.effective_weighted_units() << ","
           << "\"max_weight_pts\":" << b.max_total_units << ","
           << "\"cash\":" << b.loot_cash << ","
           << "\"fill_pct\":" << fill_pct;
        if (b.per_category) {
            ss << ",\"categories\":[";
            std::set<uint32_t> seen;
            for (const auto& st : b.items) {
                if (!st.category_hash || !seen.insert(st.category_hash).second)
                    continue;
                if (seen.size() > 1)
                    ss << ",";
                char category[16]{};
                std::snprintf(category, sizeof(category), "0x%08X", st.category_hash);
                const auto used = b.category_weight(st.category_hash);
                const bool full = used >= b.max_total_units ||
                    (b.snap_full_units > 0 && used >= b.snap_full_units);
                ss << "{\"hash\":\"" << category << "\",\"used\":" << used
                   << ",\"size_tag\":" << st.size_tag_hash
                   << ",\"full\":" << (full ? "true" : "false") << "}";
            }
            ss << "]";
        }
        ss << "}";
    }
    ss << "]}";
    return ss.str();
}

namespace {

std::optional<std::string_view> find_json_value(std::string_view json, std::string_view key)
{
    std::string needle = "\"";
    needle.append(key);
    needle.push_back('"');

    std::size_t pos = json.find(needle);
    while (pos != std::string_view::npos) {
        std::size_t cur = pos + needle.size();
        while (cur < json.size() && std::isspace(static_cast<unsigned char>(json[cur])) != 0)
            ++cur;
        if (cur < json.size() && json[cur] == ':') {
            ++cur;
            while (cur < json.size() && std::isspace(static_cast<unsigned char>(json[cur])) != 0)
                ++cur;
            return json.substr(cur);
        }
        pos = json.find(needle, pos + 1u);
    }
    return std::nullopt;
}

} // namespace

std::optional<bool> json_get_bool(std::string_view json, std::string_view key)
{
    const auto tail = find_json_value(json, key);
    if (!tail.has_value())
        return std::nullopt;
    if (tail->starts_with("true"))
        return true;
    if (tail->starts_with("false"))
        return false;
    return std::nullopt;
}

std::optional<int64_t> json_get_int(std::string_view json, std::string_view key)
{
    const auto tail = find_json_value(json, key);
    if (!tail.has_value() || tail->empty())
        return std::nullopt;
    std::string buf(tail->substr(0u, std::min<std::size_t>(tail->size(), 32u)));
    char* end = nullptr;
    const long long val = std::strtoll(buf.c_str(), &end, 10);
    if (end == buf.c_str())
        return std::nullopt;
    return static_cast<int64_t>(val);
}

} // namespace trunk_combiner::ipc

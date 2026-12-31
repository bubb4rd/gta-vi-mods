#include "trunk_combiner/ipc_protocol.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <locale>
#include <set>
#include <sstream>

namespace trunk_combiner::ipc {

namespace {

std::string format_json_number(double v)
{
    if (!std::isfinite(v))
        return "0";
    char buf[48]{};
    std::snprintf(buf, sizeof(buf), "%.4g", v);
    // Ensure decimal point is always '.' regardless of C runtime locale.
    for (char& ch : buf) {
        if (ch == ',')
            ch = '.';
    }
    return buf;
}

bool is_json_value_boundary(std::string_view sv, std::size_t pos) noexcept
{
    if (pos >= sv.size())
        return true;
    const char ch = sv[pos];
    return ch == ',' || ch == '}' || ch == ']' ||
           std::isspace(static_cast<unsigned char>(ch)) != 0;
}

// Scans a flat JSON object at top-level depth for `"key": <value>`, never matching
// keys inside string values.
std::optional<std::string_view> find_json_value(std::string_view json, std::string_view key)
{
    int depth = 0;
    std::size_t i = 0u;
    const std::size_t n = json.size();
    while (i < n) {
        const char ch = json[i];
        if (ch == '{' || ch == '[') {
            ++depth;
            ++i;
            continue;
        }
        if (ch == '}' || ch == ']') {
            --depth;
            ++i;
            continue;
        }
        if (ch != '"') {
            ++i;
            continue;
        }

        // Parse string token starting at i.
        const std::size_t str_start = i + 1u;
        ++i;
        bool escaped = false;
        while (i < n) {
            if (escaped) {
                escaped = false;
                ++i;
                continue;
            }
            if (json[i] == '\\') {
                escaped = true;
                ++i;
                continue;
            }
            if (json[i] == '"')
                break;
            ++i;
        }
        if (i >= n)
            break;
        const std::string_view tok = json.substr(str_start, i - str_start);
        ++i; // consume closing '"'

        // Check if this string is an object key (followed by ':').
        std::size_t cur = i;
        while (cur < n && std::isspace(static_cast<unsigned char>(json[cur])) != 0)
            ++cur;
        if (cur < n && json[cur] == ':') {
            ++cur;
            while (cur < n && std::isspace(static_cast<unsigned char>(json[cur])) != 0)
                ++cur;
            if (depth <= 1 && tok == key)
                return json.substr(cur);
            i = cur;
        }
    }
    return std::nullopt;
}

} // namespace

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
    ss.imbue(std::locale::classic());
    ss << "{"
       << "\"natives_live\":" << (stats.natives_live ? "true" : "false") << ","
       << "\"gameplay_ready\":" << (stats.gameplay_ready ? "true" : "false") << ","
       << "\"engine_1021_verified\":" << (stats.engine_1021_verified ? "true" : "false") << ","
       << "\"tx_pipeline_ready\":" << (stats.tx_pipeline_ready ? "true" : "false") << ","
       << "\"commit_hook_active\":" << (stats.commit_hook_active ? "true" : "false") << ","
       << "\"engine_faulted\":" << (stats.engine_faulted ? "true" : "false") << ","
       << "\"fault_summary\":\"" << escape_json(stats.fault_summary) << "\","
       << "\"auto_combine\":" << (cfg.auto_combine ? "true" : "false") << ","
       << "\"remove_empty_bags\":" << (cfg.remove_empty_bags ? "true" : "false") << ","
       << "\"dry_run\":" << (cfg.dry_run ? "true" : "false") << ","
       << "\"notify_hud\":" << (cfg.notify_hud ? "true" : "false") << ","
       << "\"auto_detect_bags\":" << (cfg.auto_detect_bags ? "true" : "false") << ","
       << "\"verbose_log\":" << (cfg.verbose_log ? "true" : "false") << ","
       << "\"merge_across_bag_variants\":" << (cfg.merge_across_bag_variants ? "true" : "false") << ","
       << "\"category_top_up\":" << (cfg.category_top_up ? "true" : "false") << ","
       << "\"settle_delay_ms\":" << cfg.settle_delay_ms << ","
       << "\"max_vehicle_distance_m\":" << format_json_number(cfg.max_vehicle_distance_m) << ","
       << "\"stash_bag_capacity_points\":" << cfg.stash_bag_capacity_points << ","
       << "\"combine_hotkey_vk\":" << cfg.combine_hotkey_vk << ","
       << "\"combine_hotkey_name\":\"" << escape_json(vk_to_key_name(cfg.combine_hotkey_vk)) << "\","
       << "\"inspect_hotkey_vk\":" << cfg.inspect_hotkey_vk << ","
       << "\"inspect_hotkey_name\":\"" << escape_json(vk_to_key_name(cfg.inspect_hotkey_vk)) << "\","
       << "\"gamepad_enabled\":" << (cfg.gamepad_enabled ? "true" : "false") << ","
       << "\"gamepad_connected\":" << (stats.gamepad_connected ? "true" : "false") << ","
       << "\"last_input_gamepad\":" << (stats.last_input_gamepad ? "true" : "false") << ","
       << "\"gamepad_combine_chord\":\"" << escape_json(format_gamepad_chord(cfg.gamepad_combine_mask)) << "\","
       << "\"gamepad_inspect_chord\":\"" << escape_json(format_gamepad_chord(cfg.gamepad_inspect_mask)) << "\","
       << "\"gamepad_combine_short\":\"" << escape_json(format_gamepad_chord_short(cfg.gamepad_combine_mask)) << "\","
       << "\"gamepad_inspect_short\":\"" << escape_json(format_gamepad_chord_short(cfg.gamepad_inspect_mask)) << "\","
       << "\"hud_anchor\":" << static_cast<unsigned>(cfg.hud_anchor) << ","
       << "\"hud_anchor_name\":\"" << hud_anchor_name(cfg.hud_anchor) << "\","
       << "\"hud_inset_x_pct\":" << format_json_number(cfg.hud_inset_x_pct) << ","
       << "\"hud_inset_y_pct\":" << format_json_number(cfg.hud_inset_y_pct) << ","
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
    ss.imbue(std::locale::classic());
    ss << "{"
       << "\"ok\":" << (report.ok ? "true" : "false") << ","
       << "\"dry_run\":" << (report.dry_run ? "true" : "false") << ","
       << "\"automatic\":" << (report.automatic ? "true" : "false") << ","
       << "\"has_carried\":" << (report.has_carried ? "true" : "false") << ","
       << "\"vehicle_inv_id\":" << report.vehicle_inv_id << ","
       << "\"bags_before\":" << report.bags_before << ","
       << "\"bags_after\":" << report.bags_after << ","
       << "\"bags_freed\":" << report.bags_freed << ","
       << "\"removals_unconfirmed\":" << report.removals_unconfirmed << ","
       << "\"transfers_applied\":" << report.transfers_applied << ","
       << "\"transfers_failed\":" << report.transfers_failed << ","
       << "\"carried_units_moved\":" << report.carried_units_moved << ","
       << "\"units_moved\":" << report.units_moved << ","
       << "\"carried_cash_moved\":" << report.carried_cash_moved << ","
       << "\"cash_moved\":" << report.cash_moved << ","
       << "\"summary\":\"" << escape_json(report.summary) << "\""
       << "}";
    return ss.str();
}

std::string build_inspect_json(const VehicleTrunkSnapshot& snap,
                               const MergePlan& preview,
                               const Config& cfg)
{
    int64_t carried_cash = preview.carried_cash_moved;
    if (carried_cash == 0) {
        for (const auto& op : preview.cash_transfers) {
            if (op.src_bag_index < snap.bags.size() && snap.bags[op.src_bag_index].carried)
                carried_cash += op.move_cash;
        }
    }
    char model_hex[24]{};
    std::snprintf(model_hex, sizeof(model_hex), "0x%016llX",
                  static_cast<unsigned long long>(snap.vehicle_model_hash64));

    std::ostringstream ss;
    ss.imbue(std::locale::classic());
    ss << "{"
       << "\"veh_valid\":" << (snap.vehicle_valid ? "true" : "false") << ","
       << "\"veh_model\":\"" << model_hex << "\","
       << "\"distance_m\":" << format_json_number(snap.distance_to_player) << ","
       << "\"boot_angle\":" << format_json_number(snap.boot_door_angle) << ","
       << "\"can_have_inv\":" << (snap.can_have_inventory ? "true" : "false") << ","
       << "\"veh_inv_id\":" << snap.vehicle_inv_id << ","
       << "\"root_containers\":" << snap.root_containers_found << ","
       << "\"attached_objects\":" << snap.attached_objects_found << ","
       << "\"bag_count\":" << preview.bags_before << ","
       << "\"bags_truncated\":" << (snap.bags.size() > 16u ? "true" : "false") << ","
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
        int64_t unidentified_items = 0;
        int64_t unidentified_weight = 0;
        for (const auto& st : b.items) {
            if (st.category_hash == 0u && st.quantity > 0) {
                unidentified_items += st.quantity;
                if (st.unit_weight > 0)
                    unidentified_weight += st.quantity * st.unit_weight;
            }
        }
        ss << "{"
           << "\"idx\":" << b.bag_index << ","
           << "\"carried\":" << (b.carried ? "true" : "false") << ","
           << "\"locked\":" << (b.locked_or_equipped ? "true" : "false") << ","
           << "\"lock_reason\":\"" << escape_json(b.lock_reason) << "\","
           << "\"kind\":\"" << storage_kind_name(b.storage_kind) << "\","
           << "\"inv_id\":" << b.content_inv_id << ","
           << "\"item_hash\":\"" << ih << "\","
           << "\"slot_hash\":\"" << sh << "\","
           << "\"stacks\":" << b.items.size() << ","
           << "\"max_slots\":" << b.max_distinct_slots << ","
           << "\"units\":" << b.total_quantity() << ","
           << "\"weight_pts\":" << b.effective_weighted_units() << ","
           << "\"max_weight_pts\":" << b.max_total_units << ","
           << "\"cash\":" << b.loot_cash << ","
           << "\"fill_pct\":" << fill_pct << ","
           << "\"unidentified_items\":" << unidentified_items << ","
           << "\"unidentified_weight\":" << unidentified_weight;
        if (b.per_category) {
            ss << ",\"categories\":[";
            std::set<uint32_t> seen;
            for (const auto& st : b.items) {
                if (!st.category_hash || !seen.insert(st.category_hash).second)
                    continue;
                if (seen.size() > 1u)
                    ss << ",";
                uint32_t rep_tag = st.size_tag_hash;
                int64_t cat_items = 0;
                uint32_t cat_stacks = 0u;
                for (const auto& s2 : b.items) {
                    if (s2.category_hash != st.category_hash || s2.quantity <= 0)
                        continue;
                    cat_items += s2.quantity;
                    ++cat_stacks;
                    if (s2.size_tag_hash == 0x3F31C960u || s2.size_tag_hash == 0x341B1FCCu)
                        rep_tag = s2.size_tag_hash;
                    else if (rep_tag == 0u && s2.size_tag_hash != 0u)
                        rep_tag = s2.size_tag_hash;
                }
                char category[16]{};
                std::snprintf(category, sizeof(category), "0x%08X", st.category_hash);
                const std::string name = resolve_category_label(st.category_hash, rep_tag, cfg);
                const auto used = b.category_weight(st.category_hash);
                const auto rem_raw = b.remaining_category_weight(st.category_hash);
                const int64_t rem = (rem_raw == INT64_MAX) ? 0 : rem_raw;
                const bool full = b.is_category_full(st.category_hash);
                ss << "{\"hash\":\"" << category << "\","
                   << "\"name\":\"" << escape_json(name) << "\","
                   << "\"used\":" << used << ","
                   << "\"remaining\":" << rem << ","
                   << "\"max\":" << b.max_total_units << ","
                   << "\"items\":" << cat_items << ","
                   << "\"stacks\":" << cat_stacks << ","
                   << "\"size_tag\":" << rep_tag << ","
                   << "\"full\":" << (full ? "true" : "false") << "}";
            }
            ss << "]";
        }
        ss << "}";
    }
    ss << "]}";
    return ss.str();
}

std::optional<bool> json_get_bool(std::string_view json, std::string_view key)
{
    const auto tail = find_json_value(json, key);
    if (!tail.has_value())
        return std::nullopt;
    if (tail->starts_with("true") && is_json_value_boundary(*tail, 4u))
        return true;
    if (tail->starts_with("false") && is_json_value_boundary(*tail, 5u))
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
    errno = 0;
    const long long val = std::strtoll(buf.c_str(), &end, 10);
    if (errno == ERANGE || end == buf.c_str())
        return std::nullopt;
    const std::size_t consumed = static_cast<std::size_t>(end - buf.c_str());
    if (!is_json_value_boundary(*tail, consumed))
        return std::nullopt;
    return static_cast<int64_t>(val);
}

std::optional<double> json_get_float(std::string_view json, std::string_view key)
{
    const auto tail = find_json_value(json, key);
    if (!tail.has_value() || tail->empty())
        return std::nullopt;
    std::string buf(tail->substr(0u, std::min<std::size_t>(tail->size(), 48u)));
    char* end = nullptr;
    errno = 0;
    const double val = std::strtod(buf.c_str(), &end);
    if (errno == ERANGE || end == buf.c_str() || !std::isfinite(val))
        return std::nullopt;
    const std::size_t consumed = static_cast<std::size_t>(end - buf.c_str());
    if (!is_json_value_boundary(*tail, consumed))
        return std::nullopt;
    return val;
}

std::optional<std::string> json_get_string(std::string_view json, std::string_view key)
{
    const auto tail = find_json_value(json, key);
    if (!tail.has_value() || tail->empty() || (*tail)[0] != '"')
        return std::nullopt;
    std::string out;
    bool escaped = false;
    for (std::size_t i = 1u; i < tail->size(); ++i) {
        const char ch = (*tail)[i];
        if (escaped) {
            switch (ch) {
            case '"':  out.push_back('"'); break;
            case '\\': out.push_back('\\'); break;
            case '/':  out.push_back('/'); break;
            case 'n':  out.push_back('\n'); break;
            case 'r':  out.push_back('\r'); break;
            case 't':  out.push_back('\t'); break;
            default:   out.push_back(ch); break;
            }
            escaped = false;
            continue;
        }
        if (ch == '\\') {
            escaped = true;
            continue;
        }
        if (ch == '"')
            return out;
        out.push_back(ch);
    }
    return std::nullopt;
}

} // namespace trunk_combiner::ipc

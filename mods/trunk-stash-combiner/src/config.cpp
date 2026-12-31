#include "trunk_combiner/config.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace trunk_combiner {
namespace {

std::string trim(std::string_view sv)
{
    std::size_t start = 0u;
    while (start < sv.size() && std::isspace(static_cast<unsigned char>(sv[start])) != 0)
        ++start;
    std::size_t end = sv.size();
    while (end > start && std::isspace(static_cast<unsigned char>(sv[end - 1u])) != 0)
        --end;
    return std::string(sv.substr(start, end - start));
}

std::string to_lower_ascii(std::string_view sv)
{
    std::string out(sv);
    for (char& ch : out) {
        if (ch >= 'A' && ch <= 'Z')
            ch = static_cast<char>(ch - 'A' + 'a');
    }
    return out;
}

bool parse_bool(std::string_view value, bool fallback) noexcept
{
    const std::string low = to_lower_ascii(trim(value));
    if (low == "1" || low == "true" || low == "yes" || low == "on")
        return true;
    if (low == "0" || low == "false" || low == "no" || low == "off")
        return false;
    return fallback;
}

bool parse_u64_token(const std::string& token, uint64_t& out) noexcept
{
    const std::string t = trim(token);
    if (t.empty())
        return false;
    char* end = nullptr;
    const int base = (t.size() > 2u && t[0] == '0' && (t[1] == 'x' || t[1] == 'X')) ? 16 : 10;
    const unsigned long long parsed = std::strtoull(t.c_str(), &end, base);
    if (end == t.c_str() || (end != nullptr && *end != '\0'))
        return false;
    out = static_cast<uint64_t>(parsed);
    return true;
}

std::vector<uint32_t> parse_u32_list(std::string_view raw)
{
    std::vector<uint32_t> out;
    std::size_t pos = 0u;
    while (pos < raw.size()) {
        const std::size_t comma = raw.find(',', pos);
        const std::string_view part =
            (comma == std::string_view::npos) ? raw.substr(pos) : raw.substr(pos, comma - pos);
        uint64_t val = 0u;
        if (parse_u64_token(std::string(part), val) && val != 0u && val <= 0xFFFFFFFFull) {
            const auto h = static_cast<uint32_t>(val);
            if (std::find(out.begin(), out.end(), h) == out.end())
                out.push_back(h);
        }
        if (comma == std::string_view::npos)
            break;
        pos = comma + 1u;
    }
    return out;
}

std::vector<uint64_t> parse_u64_list(std::string_view raw)
{
    std::vector<uint64_t> out;
    std::size_t pos = 0u;
    while (pos < raw.size()) {
        const std::size_t comma = raw.find(',', pos);
        const std::string_view part =
            (comma == std::string_view::npos) ? raw.substr(pos) : raw.substr(pos, comma - pos);
        uint64_t val = 0u;
        if (parse_u64_token(std::string(part), val) && val != 0u) {
            if (std::find(out.begin(), out.end(), val) == out.end())
                out.push_back(val);
        }
        if (comma == std::string_view::npos)
            break;
        pos = comma + 1u;
    }
    return out;
}

std::string format_u32_list(const std::vector<uint32_t>& items)
{
    std::string out;
    for (std::size_t i = 0u; i < items.size(); ++i) {
        if (i > 0u)
            out += ", ";
        char buf[16]{};
        std::snprintf(buf, sizeof(buf), "0x%08X", items[i]);
        out += buf;
    }
    return out;
}

std::string format_u64_list(const std::vector<uint64_t>& items)
{
    std::string out;
    for (std::size_t i = 0u; i < items.size(); ++i) {
        if (i > 0u)
            out += ", ";
        char buf[24]{};
        std::snprintf(buf, sizeof(buf), "0x%016llX", static_cast<unsigned long long>(items[i]));
        out += buf;
    }
    return out;
}

} // namespace

void parse_config_ini(std::string_view text, Config& out)
{
    std::size_t pos = 0u;
    while (pos < text.size()) {
        std::size_t nl = text.find('\n', pos);
        if (nl == std::string_view::npos)
            nl = text.size();
        std::string line = trim(text.substr(pos, nl - pos));
        pos = (nl < text.size()) ? (nl + 1u) : text.size();

        if (line.empty() || line[0] == '#' || line[0] == ';' || line[0] == '[')
            continue;

        // Strip inline comments starting with # or ;
        const std::size_t comment = line.find_first_of("#;");
        if (comment != std::string::npos)
            line = trim(std::string_view(line).substr(0u, comment));

        const std::size_t eq = line.find('=');
        if (eq == std::string::npos)
            continue;

        const std::string key = to_lower_ascii(trim(std::string_view(line).substr(0u, eq)));
        const std::string val = trim(std::string_view(line).substr(eq + 1u));

        if (key == "auto_combine") {
            out.auto_combine = parse_bool(val, out.auto_combine);
        } else if (key == "remove_empty_bags") {
            out.remove_empty_bags = parse_bool(val, out.remove_empty_bags);
        } else if (key == "dry_run") {
            out.dry_run = parse_bool(val, out.dry_run);
        } else if (key == "notify_hud") {
            out.notify_hud = parse_bool(val, out.notify_hud);
        } else if (key == "auto_detect_bags") {
            out.auto_detect_bags = parse_bool(val, out.auto_detect_bags);
        } else if (key == "merge_across_bag_variants") {
            out.merge_across_bag_variants = parse_bool(val, out.merge_across_bag_variants);
        } else if (key == "category_top_up") {
            out.category_top_up = parse_bool(val, out.category_top_up);
        } else if (key == "enable_commit_hook") {
            out.enable_commit_hook = parse_bool(val, out.enable_commit_hook);
        } else if (key == "verbose_log") {
            out.verbose_log = parse_bool(val, out.verbose_log);
        } else if (key == "settle_delay_ms") {
            uint64_t n = 0u;
            if (parse_u64_token(val, n))
                out.settle_delay_ms = static_cast<uint32_t>(std::clamp<uint64_t>(n, 150u, 5000u));
        } else if (key == "poll_interval_ms") {
            uint64_t n = 0u;
            if (parse_u64_token(val, n))
                out.poll_interval_ms = static_cast<uint32_t>(std::clamp<uint64_t>(n, 100u, 5000u));
        } else if (key == "combine_cooldown_ms") {
            uint64_t n = 0u;
            if (parse_u64_token(val, n))
                out.combine_cooldown_ms = static_cast<uint32_t>(std::clamp<uint64_t>(n, 250u, 10000u));
        } else if (key == "max_vehicle_distance_m") {
            char* end = nullptr;
            const float f = std::strtof(val.c_str(), &end);
            if (end != val.c_str() && f >= 2.0f && f <= 25.0f)
                out.max_vehicle_distance_m = f;
        } else if (key == "stash_bag_capacity_points") {
            uint64_t n = 0u;
            if (parse_u64_token(val, n)) {
                out.stash_bag_capacity_points =
                    static_cast<int64_t>(std::clamp<uint64_t>(n, 10000u, 10000000u));
            }
        } else if (key == "vanilla_loot_cash_bag_max") {
            uint64_t n = 0u;
            if (parse_u64_token(val, n)) {
                // Keep safely below the community-reported ~$300k fence instability threshold.
                out.vanilla_loot_cash_bag_max =
                    static_cast<int64_t>(std::clamp<uint64_t>(n, 1000u, 280000u));
            }
        } else if (key == "combine_hotkey_vk") {
            uint64_t n = 0u;
            if (parse_u64_token(val, n) && n <= 255u)
                out.combine_hotkey_vk = static_cast<uint32_t>(n);
        } else if (key == "inspect_hotkey_vk") {
            uint64_t n = 0u;
            if (parse_u64_token(val, n) && n <= 255u)
                out.inspect_hotkey_vk = static_cast<uint32_t>(n);
        } else if (key == "bag_item_hashes") {
            out.bag_item_hashes = parse_u32_list(val);
        } else if (key == "bag_slot_hashes") {
            out.bag_slot_hashes = parse_u32_list(val);
        } else if (key == "bag_model_hashes") {
            out.bag_model_hashes = parse_u64_list(val);
        } else if (key == "excluded_item_hashes") {
            out.excluded_item_hashes = parse_u32_list(val);
        } else if (key == "excluded_slot_hashes") {
            out.excluded_slot_hashes = parse_u32_list(val);
        }
    }
}

std::string serialize_config_ini(const Config& cfg)
{
    std::ostringstream ss;
    ss << "# Trunk Stash Combiner for GTA VI (1.0.2.1 / VISE)\n"
       << "# With category_top_up enabled, the point limit applies separately to each loot category.\n\n"
       << "[general]\n"
       << "auto_combine = " << (cfg.auto_combine ? "true" : "false") << "\n"
       << "remove_empty_bags = " << (cfg.remove_empty_bags ? "true" : "false") << "\n"
       << "dry_run = " << (cfg.dry_run ? "true" : "false") << "\n"
       << "notify_hud = " << (cfg.notify_hud ? "true" : "false") << "\n"
       << "auto_detect_bags = " << (cfg.auto_detect_bags ? "true" : "false") << "\n"
       << "merge_across_bag_variants = " << (cfg.merge_across_bag_variants ? "true" : "false") << "\n"
       << "category_top_up = " << (cfg.category_top_up ? "true" : "false") << "\n"
       << "enable_commit_hook = " << (cfg.enable_commit_hook ? "true" : "false") << "\n"
       << "verbose_log = " << (cfg.verbose_log ? "true" : "false") << "\n\n"
       << "[timing]\n"
       << "settle_delay_ms = " << cfg.settle_delay_ms << "\n"
       << "poll_interval_ms = " << cfg.poll_interval_ms << "\n"
       << "combine_cooldown_ms = " << cfg.combine_cooldown_ms << "\n"
       << "max_vehicle_distance_m = " << cfg.max_vehicle_distance_m << "\n\n"
       << "[caps]\n"
       << "# Exact GTA VI 1.0.2.1 vanilla stash bag capacity in weight points (prog_08D17348 = 100000;\n"
       << "# snaps to 100% full at 98800 when kept at vanilla 100000).\n"
       << "stash_bag_capacity_points = " << cfg.stash_bag_capacity_points << "\n"
       << "# Vanilla fallback max cash per bag for GlobalECS_G22 loot-cash objects (capped <= 280000).\n"
       << "vanilla_loot_cash_bag_max = " << cfg.vanilla_loot_cash_bag_max << "\n\n"
       << "[hotkeys]\n"
       << "# Win32 VK codes (0x77 = F8 combine now, 0x78 = F9 inspect trunk, 0 = disabled).\n";
    char hk1[16]{};
    char hk2[16]{};
    std::snprintf(hk1, sizeof(hk1), "0x%02X", cfg.combine_hotkey_vk);
    std::snprintf(hk2, sizeof(hk2), "0x%02X", cfg.inspect_hotkey_vk);
    ss << "combine_hotkey_vk = " << hk1 << "\n"
       << "inspect_hotkey_vk = " << hk2 << "\n\n"
       << "[hashes]\n"
       << "# Optional comma-separated 32-bit JOAAT / 64-bit MM3-64 overrides discovered via F9 Inspect.\n"
       << "bag_item_hashes = " << format_u32_list(cfg.bag_item_hashes) << "\n"
       << "bag_slot_hashes = " << format_u32_list(cfg.bag_slot_hashes) << "\n"
       << "bag_model_hashes = " << format_u64_list(cfg.bag_model_hashes) << "\n"
       << "excluded_item_hashes = " << format_u32_list(cfg.excluded_item_hashes) << "\n"
       << "excluded_slot_hashes = " << format_u32_list(cfg.excluded_slot_hashes) << "\n";
    return ss.str();
}

bool load_config_file(const std::string& path, Config& out)
{
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open())
        return false;
    std::ostringstream buffer;
    buffer << in.rdbuf();
    parse_config_ini(buffer.str(), out);
    return true;
}

bool save_config_file(const std::string& path, const Config& cfg)
{
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
        return false;
    const std::string text = serialize_config_ini(cfg);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    return out.good();
}

} // namespace trunk_combiner

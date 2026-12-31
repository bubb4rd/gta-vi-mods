#include "trunk_combiner/config.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <locale>
#include <sstream>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#endif

namespace trunk_combiner {
namespace {

struct KeyNameEntry {
    uint32_t vk;
    const char* name;
};

constexpr KeyNameEntry kNamedKeys[] = {
    {0x00u, "None"},
    {0x2Du, "Insert"},
    {0x2Eu, "Delete"},
    {0x24u, "Home"},
    {0x23u, "End"},
    {0x21u, "PageUp"},
    {0x22u, "PageDown"},
    {0x70u, "F1"},  {0x71u, "F2"},  {0x72u, "F3"},  {0x73u, "F4"},
    {0x74u, "F5"},  {0x75u, "F6"},  {0x76u, "F7"},  {0x77u, "F8"},
    {0x78u, "F9"},  {0x79u, "F10"}, {0x7Au, "F11"}, {0x7Bu, "F12"},
    {0x60u, "Num0"}, {0x61u, "Num1"}, {0x62u, "Num2"}, {0x63u, "Num3"},
    {0x64u, "Num4"}, {0x65u, "Num5"}, {0x66u, "Num6"}, {0x67u, "Num7"},
    {0x68u, "Num8"}, {0x69u, "Num9"},
    {0xBAu, "Semicolon"}, {0xBBu, "Equal"}, {0xBCu, "Comma"},
    {0xBDu, "Minus"}, {0xBEu, "Period"}, {0xBFu, "Slash"},
    {0xDBu, "LeftBracket"}, {0xDDu, "RightBracket"},
};

struct GamepadButtonEntry {
    uint16_t mask;
    const char* canonical;
    const char* short_name;
};

constexpr GamepadButtonEntry kGamepadButtons[] = {
    {kGamepadLB,        "LB",         "LB"},
    {kGamepadRB,        "RB",         "RB"},
    {kGamepadL3,        "L3",         "L3"},
    {kGamepadR3,        "R3",         "R3"},
    {kGamepadDpadUp,    "DPAD_UP",    "UP"},
    {kGamepadDpadDown,  "DPAD_DOWN",  "DN"},
    {kGamepadDpadLeft,  "DPAD_LEFT",  "LT"},
    {kGamepadDpadRight, "DPAD_RIGHT", "RT"},
    {kGamepadA,         "A",          "A"},
    {kGamepadB,         "B",          "B"},
    {kGamepadX,         "X",          "X"},
    {kGamepadY,         "Y",          "Y"},
    {kGamepadStart,     "START",      "ST"},
    {kGamepadBack,      "BACK",       "BK"},
};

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

std::string to_upper_ascii(std::string_view sv)
{
    std::string out(sv);
    for (char& ch : out) {
        if (ch >= 'a' && ch <= 'z')
            ch = static_cast<char>(ch - 'a' + 'A');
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
    if (t.empty() || t[0] == '-' || t[0] == '+')
        return false;
    char* end = nullptr;
    errno = 0;
    const int base = (t.size() > 2u && t[0] == '0' && (t[1] == 'x' || t[1] == 'X')) ? 16 : 10;
    const unsigned long long parsed = std::strtoull(t.c_str(), &end, base);
    if (errno == ERANGE || end == t.c_str() || (end != nullptr && *end != '\0'))
        return false;
    out = static_cast<uint64_t>(parsed);
    return true;
}

bool parse_float_token(const std::string& token, float& out) noexcept
{
    const std::string t = trim(token);
    if (t.empty())
        return false;
    char* end = nullptr;
    errno = 0;
    const float parsed = std::strtof(t.c_str(), &end);
    if (errno == ERANGE || end == t.c_str() || (end != nullptr && *end != '\0') || !std::isfinite(parsed))
        return false;
    out = parsed;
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

uint16_t parse_single_gamepad_button(std::string_view raw) noexcept
{
    const std::string up = to_upper_ascii(trim(raw));
    if (up.empty())
        return 0u;
    for (const auto& b : kGamepadButtons) {
        if (up == b.canonical || up == b.short_name)
            return b.mask;
    }
    if (up == "L1" || up == "LEFT_SHOULDER") return kGamepadLB;
    if (up == "R1" || up == "RIGHT_SHOULDER") return kGamepadRB;
    if (up == "LS" || up == "LEFT_THUMB") return kGamepadL3;
    if (up == "RS" || up == "RIGHT_THUMB") return kGamepadR3;
    if (up == "UP" || up == "D_UP" || up == "DPADUP") return kGamepadDpadUp;
    if (up == "DOWN" || up == "D_DOWN" || up == "DPADDOWN") return kGamepadDpadDown;
    if (up == "LEFT" || up == "D_LEFT" || up == "DPADLEFT") return kGamepadDpadLeft;
    if (up == "RIGHT" || up == "D_RIGHT" || up == "DPADRIGHT") return kGamepadDpadRight;
    if (up == "CROSS") return kGamepadA;
    if (up == "CIRCLE") return kGamepadB;
    if (up == "SQUARE") return kGamepadX;
    if (up == "TRIANGLE") return kGamepadY;
    if (up == "VIEW" || up == "SELECT" || up == "SHARE") return kGamepadBack;
    if (up == "MENU" || up == "OPTIONS") return kGamepadStart;
    return 0u;
}

std::string sanitize_label(std::string_view raw)
{
    std::string out = trim(raw);
    for (char& ch : out) {
        const auto u = static_cast<unsigned char>(ch);
        if (u < 0x20u || u == 0x7Fu)
            ch = ' ';
    }
    if (out.size() > 48u)
        out.resize(48u);
    return trim(out);
}

} // namespace

GamepadAction GamepadChordDetector::update(uint16_t buttons,
                                           uint16_t combine_mask,
                                           uint16_t inspect_mask) noexcept
{
    const uint16_t prev = prev_buttons_;
    prev_buttons_ = buttons;

    const auto just_completed = [&](uint16_t mask) noexcept -> bool {
        if (mask == 0u)
            return false;
        const bool now_held = (buttons & mask) == mask;
        const bool prev_held = (prev & mask) == mask;
        return now_held && !prev_held;
    };

    const bool combine_hit = just_completed(combine_mask);
    const bool inspect_hit = just_completed(inspect_mask);
    if (combine_hit && inspect_hit) {
        // Prefer the more specific chord if one is a subset of the other.
        if ((combine_mask & inspect_mask) == inspect_mask && combine_mask != inspect_mask)
            return GamepadAction::Combine;
        if ((combine_mask & inspect_mask) == combine_mask && combine_mask != inspect_mask)
            return GamepadAction::Inspect;
        return GamepadAction::Combine;
    }
    if (combine_hit)
        return GamepadAction::Combine;
    if (inspect_hit)
        return GamepadAction::Inspect;
    return GamepadAction::None;
}

std::string vk_to_key_name(uint32_t vk)
{
    for (const auto& entry : kNamedKeys) {
        if (entry.vk == vk)
            return entry.name;
    }
    if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z'))
        return std::string(1u, static_cast<char>(vk));
    char buf[16]{};
    std::snprintf(buf, sizeof(buf), "0x%02X", vk & 0xFFu);
    return buf;
}

bool key_name_to_vk(std::string_view name, uint32_t& out_vk) noexcept
{
    const std::string t = trim(name);
    if (t.empty())
        return false;
    const std::string low = to_lower_ascii(t);
    if (low == "none" || low == "disabled" || low == "off") {
        out_vk = 0u;
        return true;
    }
    for (const auto& entry : kNamedKeys) {
        if (to_lower_ascii(entry.name) == low) {
            out_vk = entry.vk;
            return true;
        }
    }
    if (t.size() == 1u) {
        const unsigned char c = static_cast<unsigned char>(std::toupper(static_cast<unsigned char>(t[0])));
        if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z')) {
            out_vk = static_cast<uint32_t>(c);
            return true;
        }
    }
    uint64_t num = 0u;
    if (parse_u64_token(t, num) && num <= 255u) {
        out_vk = static_cast<uint32_t>(num);
        return true;
    }
    return false;
}

std::string format_gamepad_chord(uint16_t mask)
{
    if (mask == 0u)
        return "None";
    std::string out;
    for (const auto& b : kGamepadButtons) {
        if ((mask & b.mask) != 0u) {
            if (!out.empty())
                out += "+";
            out += b.canonical;
        }
    }
    return out.empty() ? "None" : out;
}

std::string format_gamepad_chord_short(uint16_t mask)
{
    if (mask == 0u)
        return "OFF";
    std::string out;
    for (const auto& b : kGamepadButtons) {
        if ((mask & b.mask) != 0u) {
            if (!out.empty())
                out += "+";
            out += b.short_name;
        }
    }
    return out.empty() ? "OFF" : out;
}

bool parse_gamepad_chord(std::string_view text, uint16_t& out_mask) noexcept
{
    const std::string t = trim(text);
    if (t.empty())
        return false;
    const std::string low = to_lower_ascii(t);
    if (low == "none" || low == "off" || low == "disabled" || low == "0") {
        out_mask = 0u;
        return true;
    }
    uint64_t numeric = 0u;
    if (t.size() > 2u && t[0] == '0' && (t[1] == 'x' || t[1] == 'X') &&
        parse_u64_token(t, numeric) && numeric <= 0xFFFFull) {
        out_mask = static_cast<uint16_t>(numeric);
        return true;
    }

    uint16_t combined = 0u;
    std::size_t pos = 0u;
    while (pos < t.size()) {
        const std::size_t plus = t.find('+', pos);
        const std::string_view part =
            (plus == std::string::npos) ? std::string_view(t).substr(pos)
                                        : std::string_view(t).substr(pos, plus - pos);
        const uint16_t bit = parse_single_gamepad_button(part);
        if (bit == 0u)
            return false;
        combined = static_cast<uint16_t>(combined | bit);
        if (plus == std::string::npos)
            break;
        pos = plus + 1u;
    }
    if (combined == 0u)
        return false;
    out_mask = combined;
    return true;
}

const char* hud_anchor_name(uint8_t anchor) noexcept
{
    switch (static_cast<HudAnchor>(anchor)) {
    case HudAnchor::RightMid:    return "right_mid";
    case HudAnchor::TopRight:    return "top_right";
    case HudAnchor::BottomRight: return "bottom_right";
    case HudAnchor::TopLeft:     return "top_left";
    case HudAnchor::BottomLeft:  return "bottom_left";
    default:                     return "right_mid";
    }
}

bool parse_hud_anchor(std::string_view text, uint8_t& out_anchor) noexcept
{
    const std::string low = to_lower_ascii(trim(text));
    if (low == "right_mid" || low == "right-mid" || low == "default" || low == "0") {
        out_anchor = static_cast<uint8_t>(HudAnchor::RightMid);
        return true;
    }
    if (low == "top_right" || low == "top-right" || low == "1") {
        out_anchor = static_cast<uint8_t>(HudAnchor::TopRight);
        return true;
    }
    if (low == "bottom_right" || low == "bottom-right" || low == "2") {
        out_anchor = static_cast<uint8_t>(HudAnchor::BottomRight);
        return true;
    }
    if (low == "top_left" || low == "top-left" || low == "3") {
        out_anchor = static_cast<uint8_t>(HudAnchor::TopLeft);
        return true;
    }
    if (low == "bottom_left" || low == "bottom-left" || low == "4") {
        out_anchor = static_cast<uint8_t>(HudAnchor::BottomLeft);
        return true;
    }
    return false;
}

std::string resolve_category_label(uint32_t category_hash,
                                   uint32_t size_tag_hash,
                                   const Config& cfg)
{
    if (category_hash == 0u)
        return "Unidentified";
    if (const auto it = cfg.category_labels.find(category_hash);
        it != cfg.category_labels.end() && !it->second.empty()) {
        return it->second;
    }
    if (category_hash == 0xCF6CFB06u)
        return "Jewelry";
    if (category_hash == 0xF7F74450u)
        return "Narcotics";
    if (size_tag_hash == 0x3F31C960u || size_tag_hash == 0x341B1FCCu)
        return "Bills";
    char buf[16]{};
    std::snprintf(buf, sizeof(buf), "0x%08X", category_hash);
    return buf;
}

void parse_config_ini(std::string_view text, Config& out)
{
    std::string current_section;
    std::size_t pos = 0u;
    while (pos < text.size()) {
        std::size_t nl = text.find('\n', pos);
        if (nl == std::string_view::npos)
            nl = text.size();
        std::string line = trim(text.substr(pos, nl - pos));
        pos = (nl < text.size()) ? (nl + 1u) : text.size();

        if (line.empty() || line[0] == '#' || line[0] == ';')
            continue;

        if (line[0] == '[') {
            const std::size_t close = line.find(']');
            if (close != std::string::npos)
                current_section = to_lower_ascii(trim(std::string_view(line).substr(1u, close - 1u)));
            continue;
        }

        // Strip inline comments starting with # or ;
        const std::size_t comment = line.find_first_of("#;");
        if (comment != std::string::npos)
            line = trim(std::string_view(line).substr(0u, comment));

        const std::size_t eq = line.find('=');
        if (eq == std::string::npos)
            continue;

        const std::string raw_key = trim(std::string_view(line).substr(0u, eq));
        const std::string key = to_lower_ascii(raw_key);
        const std::string val = trim(std::string_view(line).substr(eq + 1u));

        if (current_section == "categories") {
            uint64_t hash = 0u;
            const std::string label = sanitize_label(val);
            if (parse_u64_token(raw_key, hash) && hash != 0u && hash <= 0xFFFFFFFFull && !label.empty())
                out.category_labels[static_cast<uint32_t>(hash)] = label;
            continue;
        }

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
            float f = 0.0f;
            if (parse_float_token(val, f))
                out.max_vehicle_distance_m = std::clamp(f, 2.0f, 25.0f);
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
        } else if (key == "combine_hotkey_vk" || key == "combine_hotkey") {
            uint32_t vk = 0u;
            if (key_name_to_vk(val, vk))
                out.combine_hotkey_vk = vk;
        } else if (key == "inspect_hotkey_vk" || key == "inspect_hotkey") {
            uint32_t vk = 0u;
            if (key_name_to_vk(val, vk))
                out.inspect_hotkey_vk = vk;
        } else if (key == "gamepad_enabled") {
            out.gamepad_enabled = parse_bool(val, out.gamepad_enabled);
        } else if (key == "gamepad_combine_buttons") {
            uint16_t mask = 0u;
            if (parse_gamepad_chord(val, mask))
                out.gamepad_combine_mask = mask;
        } else if (key == "gamepad_inspect_buttons") {
            uint16_t mask = 0u;
            if (parse_gamepad_chord(val, mask))
                out.gamepad_inspect_mask = mask;
        } else if (key == "hud_anchor") {
            uint8_t anchor = 0u;
            if (parse_hud_anchor(val, anchor))
                out.hud_anchor = anchor;
        } else if (key == "hud_inset_x_pct") {
            float f = 0.0f;
            if (parse_float_token(val, f))
                out.hud_inset_x_pct = std::clamp(f, 0.0f, 30.0f);
        } else if (key == "hud_inset_y_pct") {
            float f = 0.0f;
            if (parse_float_token(val, f))
                out.hud_inset_y_pct = std::clamp(f, 0.0f, 25.0f);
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
    ss.imbue(std::locale::classic());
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
       << "# Key names (F1..F12, Insert, Home, End, A..Z, None) or Win32 VK hex codes (0x77 = F8, 0x78 = F9).\n"
       << "# Shared between the C++ plugin and the Luau UI.\n";
    char hk1[16]{};
    char hk2[16]{};
    std::snprintf(hk1, sizeof(hk1), "0x%02X", cfg.combine_hotkey_vk);
    std::snprintf(hk2, sizeof(hk2), "0x%02X", cfg.inspect_hotkey_vk);
    ss << "combine_hotkey_vk = " << hk1 << " # " << vk_to_key_name(cfg.combine_hotkey_vk) << "\n"
       << "inspect_hotkey_vk = " << hk2 << " # " << vk_to_key_name(cfg.inspect_hotkey_vk) << "\n\n"
       << "[gamepad]\n"
       << "# Optional XInput controller chords (e.g. LB+DPAD_DOWN, LB+DPAD_UP, LB+RB, L3+R3, None).\n"
       << "gamepad_enabled = " << (cfg.gamepad_enabled ? "true" : "false") << "\n"
       << "gamepad_combine_buttons = " << format_gamepad_chord(cfg.gamepad_combine_mask) << "\n"
       << "gamepad_inspect_buttons = " << format_gamepad_chord(cfg.gamepad_inspect_mask) << "\n\n"
       << "[hud]\n"
       << "# Toast dock anchor: right_mid, top_right, bottom_right, top_left, bottom_left.\n"
       << "# Horizontal inset (0..30%) helps center the HUD on 21:9 (~12.5%) and 32:9 (~25%) displays.\n"
       << "hud_anchor = " << hud_anchor_name(cfg.hud_anchor) << "\n"
       << "hud_inset_x_pct = " << cfg.hud_inset_x_pct << "\n"
       << "hud_inset_y_pct = " << cfg.hud_inset_y_pct << "\n\n"
       << "[hashes]\n"
       << "# Optional comma-separated 32-bit JOAAT / 64-bit MM3-64 overrides discovered via F9 Inspect.\n"
       << "bag_item_hashes = " << format_u32_list(cfg.bag_item_hashes) << "\n"
       << "bag_slot_hashes = " << format_u32_list(cfg.bag_slot_hashes) << "\n"
       << "bag_model_hashes = " << format_u64_list(cfg.bag_model_hashes) << "\n"
       << "excluded_item_hashes = " << format_u32_list(cfg.excluded_item_hashes) << "\n"
       << "excluded_slot_hashes = " << format_u32_list(cfg.excluded_slot_hashes) << "\n\n"
       << "[categories]\n"
       << "# Optional custom display names for loot category hashes discovered via Inspect (0xHASH = Label).\n";
    for (const auto& [hash, label] : cfg.category_labels) {
        if (hash == 0u || label.empty())
            continue;
        char hbuf[16]{};
        std::snprintf(hbuf, sizeof(hbuf), "0x%08X", hash);
        ss << hbuf << " = " << label << "\n";
    }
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
    const std::string text = serialize_config_ini(cfg);
    const std::string tmp_path = path + ".tmp";
    {
        std::ofstream out(tmp_path, std::ios::binary | std::ios::trunc);
        if (!out.is_open())
            return false;
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.flush();
        if (!out.good()) {
            std::error_code ec;
            std::filesystem::remove(tmp_path, ec);
            return false;
        }
    }

#if defined(_WIN32)
    if (MoveFileExA(tmp_path.c_str(), path.c_str(),
                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0) {
        return true;
    }
#endif
    std::error_code ec;
    std::filesystem::rename(tmp_path, path, ec);
    if (!ec)
        return true;

    // Fallback: direct overwrite if cross-volume or lock prevented atomic replace.
    std::filesystem::remove(tmp_path, ec);
    std::ofstream direct(path, std::ios::binary | std::ios::trunc);
    if (!direct.is_open())
        return false;
    direct.write(text.data(), static_cast<std::streamsize>(text.size()));
    return direct.good();
}

} // namespace trunk_combiner

#include "phone_dnd/config.hpp"
#include "phone_dnd/api.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace phone_dnd {
namespace {

std::string to_lower_ascii(std::string_view sv)
{
    std::string out;
    out.reserve(sv.size());
    for (char c : sv)
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

std::string trim_ascii(std::string_view sv)
{
    std::size_t start = 0;
    while (start < sv.size() && std::isspace(static_cast<unsigned char>(sv[start])))
        ++start;
    std::size_t end = sv.size();
    while (end > start && std::isspace(static_cast<unsigned char>(sv[end - 1])))
        --end;
    return std::string(sv.substr(start, end - start));
}

bool find_json_value_start(const std::string& json, std::string_view key, std::size_t& out_pos)
{
    std::string needle;
    needle.reserve(key.size() + 2);
    needle.push_back('"');
    needle.append(key);
    needle.push_back('"');

    std::size_t search_from = 0;
    while (search_from < json.size()) {
        const std::size_t pos = json.find(needle, search_from);
        if (pos == std::string::npos)
            return false;
        std::size_t i = pos + needle.size();
        while (i < json.size() && std::isspace(static_cast<unsigned char>(json[i])))
            ++i;
        if (i < json.size() && json[i] == ':') {
            ++i;
            while (i < json.size() && std::isspace(static_cast<unsigned char>(json[i])))
                ++i;
            out_pos = i;
            return true;
        }
        search_from = pos + needle.size();
    }
    return false;
}

std::string parse_string_field(const std::string& json, std::string_view key,
                               std::string_view fallback)
{
    std::size_t pos = 0;
    if (!find_json_value_start(json, key, pos))
        return std::string(fallback);
    if (pos >= json.size() || json[pos] != '"')
        return std::string(fallback);
    ++pos;
    std::string out;
    while (pos < json.size() && json[pos] != '"') {
        if (json[pos] == '\\' && pos + 1 < json.size()) {
            ++pos;
            out.push_back(json[pos++]);
        } else {
            out.push_back(json[pos++]);
        }
    }
    return out;
}

bool parse_u32_token(std::string_view token, uint32_t& out) noexcept
{
    const std::string s = trim_ascii(token);
    if (s.empty())
        return false;
    std::string_view sv = s;
    if (sv.size() >= 2 && sv.front() == '"' && sv.back() == '"')
        sv = sv.substr(1, sv.size() - 2);
    int base = 10;
    if (sv.size() >= 2 && sv[0] == '0' && (sv[1] == 'x' || sv[1] == 'X')) {
        base = 16;
        sv.remove_prefix(2);
    }
    uint32_t val = 0;
    const auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), val, base);
    if (ec != std::errc{} || ptr != sv.data() + sv.size())
        return false;
    out = val;
    return true;
}

bool parse_i32_token(std::string_view token, int32_t& out) noexcept
{
    const std::string s = trim_ascii(token);
    if (s.empty())
        return false;
    int32_t val = 0;
    const auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), val, 10);
    if (ec != std::errc{} || ptr != s.data() + s.size())
        return false;
    out = val;
    return true;
}

std::vector<int32_t> parse_i32_array_field(const std::string& json, std::string_view key)
{
    std::vector<int32_t> result;
    std::size_t pos = 0;
    if (!find_json_value_start(json, key, pos) || pos >= json.size() || json[pos] != '[')
        return result;
    const std::size_t close = json.find(']', pos + 1);
    if (close == std::string::npos)
        return result;

    std::size_t cur = pos + 1;
    while (cur < close) {
        const std::size_t comma = json.find(',', cur);
        const std::size_t end = (comma == std::string::npos || comma > close) ? close : comma;
        int32_t val = 0;
        if (parse_i32_token(std::string_view(json).substr(cur, end - cur), val)) {
            if (val >= 0 && val <= 124 &&
                std::find(result.begin(), result.end(), val) == result.end()) {
                result.push_back(val);
            }
        }
        if (end >= close)
            break;
        cur = end + 1;
    }
    return result;
}

std::vector<uint32_t> parse_u32_array_field(const std::string& json, std::string_view key)
{
    std::vector<uint32_t> result;
    std::size_t pos = 0;
    if (!find_json_value_start(json, key, pos) || pos >= json.size() || json[pos] != '[')
        return result;
    const std::size_t close = json.find(']', pos + 1);
    if (close == std::string::npos)
        return result;

    std::size_t cur = pos + 1;
    while (cur < close) {
        const std::size_t comma = json.find(',', cur);
        const std::size_t end = (comma == std::string::npos || comma > close) ? close : comma;
        uint32_t val = 0;
        if (parse_u32_token(std::string_view(json).substr(cur, end - cur), val)) {
            if (val != 0u && std::find(result.begin(), result.end(), val) == result.end())
                result.push_back(val);
        }
        if (end >= close)
            break;
        cur = end + 1;
    }
    return result;
}

std::string escape_json_string(std::string_view sv)
{
    std::string out;
    out.reserve(sv.size());
    for (char c : sv) {
        if (c == '"' || c == '\\')
            out.push_back('\\');
        out.push_back(c);
    }
    return out;
}

} // namespace

bool should_suppress_hud_message(uint32_t msg_type,
                                 uint32_t /*category_hash*/,
                                 const Config& cfg) noexcept
{
    if (!cfg.enabled)
        return false;

    // GTA VI 1.0.2.1 HUD message types verified in VISE docs/ui/hud.md & game_ui.cpp:
    //   0 = Area / mission banner       — KEEP VISIBLE (not a phone notification)
    //   1 = Big screen title            — KEEP VISIBLE (Wasted / Mission Passed)
    //   3, 6, 8 = Progress / world feed — suppress only when silence_world_feeds
    //   4 = Gameplay tip / help text    — KEEP VISIBLE (never flash/suppress tips!)
    //   7 = Interactive choice band     — KEEP VISIBLE (gameplay choice prompt)
    //  11 = Small feed toast            — suppress under snapmatic_social / world_feeds
    //  12 = Social / phone feed card    — suppress under texts / snapmatic_social / world_feeds
    switch (msg_type) {
    case 12u:
        return cfg.silence_texts || cfg.silence_snapmatic_social || cfg.silence_world_feeds;
    case 11u:
        return cfg.silence_snapmatic_social || cfg.silence_world_feeds;
    case 3u:
    case 6u:
    case 8u:
        return cfg.silence_world_feeds;
    default:
        return false;
    }
}

bool should_suppress_feed_setting(FeedSettingKind kind, const Config& cfg) noexcept
{
    if (!cfg.enabled)
        return false;
    switch (kind) {
    case FeedSettingKind::UiFeed:
        return cfg.silence_texts || cfg.silence_snapmatic_social || cfg.silence_world_feeds;
    case FeedSettingKind::ProgressNotifications:
    case FeedSettingKind::ProgressActivity:
    case FeedSettingKind::ProgressMission:
    case FeedSettingKind::ProgressPickups:
    case FeedSettingKind::ProgressSkills:
        return cfg.silence_world_feeds;
    }
    return false;
}

bool should_suppress_phone_sound(uint32_t bank_hash,
                                 uint32_t cue_hash,
                                 bool phone_is_open,
                                 const Config& cfg) noexcept
{
    if (!cfg.enabled || !cfg.silence_phone_audio)
        return false;

    // Explicit notification & ringtone cues are always silenced even if the
    // player currently has the handset pulled up.
    if (cue_hash == kCuePhoneNotification || cue_hash == kCuePhoneRing)
        return true;

    for (uint32_t extra_cue : cfg.extra_muted_cues) {
        if (extra_cue != 0u && extra_cue == cue_hash)
            return true;
    }

    const bool is_tracked_phone_bank =
        (bank_hash == kSoundbankPhoneDefault) ||
        std::find(cfg.extra_muted_soundbanks.begin(),
                  cfg.extra_muted_soundbanks.end(),
                  bank_hash) != cfg.extra_muted_soundbanks.end();

    if (!is_tracked_phone_bank)
        return false;

    // While the phone is pocketed, any cue from a phone soundbank is an
    // unsolicited notification/ring/app ping — silence all of them.
    // While the player manually has the phone open, keep UI click/nav sounds
    // responsive (ringtones & notification chimes were already caught above).
    return !phone_is_open;
}

bool should_suppress_social_delivery(const Config& cfg) noexcept
{
    return cfg.enabled && cfg.silence_snapmatic_social;
}

bool should_suppress_phone_prompt(int32_t attribute_id, const Config& cfg) noexcept
{
    return cfg.enabled && cfg.suppress_phone_prompts &&
           attribute_id == kHudPromptAttrNotification;
}

bool should_suppress_notification_list_append(const Config& cfg) noexcept
{
    return cfg.enabled && (cfg.silence_texts || cfg.silence_calls);
}

bool should_hide_hud_vis_node(int32_t component_id, const Config& cfg) noexcept
{
    if (!cfg.enabled || component_id <= 0)
        return false;
    if (component_id == kHudVisNodeSimpleNotifications &&
        (cfg.silence_texts || cfg.silence_calls)) {
        return true;
    }
    return std::find(cfg.hidden_hud_vis_nodes.begin(),
                     cfg.hidden_hud_vis_nodes.end(),
                     component_id) != cfg.hidden_hud_vis_nodes.end();
}

uint32_t compute_active_category_mask(const Config& cfg) noexcept
{
    if (!cfg.enabled)
        return 0u;
    uint32_t mask = 0u;
    if (cfg.silence_texts)
        mask |= PHONE_DND_CAT_TEXTS;
    if (cfg.silence_calls)
        mask |= PHONE_DND_CAT_CALLS;
    if (cfg.silence_snapmatic_social)
        mask |= PHONE_DND_CAT_SNAPMATIC_SOCIAL;
    if (cfg.silence_world_feeds)
        mask |= PHONE_DND_CAT_WORLD_FEEDS;
    if (cfg.silence_phone_audio)
        mask |= PHONE_DND_CAT_PHONE_AUDIO;
    if (cfg.suppress_phone_prompts)
        mask |= PHONE_DND_CAT_PHONE_PROMPTS;
    return mask;
}

uint32_t parse_hotkey_vk(std::string_view name) noexcept
{
    const std::string lower = to_lower_ascii(trim_ascii(name));
    if (lower.empty() || lower == "none" || lower == "off" || lower == "disabled")
        return 0u;
    if (lower.size() >= 2 && lower[0] == 'f') {
        int fn = 0;
        const auto [ptr, ec] = std::from_chars(lower.data() + 1, lower.data() + lower.size(), fn);
        if (ec == std::errc{} && ptr == lower.data() + lower.size() && fn >= 1 && fn <= 12)
            return static_cast<uint32_t>(0x70 + (fn - 1)); // VK_F1..VK_F12
    }
    if (lower == "insert" || lower == "ins")
        return 0x2Du;
    if (lower == "home")
        return 0x24u;
    if (lower == "end")
        return 0x23u;
    if (lower == "pageup" || lower == "pgup")
        return 0x21u;
    if (lower == "pagedown" || lower == "pgdn")
        return 0x22u;
    return 0u;
}

bool parse_bool_field(const std::string& json, std::string_view key, bool fallback)
{
    std::size_t pos = 0;
    if (!find_json_value_start(json, key, pos))
        return fallback;
    if (json.compare(pos, 4, "true") == 0)
        return true;
    if (json.compare(pos, 5, "false") == 0)
        return false;
    if (pos < json.size() && json[pos] == '1')
        return true;
    if (pos < json.size() && json[pos] == '0')
        return false;
    return fallback;
}

Config parse_config_json(const std::string& json)
{
    Config cfg{};
    cfg.enabled = parse_bool_field(json, "enabled", cfg.enabled);
    cfg.silence_texts = parse_bool_field(json, "silence_texts", cfg.silence_texts);
    cfg.silence_calls = parse_bool_field(json, "silence_calls", cfg.silence_calls);
    cfg.silence_snapmatic_social =
        parse_bool_field(json, "silence_snapmatic_social", cfg.silence_snapmatic_social);
    cfg.silence_world_feeds =
        parse_bool_field(json, "silence_world_feeds", cfg.silence_world_feeds);
    cfg.silence_phone_audio =
        parse_bool_field(json, "silence_phone_audio", cfg.silence_phone_audio);
    cfg.suppress_phone_prompts =
        parse_bool_field(json, "suppress_phone_prompts", cfg.suppress_phone_prompts);
    cfg.show_phone_tile = parse_bool_field(json, "show_phone_tile", cfg.show_phone_tile);
    cfg.diagnostic_trace = parse_bool_field(json, "diagnostic_trace", cfg.diagnostic_trace);
    cfg.toggle_hotkey = parse_string_field(json, "toggle_hotkey", cfg.toggle_hotkey);
    cfg.hidden_hud_vis_nodes = parse_i32_array_field(json, "hidden_hud_vis_nodes");
    cfg.extra_muted_soundbanks = parse_u32_array_field(json, "extra_muted_soundbanks");
    cfg.extra_muted_cues = parse_u32_array_field(json, "extra_muted_cues");
    return cfg;
}

std::string serialize_config_json(const Config& cfg)
{
    auto bstr = [](bool v) { return v ? "true" : "false"; };
    std::ostringstream oss;
    oss << "{\n"
        << "  \"enabled\": " << bstr(cfg.enabled) << ",\n"
        << "  \"silence_texts\": " << bstr(cfg.silence_texts) << ",\n"
        << "  \"silence_calls\": " << bstr(cfg.silence_calls) << ",\n"
        << "  \"silence_snapmatic_social\": " << bstr(cfg.silence_snapmatic_social) << ",\n"
        << "  \"silence_world_feeds\": " << bstr(cfg.silence_world_feeds) << ",\n"
        << "  \"silence_phone_audio\": " << bstr(cfg.silence_phone_audio) << ",\n"
        << "  \"suppress_phone_prompts\": " << bstr(cfg.suppress_phone_prompts) << ",\n"
        << "  \"show_phone_tile\": " << bstr(cfg.show_phone_tile) << ",\n"
        << "  \"diagnostic_trace\": " << bstr(cfg.diagnostic_trace) << ",\n"
        << "  \"toggle_hotkey\": \"" << escape_json_string(cfg.toggle_hotkey) << "\",\n"
        << "  \"hidden_hud_vis_nodes\": [";
    for (std::size_t i = 0; i < cfg.hidden_hud_vis_nodes.size(); ++i) {
        if (i > 0)
            oss << ", ";
        oss << cfg.hidden_hud_vis_nodes[i];
    }
    oss << "],\n  \"extra_muted_soundbanks\": [";
    for (std::size_t i = 0; i < cfg.extra_muted_soundbanks.size(); ++i) {
        if (i > 0)
            oss << ", ";
        char buf[16]{};
        std::snprintf(buf, sizeof(buf), "\"0x%08X\"", cfg.extra_muted_soundbanks[i]);
        oss << buf;
    }
    oss << "],\n  \"extra_muted_cues\": [";
    for (std::size_t i = 0; i < cfg.extra_muted_cues.size(); ++i) {
        if (i > 0)
            oss << ", ";
        char buf[16]{};
        std::snprintf(buf, sizeof(buf), "\"0x%08X\"", cfg.extra_muted_cues[i]);
        oss << buf;
    }
    oss << "]\n}\n";
    return oss.str();
}

Config load_config_file(const std::filesystem::path& path)
{
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs)
        return Config{};
    std::ostringstream ss;
    ss << ifs.rdbuf();
    return parse_config_json(ss.str());
}

bool save_config_file_atomic(const std::filesystem::path& path, const Config& cfg)
{
    try {
        if (path.has_parent_path()) {
            std::error_code ec;
            std::filesystem::create_directories(path.parent_path(), ec);
        }
        const std::filesystem::path tmp = path.string() + ".tmp";
        {
            std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
            if (!ofs)
                return false;
            const std::string data = serialize_config_json(cfg);
            ofs.write(data.data(), static_cast<std::streamsize>(data.size()));
            ofs.flush();
            if (!ofs.good())
                return false;
        }
        std::error_code ec;
        std::filesystem::rename(tmp, path, ec);
        if (ec) {
            std::filesystem::remove(path, ec);
            ec.clear();
            std::filesystem::rename(tmp, path, ec);
            if (ec)
                return false;
        }
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace phone_dnd

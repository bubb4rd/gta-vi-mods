#include "money_uncap/config.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace money_uncap {

namespace {

std::string trim_copy(std::string_view sv)
{
    size_t b = 0u;
    while (b < sv.size() && std::isspace(static_cast<unsigned char>(sv[b])))
        ++b;
    size_t e = sv.size();
    while (e > b && std::isspace(static_cast<unsigned char>(sv[e - 1u])))
        --e;
    return std::string(sv.substr(b, e - b));
}

bool iequals(std::string_view a, std::string_view b) noexcept
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0u; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i])))
            return false;
    }
    return true;
}

bool find_json_value_raw(const std::string& json, std::string_view key, std::string& out_val)
{
    const std::string needle = "\"" + std::string(key) + "\"";
    const size_t pos = json.find(needle);
    if (pos == std::string::npos)
        return false;
    const size_t colon = json.find(':', pos + needle.size());
    if (colon == std::string::npos)
        return false;
    size_t i = colon + 1u;
    while (i < json.size() && std::isspace(static_cast<unsigned char>(json[i])))
        ++i;
    if (i >= json.size())
        return false;
    if (json[i] == '"') {
        const size_t end = json.find('"', i + 1u);
        if (end == std::string::npos)
            return false;
        out_val = json.substr(i + 1u, end - (i + 1u));
        return true;
    }
    size_t end = i;
    while (end < json.size() && json[end] != ',' && json[end] != '}' &&
           json[end] != '\n' && json[end] != '\r') {
        ++end;
    }
    out_val = trim_copy(std::string_view(json).substr(i, end - i));
    return !out_val.empty();
}

bool slot_is_allowed(uint32_t slot_hash,
                     std::span<const uint32_t> allowed_slots,
                     bool allow_default_slot) noexcept
{
    if (allow_default_slot && slot_hash == kDefaultCapSlotHash)
        return true;
    for (uint32_t s : allowed_slots) {
        if (s != 0u && s == slot_hash)
            return true;
    }
    return false;
}

} // namespace

int64_t compute_per_slot_cap(int64_t ceiling) noexcept
{
    const int64_t safe_ceiling = std::clamp(ceiling, kMinCeiling, kMaxSafeCeiling);
    const int64_t max_per_slot = kMaxSafeCeiling / kMaxSimultaneousBankSlots;
    return std::clamp(safe_ceiling / kMaxSimultaneousBankSlots, kMinCeiling, max_per_slot);
}

int64_t evaluate_cap_override(uint32_t item_hash,
                              uint32_t pathset_hash,
                              int64_t vanilla_cap,
                              bool uncapped,
                              int64_t ceiling) noexcept
{
    if (!uncapped || item_hash != kCurrencyCashHash || vanilla_cap <= 0)
        return vanilla_cap;
    const bool is_protag_currency =
        pathset_hash == kPathsetBank ||
        pathset_hash == kPathsetBankSecondary ||
        pathset_hash == kPathsetBankAux ||
        pathset_hash == kPathsetWallet ||
        pathset_hash == kPathsetStash;
    if (!is_protag_currency)
        return vanilla_cap;
    const int64_t safe_ceiling = std::clamp(ceiling, kMinCeiling, kMaxSafeCeiling);
    return std::max(vanilla_cap, safe_ceiling);
}

int64_t evaluate_slot_cap_override(uint32_t item_hash,
                                   uint32_t slot_hash,
                                   int64_t vanilla_cap,
                                   bool uncapped,
                                   int64_t ceiling,
                                   std::span<const uint32_t> allowed_slots,
                                   bool allow_default_slot,
                                   bool use_unlimited_sentinel) noexcept
{
    // Never override when disabled, for non-cash items, or for vanilla_cap <= 0
    // (0 means slot disallows item; -1 means already unlimited).
    if (!uncapped || item_hash != kCurrencyCashHash || vanilla_cap <= 0)
        return vanilla_cap;
    if (!slot_is_allowed(slot_hash, allowed_slots, allow_default_slot))
        return vanilla_cap;
    if (use_unlimited_sentinel)
        return kUnlimitedCap;
    const int64_t safe_ceiling = std::clamp(ceiling, kMinCeiling, kMaxSafeCeiling);
    return std::max(vanilla_cap, safe_ceiling);
}

int64_t evaluate_container_room_override(uint32_t item_hash,
                                         uint32_t slot_hash,
                                         int64_t vanilla_room,
                                         int64_t vanilla_slot_max,
                                         bool slot_unlimited,
                                         bool uncapped,
                                         int64_t ceiling,
                                         std::span<const uint32_t> allowed_slots,
                                         int64_t* out_new_slot_max) noexcept
{
    if (out_new_slot_max)
        *out_new_slot_max = vanilla_slot_max;
    if (!uncapped || slot_unlimited || item_hash != kCurrencyCashHash || vanilla_slot_max <= 0)
        return vanilla_room;
    if (!slot_is_allowed(slot_hash, allowed_slots, false))
        return vanilla_room;
    const int64_t safe_ceiling = std::clamp(ceiling, kMinCeiling, kMaxSafeCeiling);
    const int64_t new_max = std::max(vanilla_slot_max, safe_ceiling);
    const int64_t clamped_room = std::max<int64_t>(0, vanilla_room);
    const int64_t used = std::max<int64_t>(0, vanilla_slot_max - clamped_room);
    if (out_new_slot_max)
        *out_new_slot_max = new_max;
    return std::max<int64_t>(0, new_max - used);
}

bool is_buckme_anchor_text(std::string_view text) noexcept
{
    if (text.empty() || text.size() > 128u)
        return false;
    return text.find("Buck Yourself") != std::string_view::npos ||
           text.find("Offshore Invest") != std::string_view::npos ||
           text.find("Max Balance Reached") != std::string_view::npos ||
           text.find("BuckMe") != std::string_view::npos ||
           text.find("buckme") != std::string_view::npos;
}

bool is_buckme_limit_label_text(std::string_view text) noexcept
{
    if (text.size() < 7u || text.size() > 48u)
        return false;
    const size_t pos = text.find("Limit ");
    if (pos == std::string_view::npos || pos > 16u)
        return false;
    // Must carry a dynamic value placeholder (~1~, ~a~, $~1~, {0}, %s, etc.)
    // so we never touch static prose sentences that happen to contain "Limit ".
    const std::string_view tail = text.substr(pos + 6u);
    return tail.find('~') != std::string_view::npos ||
           tail.find('{') != std::string_view::npos ||
           tail.find('%') != std::string_view::npos ||
           tail.find('$') != std::string_view::npos;
}

bool should_override_buckme_limit_text(std::string_view configured_text) noexcept
{
    return !iequals(trim_copy(configured_text), "vanilla");
}

uint32_t parse_hotkey_vk(std::string_view name) noexcept
{
    const std::string t = trim_copy(name);
    if (t.empty() || iequals(t, "none"))
        return 0u;
    if (t.size() >= 2u && (t[0] == 'F' || t[0] == 'f')) {
        int num = 0;
        bool ok = true;
        for (size_t i = 1u; i < t.size(); ++i) {
            if (t[i] < '0' || t[i] > '9') {
                ok = false;
                break;
            }
            num = num * 10 + (t[i] - '0');
        }
        if (ok && num >= 1 && num <= 12)
            return static_cast<uint32_t>(0x70 + (num - 1)); // VK_F1..VK_F12
    }
    if (iequals(t, "insert"))   return 0x2Du;
    if (iequals(t, "home"))     return 0x24u;
    if (iequals(t, "end"))      return 0x23u;
    if (iequals(t, "pageup"))   return 0x21u;
    if (iequals(t, "pagedown")) return 0x22u;
    return 0u;
}

std::string format_money_usd(int64_t dollars)
{
    const bool neg = dollars < 0;
    const uint64_t mag = neg ? (0ull - static_cast<uint64_t>(dollars))
                             : static_cast<uint64_t>(dollars);
    const std::string digits = std::to_string(mag);
    std::string out;
    out.reserve(digits.size() + digits.size() / 3u + 3u);
    if (neg)
        out.push_back('-');
    out.push_back('$');
    const size_t n = digits.size();
    for (size_t i = 0u; i < n; ++i) {
        if (i > 0u && ((n - i) % 3u) == 0u)
            out.push_back(',');
        out.push_back(digits[i]);
    }
    return out;
}

std::vector<uint8_t> parse_hex_bytes(std::string_view hex)
{
    std::vector<uint8_t> out;
    auto nibble = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
        return -1;
    };
    int hi = -1;
    for (char c : hex) {
        if (std::isspace(static_cast<unsigned char>(c)) || c == ',' || c == '-')
            continue;
        const int v = nibble(c);
        if (v < 0)
            return {};
        if (hi < 0) {
            hi = v;
        } else {
            out.push_back(static_cast<uint8_t>((hi << 4) | v));
            hi = -1;
        }
    }
    if (hi >= 0)
        return {};
    return out;
}

std::string format_hex_bytes(const std::vector<uint8_t>& bytes)
{
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(bytes.size() * 3u);
    for (size_t i = 0u; i < bytes.size(); ++i) {
        if (i > 0u)
            out.push_back(' ');
        out.push_back(kHex[(bytes[i] >> 4) & 0xFu]);
        out.push_back(kHex[bytes[i] & 0xFu]);
    }
    return out;
}

bool parse_bool_field(const std::string& json, std::string_view key, bool fallback)
{
    std::string raw;
    if (!find_json_value_raw(json, key, raw))
        return fallback;
    if (raw == "true" || raw == "1")
        return true;
    if (raw == "false" || raw == "0")
        return false;
    return fallback;
}

uint64_t parse_u64_field(const std::string& json, std::string_view key, uint64_t fallback)
{
    std::string raw;
    if (!find_json_value_raw(json, key, raw))
        return fallback;
    char* end = nullptr;
    const unsigned long long val = std::strtoull(raw.c_str(), &end, 0);
    if (!end || end == raw.c_str())
        return fallback;
    return static_cast<uint64_t>(val);
}

Config parse_config_json(const std::string& json)
{
    Config cfg{};
    cfg.config_version = static_cast<uint32_t>(
        parse_u64_field(json, "config_version", static_cast<uint64_t>(kConfigSchemaVersion)));
    if (cfg.config_version < kConfigSchemaVersion)
        cfg.config_version = kConfigSchemaVersion;
    cfg.remove_money_cap = parse_bool_field(json, "remove_money_cap", false);
    cfg.protect_saved_balances = parse_bool_field(json, "protect_saved_balances", true);
    const uint64_t raw_ceil =
        parse_u64_field(json, "uncap_ceiling", static_cast<uint64_t>(kMaxSafeCeiling));
    const int64_t clamped_u64 =
        (raw_ceil > static_cast<uint64_t>(kMaxSafeCeiling))
            ? kMaxSafeCeiling
            : static_cast<int64_t>(raw_ceil);
    cfg.uncap_ceiling = std::clamp(clamped_u64, kMinCeiling, kMaxSafeCeiling);

    std::string raw_hk;
    if (find_json_value_raw(json, "toggle_hotkey", raw_hk) && !raw_hk.empty())
        cfg.toggle_hotkey = raw_hk;

    std::string raw_limit_txt;
    if (find_json_value_raw(json, "buckme_limit_text", raw_limit_txt))
        cfg.buckme_limit_text = raw_limit_txt;

    std::string raw_build;
    if (find_json_value_raw(json, "build", raw_build) && !raw_build.empty())
        cfg.target_build = raw_build;
    cfg.target_coff_timestamp = static_cast<uint32_t>(
        parse_u64_field(json, "coff_timestamp", static_cast<uint64_t>(kBuild1021CoffTimestamp)));
    cfg.cap_query_rva = parse_u64_field(json, "cap_query_rva", kRvaGetItemMaxQty1021);

    std::string raw_hex;
    if (find_json_value_raw(json, "expected_bytes_hex", raw_hex)) {
        cfg.expected_bytes = raw_hex.empty() ? std::vector<uint8_t>{} : parse_hex_bytes(raw_hex);
    }
    return cfg;
}

std::string serialize_config_json(const Config& cfg)
{
    char rva_buf[32]{};
    std::snprintf(rva_buf, sizeof(rva_buf), "0x%llX",
                  static_cast<unsigned long long>(cfg.cap_query_rva));
    char ts_buf[32]{};
    std::snprintf(ts_buf, sizeof(ts_buf), "0x%08X", cfg.target_coff_timestamp);

    std::ostringstream ss;
    ss << "{\n"
       << "  \"config_version\": " << kConfigSchemaVersion << ",\n"
       << "  \"remove_money_cap\": " << (cfg.remove_money_cap ? "true" : "false") << ",\n"
       << "  \"protect_saved_balances\": " << (cfg.protect_saved_balances ? "true" : "false") << ",\n"
       << "  \"uncap_ceiling\": " << std::clamp(cfg.uncap_ceiling, kMinCeiling, kMaxSafeCeiling) << ",\n"
       << "  \"toggle_hotkey\": \"" << cfg.toggle_hotkey << "\",\n"
       << "  \"buckme_limit_text\": \"" << cfg.buckme_limit_text << "\",\n"
       << "  \"hook_target\": {\n"
       << "    \"build\": \"" << cfg.target_build << "\",\n"
       << "    \"coff_timestamp\": \"" << ts_buf << "\",\n"
       << "    \"cap_query_rva\": \"" << rva_buf << "\",\n"
       << "    \"expected_bytes_hex\": \"" << format_hex_bytes(cfg.expected_bytes) << "\"\n"
       << "  }\n"
       << "}\n";
    return ss.str();
}

Config load_config_file(const std::filesystem::path& path)
{
    std::ifstream ifs(path);
    if (!ifs.is_open())
        return Config{};
    std::ostringstream ss;
    ss << ifs.rdbuf();
    return parse_config_json(ss.str());
}

bool save_config_file_atomic(const std::filesystem::path& path, const Config& cfg)
{
    std::error_code ec;
    if (path.has_parent_path())
        std::filesystem::create_directories(path.parent_path(), ec);

    auto tmp_path = path;
    tmp_path += ".tmp";
    {
        std::ofstream ofs(tmp_path, std::ios::binary | std::ios::trunc);
        if (!ofs.is_open())
            return false;
        const std::string data = serialize_config_json(cfg);
        ofs.write(data.data(), static_cast<std::streamsize>(data.size()));
        ofs.flush();
        if (!ofs.good())
            return false;
    }
#ifdef _WIN32
    return MoveFileExW(tmp_path.c_str(), path.c_str(),
                       MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    std::filesystem::rename(tmp_path, path, ec);
    return !ec;
#endif
}

} // namespace money_uncap

#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace money_uncap {

inline constexpr uint32_t kCurrencyCashHash     = 0x7C407083u; // joaat32("CURRENCY_CASH")
inline constexpr uint32_t kPathsetWallet        = 0x96F2DE61u; // joaat32("PATHSET_PLAYER_CURRENCY")
inline constexpr uint32_t kPathsetBank          = 0x545AA73Au; // joaat32("PATHSET_PLAYER_CURRENCY_BANK")
inline constexpr uint32_t kPathsetBankGoal      = 0x54A4FBDBu; // BuckMe Offshore Invest / Family Goal pathset (excluded from uncapping)
inline constexpr uint32_t kPathsetBankSecondary = 0x3CC9BCDCu; // secondary BuckMe bank sub-bucket
inline constexpr uint32_t kPathsetBankAux       = 0x060676CBu; // auxiliary bank balance sub-bucket
inline constexpr uint32_t kPathsetStash         = 0xA1768710u; // joaat32("PATHSET_PLAYER_CURRENCY_STASH")
inline constexpr uint32_t kDefaultCapSlotHash   = 0xD7E2D44Au; // default slot fallback in CItemInfo+0x40

inline constexpr int64_t  kMinCeiling               = 1'000'000ll;
inline constexpr int64_t  kMaxSafeCeiling           = 2'000'000'000ll; // Safely below INT32_MAX (HUD/ATM signed-32 wrap)
inline constexpr int64_t  kMaxSimultaneousBankSlots = 8ll;             // BuckMe script sums unlocked bank slots in 32-bit signed int
inline constexpr int64_t  kUnlimitedCap             = -1ll;            // GTA VI 1.0.2.1 native unlimited sentinel (same as Bank Tier 8 0x8CB0EE3F)

// Binary-verified GTA VI 1.0.2.1 (game_scarlett_master.exe) target metadata & RVAs.
inline constexpr uint32_t kBuild1021CoffTimestamp        = 0x6AF783D4u;
inline constexpr uint64_t kRvaGetItemMaxQty1021          = 0x02EB6BB0ull;
inline constexpr uint64_t kRvaCalcContainerSlotRoom1021  = 0x008F8140ull;
inline constexpr uint64_t kRvaDbGetItemMaxCount1021      = 0x01729740ull;
inline constexpr uint64_t kRvaItemDb1RootPtr1021         = 0x0ABB75A0ull;
inline constexpr uint64_t kRvaTextFindEntry1021          = 0x037580D0ull;
inline constexpr uint64_t kRvaTextTablePool1021          = 0x0AB44380ull;

inline constexpr uint32_t kConfigSchemaVersion      = 1u;

struct Config {
    uint32_t config_version = kConfigSchemaVersion;
    bool remove_money_cap = false;
    bool protect_saved_balances = true; // Prevents story save loaders from clamping balances > $2M even if uncapping is Off
    int64_t uncap_ceiling = kMaxSafeCeiling;
    std::string toggle_hotkey = "None";
    std::string buckme_limit_text = "No Limit"; // "No Limit", "", or "Vanilla" to leave unchanged

    std::string target_build = "1.0.2.1";
    uint32_t target_coff_timestamp = kBuild1021CoffTimestamp;
    uint64_t cap_query_rva = kRvaGetItemMaxQty1021;
    std::vector<uint8_t> expected_bytes = {
        0x41u, 0x57u, 0x41u, 0x56u, 0x56u, 0x57u,
        0x55u, 0x53u, 0x48u, 0x83u, 0xECu, 0x68u,
    };
};

// Computes the 32-bit-sum-safe per-slot cap from the configured ceiling.
// BuckMe's script sums unlocked bank slot caps via ITEMDATABASE::_ITEMDATABASE_GET_ITEM_MAX_COUNT_IN_SLOT
// in a 32-bit signed int (and aborts the loop on -1). Dividing by kMaxSimultaneousBankSlots (8) gives
// $250,000,000/slot for the default $2B ceiling: $1,000,000,000 across 4 unlocked tiers and at most
// $1,500,000,000 across all 6 finite tiers — strictly below INT32_MAX.
[[nodiscard]] int64_t compute_per_slot_cap(int64_t ceiling) noexcept;

// Pure pathset-level cap-override helper (kept for backwards compatibility & tests).
// Never alters non-cash items, non-positive vanilla caps (0 = disallowed, -1 = unlimited),
// or unknown pathsets.
[[nodiscard]] int64_t evaluate_cap_override(uint32_t item_hash,
                                            uint32_t pathset_hash,
                                            int64_t vanilla_cap,
                                            bool uncapped,
                                            int64_t ceiling) noexcept;

// Pure slot-level cap-override helper used by GetItemMaxQty (0x02EB6BB0) and
// ITEMDATABASE::_ITEMDATABASE_GET_ITEM_MAX_COUNT_IN_SLOT (0x01729740).
// Preserves vanilla_cap <= 0 (0 = slot disallows item, -1 = already unlimited) and
// only overrides CURRENCY_CASH in resolved protagonist currency slots (or optional default slot).
// When use_unlimited_sentinel is true (only safe once CItemInfo::cap_arr is synced to -1 so
// 0x02ECDE72 / 0x02ED6B42 take their native unlimited fast paths), returns kUnlimitedCap (-1),
// preventing GetMaxQtyInPathset (0x0149E500) from summing multiple $2B tiers into 32-bit overflow.
[[nodiscard]] int64_t evaluate_slot_cap_override(uint32_t item_hash,
                                                 uint32_t slot_hash,
                                                 int64_t vanilla_cap,
                                                 bool uncapped,
                                                 int64_t ceiling,
                                                 std::span<const uint32_t> allowed_slots,
                                                 bool allow_default_slot = true,
                                                 bool use_unlimited_sentinel = false) noexcept;

// Pure container-slot remaining-room helper used by CalcContainerSlotRoom (0x008F8140).
// Computes the adjusted remaining room and updates *out_slot_max when a protagonist currency
// container slot has a positive finite SlotDef::max_total_units cap.
[[nodiscard]] int64_t evaluate_container_room_override(uint32_t item_hash,
                                                       uint32_t slot_hash,
                                                       int64_t vanilla_room,
                                                       int64_t vanilla_slot_max,
                                                       bool slot_unlimited,
                                                       bool uncapped,
                                                       int64_t ceiling,
                                                       std::span<const uint32_t> allowed_slots,
                                                       int64_t* out_new_slot_max) noexcept;

// BuckMe GXT2 text-block anchor & limit-pill label classifiers.
// Used to identify BuckMe's own GXT2 text block and its "Limit ~1~" / "Limit $~1~"
// pill template without touching any other UI screen's labels.
[[nodiscard]] bool is_buckme_anchor_text(std::string_view text) noexcept;
[[nodiscard]] bool is_buckme_limit_label_text(std::string_view text) noexcept;
[[nodiscard]] bool should_override_buckme_limit_text(std::string_view configured_text) noexcept;

// Parses a virtual-key code from names like "None", "F1".."F12", "Insert", "Home", "End", "PageUp", "PageDown".
// Returns 0 for "None" or unknown names.
[[nodiscard]] uint32_t parse_hotkey_vk(std::string_view name) noexcept;
[[nodiscard]] std::string format_money_usd(int64_t dollars);

[[nodiscard]] std::vector<uint8_t> parse_hex_bytes(std::string_view hex);
[[nodiscard]] std::string format_hex_bytes(const std::vector<uint8_t>& bytes);

[[nodiscard]] Config parse_config_json(const std::string& json);
[[nodiscard]] std::string serialize_config_json(const Config& cfg);
[[nodiscard]] Config load_config_file(const std::filesystem::path& path);
bool save_config_file_atomic(const std::filesystem::path& path, const Config& cfg);

// Lightweight payload helpers for event bus commands.
[[nodiscard]] bool parse_bool_field(const std::string& json, std::string_view key, bool fallback);
[[nodiscard]] uint64_t parse_u64_field(const std::string& json, std::string_view key, uint64_t fallback);

} // namespace money_uncap

#include "money_uncap/config.hpp"

#include <gta6_mods/user_config_store.hpp>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

namespace {

int g_failures = 0;

void check(bool cond, const char* expr, int line)
{
    if (!cond) {
        std::fprintf(stderr, "FAIL [line %d]: %s\n", line, expr);
        ++g_failures;
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

} // namespace

int main()
{
    using namespace money_uncap;

    // 1. Pathset-level cap override decision logic
    CHECK(evaluate_cap_override(kCurrencyCashHash, kPathsetBank, 15000, false, 2'000'000'000) == 15000);
    CHECK(evaluate_cap_override(kCurrencyCashHash, kPathsetBank, 15000, true, 2'000'000'000) == 2'000'000'000);
    CHECK(evaluate_cap_override(kCurrencyCashHash, kPathsetBankSecondary, 2'000'000, true, 2'000'000'000) == 2'000'000'000);
    CHECK(evaluate_cap_override(kCurrencyCashHash, kPathsetWallet, 20000, true, 2'000'000'000) == 2'000'000'000);
    CHECK(evaluate_cap_override(kCurrencyCashHash, kPathsetStash, 50000, true, 2'000'000'000) == 2'000'000'000);
    // Disallowed (0) and already-unlimited (-1) vanilla caps are never altered
    CHECK(evaluate_cap_override(kCurrencyCashHash, kPathsetBank, 0, true, 2'000'000'000) == 0);
    CHECK(evaluate_cap_override(kCurrencyCashHash, kPathsetBank, -1, true, 2'000'000'000) == -1);
    // Non-cash items and unknown pathsets are never altered
    CHECK(evaluate_cap_override(0x12345678u, kPathsetBank, 5, true, 2'000'000'000) == 5);
    CHECK(evaluate_cap_override(kCurrencyCashHash, 0xDEADBEEFu, 500, true, 2'000'000'000) == 500);
    // Ceiling clamped safely below INT32_MAX
    CHECK(evaluate_cap_override(kCurrencyCashHash, kPathsetBank, 15000, true, 9'999'999'999ll) == kMaxSafeCeiling);
    CHECK(evaluate_cap_override(kCurrencyCashHash, kPathsetBank, 15000, true, 100) == kMinCeiling);

    // 2. Slot-level cap override logic (GetItemMaxQty 0x02EB6BB0 / DbGetItemMaxCount 0x01729740)
    constexpr std::array<uint32_t, 3> kSlots = {0x11111111u, 0x22222222u, 0x33333333u};
    constexpr uint32_t kStashBagLootSlot = 0xE2F17C38u;
    constexpr uint32_t kTrunkSlot = 0x23C538BEu;
    CHECK(evaluate_slot_cap_override(kCurrencyCashHash, 0x11111111u, 2'000'000, false, kMaxSafeCeiling, kSlots) == 2'000'000);
    CHECK(evaluate_slot_cap_override(kCurrencyCashHash, 0x11111111u, 2'000'000, true, kMaxSafeCeiling, kSlots) == kMaxSafeCeiling);
    CHECK(evaluate_slot_cap_override(kCurrencyCashHash, kDefaultCapSlotHash, 2'000'000, true, kMaxSafeCeiling, kSlots, true) == kMaxSafeCeiling);
    CHECK(evaluate_slot_cap_override(kCurrencyCashHash, kDefaultCapSlotHash, 2'000'000, true, kMaxSafeCeiling, kSlots, false) == 2'000'000);
    CHECK(evaluate_slot_cap_override(kCurrencyCashHash, 0x11111111u, 0, true, kMaxSafeCeiling, kSlots) == 0);
    CHECK(evaluate_slot_cap_override(kCurrencyCashHash, 0x11111111u, -1, true, kMaxSafeCeiling, kSlots) == -1);
    // Stash bags & vehicle trunks are never uncapped
    CHECK(evaluate_slot_cap_override(kCurrencyCashHash, kStashBagLootSlot, 50000, true, kMaxSafeCeiling, kSlots) == 50000);
    CHECK(evaluate_slot_cap_override(kCurrencyCashHash, kTrunkSlot, 50000, true, kMaxSafeCeiling, kSlots) == 50000);
    // Non-cash items in any slot are never uncapped
    CHECK(evaluate_slot_cap_override(0xCAFEBABEu, 0x11111111u, 10, true, kMaxSafeCeiling, kSlots) == 10);
    // Native unlimited sentinel (-1) mode for synced CItemInfo::cap_arr slots
    CHECK(evaluate_slot_cap_override(kCurrencyCashHash, 0x11111111u, 2'000'000, true, kMaxSafeCeiling, kSlots, true, true) == kUnlimitedCap);
    CHECK(evaluate_slot_cap_override(kCurrencyCashHash, 0x11111111u, 2'000'000, false, kMaxSafeCeiling, kSlots, true, true) == 2'000'000);
    CHECK(evaluate_slot_cap_override(kCurrencyCashHash, 0x11111111u, 0, true, kMaxSafeCeiling, kSlots, true, true) == 0);
    CHECK(evaluate_slot_cap_override(kCurrencyCashHash, 0x11111111u, -1, true, kMaxSafeCeiling, kSlots, true, true) == -1);
    CHECK(evaluate_slot_cap_override(kCurrencyCashHash, kStashBagLootSlot, 50000, true, kMaxSafeCeiling, kSlots, true, true) == 50000);
    CHECK(evaluate_slot_cap_override(kCurrencyCashHash, kTrunkSlot, 50000, true, kMaxSafeCeiling, kSlots, true, true) == 50000);
    CHECK(evaluate_slot_cap_override(0xCAFEBABEu, 0x11111111u, 10, true, kMaxSafeCeiling, kSlots, true, true) == 10);

    // 32-bit-sum-safe per-slot cap helper (prevents BuckMe script 32-bit signed overflow)
    CHECK(compute_per_slot_cap(kMaxSafeCeiling) == 250'000'000ll);
    CHECK(compute_per_slot_cap(9'999'999'999ll) == 250'000'000ll);
    CHECK(compute_per_slot_cap(100) == kMinCeiling);
    CHECK(compute_per_slot_cap(kMaxSafeCeiling) * 6ll < 2'147'483'647ll);
    CHECK(evaluate_slot_cap_override(kCurrencyCashHash, 0x11111111u, 1'500'000, true,
                                     compute_per_slot_cap(kMaxSafeCeiling), kSlots) == 250'000'000ll);
    // Goal slots not in allowed_slots (e.g. 0x937A1270 from kPathsetBankGoal) remain untouched
    constexpr uint32_t kOffshoreGoalSharedSlot = 0x937A1270u;
    CHECK(evaluate_slot_cap_override(kCurrencyCashHash, kOffshoreGoalSharedSlot, 5'000, true,
                                     compute_per_slot_cap(kMaxSafeCeiling), kSlots) == 5'000);

    // 3. Container-slot remaining room override logic (CalcContainerSlotRoom 0x008F8140)
    int64_t new_max = 0;
    // BuckMe bank full at $2,000,000 (vanilla_room=0, vanilla_slot_max=2,000,000) -> $1,998,000,000 room
    CHECK(evaluate_container_room_override(kCurrencyCashHash, 0x11111111u, 0, 2'000'000, false,
                                           true, kMaxSafeCeiling, kSlots, &new_max) == 1'998'000'000ll);
    CHECK(new_max == kMaxSafeCeiling);
    // Disabled toggle preserves vanilla room & max
    CHECK(evaluate_container_room_override(kCurrencyCashHash, 0x11111111u, 0, 2'000'000, false,
                                           false, kMaxSafeCeiling, kSlots, &new_max) == 0);
    CHECK(new_max == 2'000'000);
    // Already-unlimited container slot untouched
    CHECK(evaluate_container_room_override(kCurrencyCashHash, 0x11111111u, -1, -1, true,
                                           true, kMaxSafeCeiling, kSlots, &new_max) == -1);
    CHECK(new_max == -1);
    // Non-currency slot (stash bag) untouched
    CHECK(evaluate_container_room_override(kCurrencyCashHash, kStashBagLootSlot, 1000, 50000, false,
                                           true, kMaxSafeCeiling, kSlots, &new_max) == 1000);
    CHECK(new_max == 50000);

    // 4. Hotkey parsing & USD formatting
    CHECK(parse_hotkey_vk("None") == 0u);
    CHECK(parse_hotkey_vk("F1") == 0x70u);
    CHECK(parse_hotkey_vk("f10") == 0x79u);
    CHECK(parse_hotkey_vk("F12") == 0x7Bu);
    CHECK(parse_hotkey_vk("F13") == 0u);
    CHECK(parse_hotkey_vk("Insert") == 0x2Du);
    CHECK(parse_hotkey_vk("PageDown") == 0x22u);
    CHECK(format_money_usd(0) == "$0");
    CHECK(format_money_usd(985987) == "$985,987");
    CHECK(format_money_usd(2'000'000'000) == "$2,000,000,000");
    CHECK(format_money_usd(-50000) == "-$50,000");

    // 4b. BuckMe GXT2 text-block anchor & limit-pill label classifiers
    CHECK(is_buckme_anchor_text("Buck Yourself"));
    CHECK(is_buckme_anchor_text("Offshore Invest..."));
    CHECK(is_buckme_anchor_text("Max Balance Reached"));
    CHECK(!is_buckme_anchor_text("Checking Account"));
    CHECK(!is_buckme_anchor_text("Speed Limit"));
    CHECK(is_buckme_limit_label_text("Limit ~1~"));
    CHECK(is_buckme_limit_label_text("Limit $~1~"));
    CHECK(is_buckme_limit_label_text("Limit ~a~"));
    CHECK(is_buckme_limit_label_text("Limit {0}"));
    CHECK(!is_buckme_limit_label_text("Limit"));
    CHECK(!is_buckme_limit_label_text("You have reached the Limit of your daily transfers."));
    CHECK(should_override_buckme_limit_text("No Limit"));
    CHECK(should_override_buckme_limit_text(""));
    CHECK(!should_override_buckme_limit_text("Vanilla"));
    CHECK(!should_override_buckme_limit_text("vanilla"));

    // 5. Hex byte parsing (valid & invalid)
    const auto bytes = parse_hex_bytes("41 57 41 56 48-83,EC 28");
    CHECK(bytes.size() == 8u && bytes[0] == 0x41u && bytes[7] == 0x28u);
    CHECK(format_hex_bytes(bytes) == "41 57 41 56 48 83 EC 28");
    CHECK(parse_hex_bytes("41 5").empty());   // odd nibble count rejected
    CHECK(parse_hex_bytes("ZZ 11").empty());  // non-hex rejected

    // 6. Default config carries binary-verified 1.0.2.1 target & stays opt-in (false)
    //    with save-load balance protection enabled by default.
    const Config defaults{};
    CHECK(defaults.config_version == kConfigSchemaVersion);
    CHECK(defaults.remove_money_cap == false);
    CHECK(defaults.protect_saved_balances == true);
    CHECK(defaults.target_build == "1.0.2.1");
    CHECK(defaults.target_coff_timestamp == kBuild1021CoffTimestamp);
    CHECK(defaults.cap_query_rva == kRvaGetItemMaxQty1021);
    CHECK(defaults.expected_bytes.size() == 12u);

    // 7. Config JSON round-trip & atomic file persistence
    Config c{};
    c.remove_money_cap = true;
    c.protect_saved_balances = false;
    c.uncap_ceiling = 5'000'000'000ll; // should clamp to 2B on serialize/parse
    c.toggle_hotkey = "F10";
    c.buckme_limit_text = "No Limit";
    c.target_build = "1.0.2.1";
    c.target_coff_timestamp = kBuild1021CoffTimestamp;
    c.cap_query_rva = kRvaGetItemMaxQty1021;
    c.expected_bytes = {0x41u, 0x57u, 0x41u, 0x56u};

    const auto tmp = std::filesystem::temp_directory_path() / "money_uncap_core_test.json";
    std::error_code ec;
    std::filesystem::remove(tmp, ec);
    CHECK(save_config_file_atomic(tmp, c));

    const Config loaded = load_config_file(tmp);
    std::filesystem::remove(tmp, ec);
    CHECK(loaded.config_version == kConfigSchemaVersion);
    CHECK(loaded.remove_money_cap == true);
    CHECK(loaded.protect_saved_balances == false);
    CHECK(loaded.uncap_ceiling == kMaxSafeCeiling);
    CHECK(loaded.toggle_hotkey == "F10");
    CHECK(loaded.buckme_limit_text == "No Limit");
    CHECK(loaded.target_build == "1.0.2.1");
    CHECK(loaded.target_coff_timestamp == kBuild1021CoffTimestamp);
    CHECK(loaded.cap_query_rva == kRvaGetItemMaxQty1021);
    CHECK(loaded.expected_bytes.size() == 4u && loaded.expected_bytes[0] == 0x41u && loaded.expected_bytes[3] == 0x56u);

    // 8. Update-safe user config resolution, legacy migration & reinstall survival
    {
        const auto sandbox = std::filesystem::temp_directory_path() / "money_uncap_store_test";
        const auto runner = sandbox / "runner";
        const auto backup = sandbox / "localappdata";
        std::filesystem::remove_all(sandbox, ec);

        const auto legacy_pkg = runner / "mods" / "money_uncap" / "money_uncap.json";
        const std::array<std::filesystem::path, 1> legacy_list = {legacy_pkg};

        // (a) Legacy install migrates cleanly to runner/config/money_uncap/ + mirror backup
        Config legacy_cfg{};
        legacy_cfg.remove_money_cap = true;
        legacy_cfg.toggle_hotkey = "F11";
        CHECK(save_config_file_atomic(legacy_pkg, legacy_cfg));

        const auto loc1 = gta6_mods::resolve_user_config(
            runner, "money_uncap", "money_uncap.json", legacy_list, backup);
        CHECK(loc1.source == gta6_mods::ConfigSource::LegacyMigrated);
        CHECK(loc1.load_path == legacy_pkg);
        CHECK(loc1.needs_persist == true);
        CHECK(gta6_mods::save_user_config_mirrored(loc1, serialize_config_json(legacy_cfg)));
        CHECK(std::filesystem::exists(loc1.primary_path));
        CHECK(std::filesystem::exists(loc1.mirror_path));

        // (b) Package reinstall overwrites mods/money_uncap/ with defaults (false) ->
        //     primary config in runner/config/money_uncap/ still wins!
        Config fresh_default{};
        fresh_default.remove_money_cap = false;
        CHECK(save_config_file_atomic(legacy_pkg, fresh_default));
        const auto loc2 = gta6_mods::resolve_user_config(
            runner, "money_uncap", "money_uncap.json", legacy_list, backup);
        CHECK(loc2.source == gta6_mods::ConfigSource::Primary);
        CHECK(load_config_file(loc2.load_path).remove_money_cap == true);

        // (c) Full runner wipe + fresh package defaults -> off-runner mirror backup wins
        //     over the freshly unpacked default file in mods/money_uncap/!
        std::filesystem::remove_all(runner / "config", ec);
        const auto loc3 = gta6_mods::resolve_user_config(
            runner, "money_uncap", "money_uncap.json", legacy_list, backup);
        CHECK(loc3.source == gta6_mods::ConfigSource::MirrorBackup);
        CHECK(loc3.needs_persist == true);
        CHECK(load_config_file(loc3.load_path).remove_money_cap == true);
        CHECK(load_config_file(loc3.load_path).toggle_hotkey == "F11");

        std::filesystem::remove_all(sandbox, ec);
    }

    if (g_failures > 0) {
        std::fprintf(stderr, "money_uncap_core_tests: %d FAILED\n", g_failures);
        return EXIT_FAILURE;
    }
    std::printf("money_uncap_core_tests: ALL PASSED\n");
    return EXIT_SUCCESS;
}

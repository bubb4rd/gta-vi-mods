#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace phone_dnd {

// GTA VI 1.0.2.1 (game_scarlett_master.exe) target metadata & verified RVAs.
inline constexpr uint32_t kBuild1021CoffTimestamp = 0x6AF783D4u;

// Verified phone soundbank & cue hashes (docs/re-deep/phone-sms-notifs-1021.md).
inline constexpr uint32_t kSoundbankPhoneDefault = 0x028C8633u; // joaat("Phone_SoundSet_Default")
inline constexpr uint32_t kCuePhoneNotification  = 0x175D347Au; // "notification"
inline constexpr uint32_t kCuePhoneRing          = 0xE078DA14u; // "phone_default_ring"
inline constexpr uint32_t kCuePhoneHangup        = 0xC45824E7u; // "hang_up"

// Verified phone notification provider & HUD prompt constants.
inline constexpr uint32_t kUiNotificationsProviderName  = 0x82EA56E5u;
inline constexpr uint32_t kUiNotificationsProviderClass = 0x16978FA7u;
inline constexpr uint32_t kUiNotificationsListOffset    = 0x28u;
inline constexpr int32_t  kHudPromptAttrNotification    = 68;
inline constexpr int32_t  kHudVisNodeSimpleNotifications = 66; // 0xE7BCA34B -> simple notification HUD panel

// Verified 1.0.2.1 RVAs (image base 0x140000000).
inline constexpr uint64_t kRvaHudPost1021                      = 0x01CA1CD0ull;
inline constexpr uint64_t kRvaHudVisNodeUpdate1021             = 0x0008EE80ull;
inline constexpr uint64_t kRvaHudVisTreeGlobal1021             = 0x078AEED0ull;
inline constexpr uint64_t kRvaHudGetUiFeedSetting1021          = 0x044BECB0ull;
inline constexpr uint64_t kRvaHudGetProgressNotifs1021         = 0x044BEB90ull;
inline constexpr uint64_t kRvaHudGetProgressActivity1021       = 0x044BEA00ull;
inline constexpr uint64_t kRvaHudGetProgressMission1021        = 0x044BEAA0ull;
inline constexpr uint64_t kRvaHudGetProgressPickups1021        = 0x044BEAF0ull;
inline constexpr uint64_t kRvaHudGetProgressSkills1021         = 0x044BEB40ull;
inline constexpr uint64_t kRvaHudUiPromptSetAttribute1021      = 0x0450B760ull;
inline constexpr uint64_t kRvaUiEventsNotifyArrayAddedAt1021   = 0x044CC680ull;
inline constexpr uint64_t kRvaUiEventsNotifyArrayAllChg1021    = 0x044CC720ull;
inline constexpr uint64_t kRvaUiEventsNotifyArrayAppended1021  = 0x044CC7C0ull;
inline constexpr uint64_t kRvaPhoneAppendedImpl1021            = 0x044D1310ull;
inline constexpr uint64_t kRvaPhoneFieldImpl1021               = 0x01517F10ull;
inline constexpr uint64_t kRvaAudioSoundbankCreate1021         = 0x04BF1E60ull;
inline constexpr uint64_t kRvaAudioSoundCreate1021             = 0x04BF1FC0ull;
inline constexpr uint64_t kRvaAudioSoundPlay1021               = 0x04BF2140ull;
inline constexpr uint64_t kRvaMiscGetNextSocialPost1021        = 0x03CD2730ull;
inline constexpr uint64_t kRvaMiscGetNextNewsItem1021          = 0x03CD26C0ull;

enum class FeedSettingKind : uint8_t {
    UiFeed = 0,
    ProgressNotifications = 1,
    ProgressActivity = 2,
    ProgressMission = 3,
    ProgressPickups = 4,
    ProgressSkills = 5,
};

struct Config {
    bool enabled = false;
    bool silence_texts = true;
    bool silence_calls = true;
    bool silence_snapmatic_social = true;
    bool silence_world_feeds = true;
    bool silence_phone_audio = true;
    bool suppress_phone_prompts = true;
    bool show_phone_tile = true;
    bool diagnostic_trace = false;
    std::string toggle_hotkey = "None";

    // Optional power-user / live-discovery overrides (configurable in phone_dnd.json).
    std::vector<int32_t> hidden_hud_vis_nodes{};
    std::vector<uint32_t> extra_muted_soundbanks{};
    std::vector<uint32_t> extra_muted_cues{};
};

// Pure decision functions (offline unit-tested).
[[nodiscard]] bool should_suppress_hud_message(uint32_t msg_type,
                                               uint32_t category_hash,
                                               const Config& cfg) noexcept;

[[nodiscard]] bool should_suppress_feed_setting(FeedSettingKind kind,
                                                const Config& cfg) noexcept;

[[nodiscard]] bool should_suppress_phone_sound(uint32_t bank_hash,
                                               uint32_t cue_hash,
                                               bool phone_is_open,
                                               const Config& cfg) noexcept;

[[nodiscard]] bool should_suppress_social_delivery(const Config& cfg) noexcept;

[[nodiscard]] bool should_suppress_phone_prompt(int32_t attribute_id,
                                                const Config& cfg) noexcept;

[[nodiscard]] bool should_suppress_notification_list_append(const Config& cfg) noexcept;

[[nodiscard]] bool should_hide_hud_vis_node(int32_t component_id,
                                            const Config& cfg) noexcept;

[[nodiscard]] uint32_t compute_active_category_mask(const Config& cfg) noexcept;

[[nodiscard]] uint32_t parse_hotkey_vk(std::string_view name) noexcept;

[[nodiscard]] Config parse_config_json(const std::string& json);
[[nodiscard]] std::string serialize_config_json(const Config& cfg);
[[nodiscard]] Config load_config_file(const std::filesystem::path& path);
bool save_config_file_atomic(const std::filesystem::path& path, const Config& cfg);

[[nodiscard]] bool parse_bool_field(const std::string& json, std::string_view key, bool fallback);

} // namespace phone_dnd

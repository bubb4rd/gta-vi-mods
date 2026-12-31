#include "phone_dnd/api.h"
#include "phone_dnd/config.hpp"
#include "phone_dnd/icons.hpp"

#include <cstdio>
#include <filesystem>
#include <string>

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

void test_suppression_rules()
{
    phone_dnd::Config cfg{};
    CHECK(!cfg.enabled);
    CHECK(phone_dnd::compute_active_category_mask(cfg) == 0u);

    // Nothing suppressed while master DND is OFF.
    CHECK(!phone_dnd::should_suppress_hud_message(12u, 0u, cfg));
    CHECK(!phone_dnd::should_suppress_hud_message(11u, 0u, cfg));
    CHECK(!phone_dnd::should_suppress_feed_setting(phone_dnd::FeedSettingKind::UiFeed, cfg));
    CHECK(!phone_dnd::should_suppress_phone_sound(phone_dnd::kSoundbankPhoneDefault,
                                                  phone_dnd::kCuePhoneRing, false, cfg));
    CHECK(!phone_dnd::should_suppress_social_delivery(cfg));
    CHECK(!phone_dnd::should_suppress_phone_prompt(68, cfg));
    CHECK(!phone_dnd::should_suppress_notification_list_append(cfg));

    // Turn master DND ON: all notification categories active by default.
    cfg.enabled = true;
    const uint32_t expected_all = PHONE_DND_CAT_TEXTS | PHONE_DND_CAT_CALLS |
                                  PHONE_DND_CAT_SNAPMATIC_SOCIAL | PHONE_DND_CAT_WORLD_FEEDS |
                                  PHONE_DND_CAT_PHONE_AUDIO | PHONE_DND_CAT_PHONE_PROMPTS;
    CHECK(phone_dnd::compute_active_category_mask(cfg) == expected_all);

    // HUD message filtering: feed cards/toasts/progress silenced; gameplay tips (4),
    // banners (0), big titles (1), and choice bands (7) always kept visible.
    CHECK(!phone_dnd::should_suppress_hud_message(0u, 0u, cfg));
    CHECK(!phone_dnd::should_suppress_hud_message(1u, 0u, cfg));
    CHECK(phone_dnd::should_suppress_hud_message(3u, 0u, cfg));
    CHECK(!phone_dnd::should_suppress_hud_message(4u, 0u, cfg));
    CHECK(phone_dnd::should_suppress_hud_message(6u, 0u, cfg));
    CHECK(!phone_dnd::should_suppress_hud_message(7u, 0u, cfg));
    CHECK(phone_dnd::should_suppress_hud_message(8u, 0u, cfg));
    CHECK(phone_dnd::should_suppress_hud_message(11u, 0u, cfg));
    CHECK(phone_dnd::should_suppress_hud_message(12u, 0u, cfg));

    // Feed getters suppressed.
    CHECK(phone_dnd::should_suppress_feed_setting(phone_dnd::FeedSettingKind::UiFeed, cfg));
    CHECK(phone_dnd::should_suppress_feed_setting(phone_dnd::FeedSettingKind::ProgressNotifications, cfg));
    CHECK(phone_dnd::should_suppress_feed_setting(phone_dnd::FeedSettingKind::ProgressPickups, cfg));

    // Phone sounds: ring & notification always muted; pocketed bank cues muted;
    // open-phone nav clicks allowed.
    CHECK(phone_dnd::should_suppress_phone_sound(phone_dnd::kSoundbankPhoneDefault,
                                                 phone_dnd::kCuePhoneRing, false, cfg));
    CHECK(phone_dnd::should_suppress_phone_sound(phone_dnd::kSoundbankPhoneDefault,
                                                 phone_dnd::kCuePhoneRing, true, cfg));
    CHECK(phone_dnd::should_suppress_phone_sound(phone_dnd::kSoundbankPhoneDefault,
                                                 phone_dnd::kCuePhoneNotification, true, cfg));
    CHECK(phone_dnd::should_suppress_phone_sound(phone_dnd::kSoundbankPhoneDefault,
                                                 0x12345678u, false, cfg));
    CHECK(!phone_dnd::should_suppress_phone_sound(phone_dnd::kSoundbankPhoneDefault,
                                                  0x12345678u, true, cfg));
    CHECK(!phone_dnd::should_suppress_phone_sound(0xDEADBEEFu, 0x12345678u, false, cfg));

    // Extra custom soundbanks & cues respected.
    cfg.extra_muted_soundbanks = {0xAABBCCDDu};
    cfg.extra_muted_cues = {0x11223344u};
    CHECK(phone_dnd::should_suppress_phone_sound(0xAABBCCDDu, 0x99999999u, false, cfg));
    CHECK(!phone_dnd::should_suppress_phone_sound(0xAABBCCDDu, 0x99999999u, true, cfg));
    CHECK(phone_dnd::should_suppress_phone_sound(0xDEADBEEFu, 0x11223344u, true, cfg));

    // Prompts, social delivery, notification list, and HudVisNodes (including node 66).
    CHECK(phone_dnd::should_suppress_social_delivery(cfg));
    CHECK(phone_dnd::should_suppress_phone_prompt(68, cfg));
    CHECK(!phone_dnd::should_suppress_phone_prompt(12, cfg));
    CHECK(phone_dnd::should_suppress_notification_list_append(cfg));
    CHECK(phone_dnd::should_hide_hud_vis_node(phone_dnd::kHudVisNodeSimpleNotifications, cfg));

    cfg.hidden_hud_vis_nodes = {42, 77};
    CHECK(phone_dnd::should_hide_hud_vis_node(42, cfg));
    CHECK(phone_dnd::should_hide_hud_vis_node(77, cfg));
    CHECK(!phone_dnd::should_hide_hud_vis_node(0, cfg));
    CHECK(!phone_dnd::should_hide_hud_vis_node(34, cfg));

    // Selective category disable works cleanly.
    cfg.silence_world_feeds = false;
    cfg.silence_snapmatic_social = false;
    CHECK(!phone_dnd::should_suppress_hud_message(11u, 0u, cfg));
    CHECK(phone_dnd::should_suppress_hud_message(12u, 0u, cfg)); // texts still ON
    CHECK(!phone_dnd::should_suppress_social_delivery(cfg));
    CHECK(!phone_dnd::should_suppress_feed_setting(phone_dnd::FeedSettingKind::ProgressPickups, cfg));
}

void test_config_roundtrip()
{
    phone_dnd::Config cfg{};
    cfg.enabled = true;
    cfg.silence_texts = true;
    cfg.silence_calls = false;
    cfg.silence_snapmatic_social = true;
    cfg.silence_world_feeds = false;
    cfg.silence_phone_audio = true;
    cfg.suppress_phone_prompts = false;
    cfg.show_phone_tile = true;
    cfg.diagnostic_trace = true;
    cfg.toggle_hotkey = "F11";
    cfg.hidden_hud_vis_nodes = {41, 82};
    cfg.extra_muted_soundbanks = {0x1234ABCDu};
    cfg.extra_muted_cues = {0xCAFEBABEu};

    const std::string json = phone_dnd::serialize_config_json(cfg);
    const phone_dnd::Config parsed = phone_dnd::parse_config_json(json);

    CHECK(parsed.enabled == cfg.enabled);
    CHECK(parsed.silence_texts == cfg.silence_texts);
    CHECK(parsed.silence_calls == cfg.silence_calls);
    CHECK(parsed.silence_snapmatic_social == cfg.silence_snapmatic_social);
    CHECK(parsed.silence_world_feeds == cfg.silence_world_feeds);
    CHECK(parsed.silence_phone_audio == cfg.silence_phone_audio);
    CHECK(parsed.suppress_phone_prompts == cfg.suppress_phone_prompts);
    CHECK(parsed.show_phone_tile == cfg.show_phone_tile);
    CHECK(parsed.diagnostic_trace == cfg.diagnostic_trace);
    CHECK(parsed.toggle_hotkey == "F11");
    CHECK(parsed.hidden_hud_vis_nodes.size() == 2u);
    CHECK(parsed.hidden_hud_vis_nodes[0] == 41);
    CHECK(parsed.hidden_hud_vis_nodes[1] == 82);
    CHECK(parsed.extra_muted_soundbanks.size() == 1u);
    CHECK(parsed.extra_muted_soundbanks[0] == 0x1234ABCDu);
    CHECK(parsed.extra_muted_cues.size() == 1u);
    CHECK(parsed.extra_muted_cues[0] == 0xCAFEBABEu);

    CHECK(phone_dnd::parse_hotkey_vk("None") == 0u);
    CHECK(phone_dnd::parse_hotkey_vk("F11") == 0x7Au);
    CHECK(phone_dnd::parse_hotkey_vk("home") == 0x24u);

    const std::filesystem::path tmp =
        std::filesystem::temp_directory_path() / "phone_dnd_core_test.json";
    CHECK(phone_dnd::save_config_file_atomic(tmp, cfg));
    const phone_dnd::Config loaded = phone_dnd::load_config_file(tmp);
    CHECK(loaded.enabled == true);
    CHECK(loaded.toggle_hotkey == "F11");
    std::error_code ec;
    std::filesystem::remove(tmp, ec);
}

void test_procedural_icons()
{
    const auto off_px = phone_dnd::generate_dnd_icon_rgba(false);
    const auto on_px = phone_dnd::generate_dnd_icon_rgba(true);
    const std::size_t expected_bytes =
        static_cast<std::size_t>(phone_dnd::kIconSize) * phone_dnd::kIconSize * 4u;

    CHECK(off_px.size() == expected_bytes);
    CHECK(on_px.size() == expected_bytes);
    // Corner pixel is outside the squircle mask (transparent).
    CHECK(off_px[3] == 0u);
    CHECK(on_px[3] == 0u);
    // Center pixel is opaque and visibly distinct between inactive and active icons.
    const std::size_t center =
        (static_cast<std::size_t>(phone_dnd::kIconSize / 2u) * phone_dnd::kIconSize +
         phone_dnd::kIconSize / 2u) *
        4u;
    CHECK(off_px[center + 3u] == 255u);
    CHECK(on_px[center + 3u] == 255u);
    // Active icon should have noticeably stronger violet/blue channel than inactive slate.
    CHECK(on_px[center + 2u] > off_px[center + 2u]);
}

} // namespace

int main()
{
    test_suppression_rules();
    test_config_roundtrip();
    test_procedural_icons();
    if (g_failures == 0)
        std::printf("phone_dnd_core_tests: PASS\n");
    return g_failures == 0 ? 0 : 1;
}

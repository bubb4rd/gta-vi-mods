// End-to-end VISE C ABI 1.7 smoke test: loads compiled money_uncap.asi,
// verifies vise_plugin_init, verified 1.0.2.1 multi-hook registration &
// unregistration, public money_uncap_get_api_v1() C export, event bus
// toggle/set/query/diag, standalone hotkey toggle, atomic config persistence,
// and clean vise_plugin_shutdown.

#include "money_uncap/api.h"
#include "money_uncap/config.hpp"

#include <vise.h>
#include <vise_builtins.hpp>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#endif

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

struct FakeHost {
    bool report_1021_image = false;
    vise_tick_fn tick_fn = nullptr;
    void* tick_user = nullptr;
    vise_key_fn key_fn = nullptr;
    void* key_user = nullptr;
    struct Sub {
        std::string name;
        vise_event_fn fn = nullptr;
        void* user = nullptr;
    };
    struct HookRec {
        uint32_t id = 0u;
        uint64_t rva = 0ull;
        uint32_t expected_len = 0u;
        bool unregistered = false;
    };
    std::vector<Sub> subs;
    std::vector<HookRec> hooks;
    std::vector<std::pair<std::string, std::string>> emitted;
    std::vector<std::string> logs;
};

void VISE_CALL fake_log(void* ctx, vise_log_level_t /*lvl*/, vise_str_view_t msg)
{
    auto* h = static_cast<FakeHost*>(ctx);
    h->logs.emplace_back(msg.data ? msg.data : "", msg.len);
}

vise_status_t VISE_CALL fake_reg_tick(void* ctx, vise_tick_fn fn, void* user, vise_handle_t* out)
{
    auto* h = static_cast<FakeHost*>(ctx);
    h->tick_fn = fn;
    h->tick_user = user;
    if (out)
        *out = {1u, 1u};
    return VISE_OK;
}

vise_status_t VISE_CALL fake_unreg(void* /*ctx*/, vise_handle_t /*handle*/)
{
    return VISE_OK;
}

vise_status_t VISE_CALL fake_query_cap(void* /*ctx*/, vise_str_view_t name, int32_t* out)
{
    if (!out)
        return VISE_ERR_INVALID_ARG;
    const std::string_view sv(name.data ? name.data : "", name.len);
    *out = (sv == "natives" || sv == "events" || sv == "keyboard" || sv == "hooks") ? 1 : 0;
    return VISE_OK;
}

vise_status_t VISE_CALL fake_invoke_native(void* /*ctx*/, uint64_t hash, vise_native_ctx_v1* nc)
{
    nc->return_count = 1u;
    if (hash == vise::economy::get_bank_balance_hash) {
        nc->returns[0] = 2000000u;
        return VISE_OK;
    }
    if (hash == vise::economy::bank_room_hash) {
        nc->returns[0] = 999999999u;
        return VISE_OK;
    }
    if (hash == vise::economy::add_cash_hash) {
        nc->returns[0] = 12400u;
        return VISE_OK;
    }
    return VISE_ERR_UNAVAILABLE;
}

vise_status_t VISE_CALL fake_target_image(void* ctx, vise_target_image_info_v1* out)
{
    auto* h = static_cast<FakeHost*>(ctx);
    if (!h->report_1021_image || !out)
        return VISE_ERR_UNAVAILABLE;
    static constexpr char kBuild[] = "1.0.2.1";
    out->base_address = 0ull; // keep base 0 in unit smoke test so no game RAM is probed
    out->image_size = 0xB06D000ull;
    out->coff_timestamp = money_uncap::kBuild1021CoffTimestamp;
    out->build = {kBuild, sizeof(kBuild) - 1u};
    return VISE_OK;
}

vise_status_t VISE_CALL fake_register_hook(void* ctx, const vise_hook_desc_v1* desc,
                                           vise_handle_t* out)
{
    auto* h = static_cast<FakeHost*>(ctx);
    if (!desc || !out || !desc->detour)
        return VISE_ERR_INVALID_ARG;
    const uint32_t id = static_cast<uint32_t>(h->hooks.size() + 100u);
    h->hooks.push_back({id, desc->target_rva, desc->expected_len, false});
    if (desc->original)
        *desc->original = desc->detour;
    *out = {id, 1u};
    return VISE_OK;
}

vise_status_t VISE_CALL fake_unregister_hook(void* ctx, vise_handle_t handle)
{
    auto* h = static_cast<FakeHost*>(ctx);
    for (auto& rec : h->hooks) {
        if (rec.id == handle.id)
            rec.unregistered = true;
    }
    return VISE_OK;
}

vise_status_t VISE_CALL fake_subscribe(void* ctx, vise_str_view_t name, vise_event_fn fn,
                                       void* user, vise_handle_t* out)
{
    auto* h = static_cast<FakeHost*>(ctx);
    h->subs.push_back({std::string(name.data ? name.data : "", name.len), fn, user});
    if (out)
        *out = {static_cast<uint32_t>(h->subs.size()), 1u};
    return VISE_OK;
}

vise_status_t VISE_CALL fake_emit(void* ctx, vise_str_view_t name, vise_str_view_t payload,
                                  uint32_t /*flags*/)
{
    auto* h = static_cast<FakeHost*>(ctx);
    h->emitted.emplace_back(
        std::string(name.data ? name.data : "", name.len),
        std::string(payload.data ? payload.data : "", payload.len));
    return VISE_OK;
}

vise_status_t VISE_CALL fake_reg_key(void* ctx, vise_key_fn fn, void* user, vise_handle_t* out)
{
    auto* h = static_cast<FakeHost*>(ctx);
    h->key_fn = fn;
    h->key_user = user;
    if (out)
        *out = {20u, 1u};
    return VISE_OK;
}

void deliver(FakeHost& host, std::string_view name, std::string_view payload)
{
    for (const auto& s : host.subs) {
        if (s.name == name && s.fn) {
            s.fn(s.user, {name.data(), name.size()}, {payload.data(), payload.size()});
        }
    }
}

vise_host_api_v1 make_host(FakeHost& fake)
{
    vise_host_api_v1 host{};
    host.size = sizeof(host);
    host.abi_major = 1u;
    host.abi_minor = 7u;
    host.ctx = &fake;
    host.log = &fake_log;
    host.register_tick = &fake_reg_tick;
    host.unregister_tick = &fake_unreg;
    host.query_capability = &fake_query_cap;
    host.invoke_native = &fake_invoke_native;
    host.target_image = &fake_target_image;
    host.register_hook = &fake_register_hook;
    host.unregister_hook = &fake_unregister_hook;
    host.subscribe_event = &fake_subscribe;
    host.unsubscribe_event = &fake_unreg;
    host.emit_event = &fake_emit;
    host.register_key = &fake_reg_key;
    host.unregister_key = &fake_unreg;
    return host;
}

} // namespace

int main(int argc, char** argv)
{
#if defined(_WIN32)
    if (argc < 2) {
        std::fprintf(stderr, "Usage: %s <path/to/money_uncap.asi>\n", argv[0]);
        return EXIT_FAILURE;
    }

    const std::filesystem::path asi_path(argv[1]);
    const std::filesystem::path legacy_cfg_path = asi_path.parent_path() / "money_uncap.json";
    const std::filesystem::path cfg_dir = asi_path.parent_path() / "config";
    const std::filesystem::path primary_cfg_path = cfg_dir / "money_uncap" / "money_uncap.json";
    const std::filesystem::path diag_path = asi_path.parent_path() / "money_uncap_diag.log";
    const std::filesystem::path backup_dir =
        std::filesystem::temp_directory_path() / "money_uncap_abi_smoke_backup";
    const std::filesystem::path mirror_cfg_path = backup_dir / "money_uncap" / "money_uncap.json";

    {
        std::error_code ec;
        std::filesystem::remove_all(cfg_dir, ec);
        std::filesystem::remove_all(backup_dir, ec);
        std::filesystem::remove(legacy_cfg_path, ec);
        std::filesystem::remove(diag_path, ec);
    }
    SetEnvironmentVariableW(L"GTAVIMODS_CONFIG_BACKUP_DIR", backup_dir.c_str());

    struct Cleanup {
        std::filesystem::path a, b, c, d;
        ~Cleanup()
        {
            SetEnvironmentVariableW(L"GTAVIMODS_CONFIG_BACKUP_DIR", nullptr);
            std::error_code ec;
            std::filesystem::remove(a, ec);
            std::filesystem::remove(b, ec);
            std::filesystem::remove_all(c, ec);
            std::filesystem::remove_all(d, ec);
        }
    } cleanup{legacy_cfg_path, diag_path, cfg_dir, backup_dir};

    // Seed legacy config with F10 hotkey so we verify automatic migration + hotkey toggling.
    money_uncap::Config seed{};
    seed.remove_money_cap = false;
    seed.toggle_hotkey = "F10";
    CHECK(money_uncap::save_config_file_atomic(legacy_cfg_path, seed));

    HMODULE mod = LoadLibraryA(argv[1]);
    CHECK(mod != nullptr);
    if (!mod)
        return EXIT_FAILURE;

    auto init_fn = reinterpret_cast<vise_plugin_entry_fn>(GetProcAddress(mod, "vise_plugin_init"));
    auto shut_fn =
        reinterpret_cast<vise_plugin_shutdown_fn>(GetProcAddress(mod, "vise_plugin_shutdown"));
    auto get_api_fn =
        reinterpret_cast<money_uncap_get_api_v1_fn>(GetProcAddress(mod, "money_uncap_get_api_v1"));
    CHECK(init_fn != nullptr);
    CHECK(shut_fn != nullptr);
    CHECK(get_api_fn != nullptr);
    if (!init_fn || !shut_fn || !get_api_fn) {
        FreeLibrary(mod);
        return EXIT_FAILURE;
    }

    // --- Pass 1: Verified GTA VI 1.0.2.1 host registers all 3 hooks cleanly ---
    {
        FakeHost fake{};
        fake.report_1021_image = true;
        vise_host_api_v1 host = make_host(fake);

        vise_plugin_info_v1 info{};
        CHECK(init_fn(&host, &info) == VISE_OK);
        CHECK(fake.tick_fn != nullptr);
        CHECK(fake.key_fn != nullptr);

        // Verify all 3 1.0.2.1 detours registered with 12-byte expected prologues
        CHECK(fake.hooks.size() == 3u);
        if (fake.hooks.size() == 3u) {
            CHECK(fake.hooks[0].rva == money_uncap::kRvaGetItemMaxQty1021 && fake.hooks[0].expected_len == 12u);
            CHECK(fake.hooks[1].rva == money_uncap::kRvaCalcContainerSlotRoom1021 && fake.hooks[1].expected_len == 12u);
            CHECK(fake.hooks[2].rva == money_uncap::kRvaDbGetItemMaxCount1021 && fake.hooks[2].expected_len == 12u);
        }

        const money_uncap_api_v1* pub = get_api_fn();
        CHECK(pub != nullptr && pub->size == sizeof(money_uncap_api_v1));
        CHECK(pub->abi_major == MONEY_UNCAP_API_MAJOR);
        CHECK(pub->is_uncapped() == 0);
        CHECK(pub->get_ceiling() == money_uncap::kMaxSafeCeiling);
        CHECK(pub->is_backend_active() == 1);
        CHECK(pub->get_mode() == MONEY_UNCAP_MODE_HOOK);

        // Toggle via public C API -> applied & persisted to both primary & mirror backup
        fake.emitted.clear();
        CHECK(pub->set_uncapped(1) == VISE_OK);
        CHECK(pub->is_uncapped() == 1);
        fake.tick_fn(fake.tick_user, 0.016);
        CHECK(money_uncap::load_config_file(primary_cfg_path).remove_money_cap == true);
        CHECK(money_uncap::load_config_file(mirror_cfg_path).remove_money_cap == true);

        bool saw_changed = false;
        bool saw_vise_compat = false;
        for (const auto& [name, payload] : fake.emitted) {
            if (name == "money_uncap:changed" &&
                payload.find("\"uncapped\":true") != std::string::npos &&
                payload.find("\"active\":true") != std::string::npos)
                saw_changed = true;
            if (name == "vise.economy.money_cap_changed" &&
                payload.find("\"uncapped\":true") != std::string::npos)
                saw_vise_compat = true;
        }
        CHECK(saw_changed && saw_vise_compat);

        // Toggle via VISE Event Bus
        deliver(fake, "money_uncap:toggle", "{}");
        CHECK(pub->is_uncapped() == 0);
        deliver(fake, "money_uncap:set", R"({"uncapped":true})");
        CHECK(pub->is_uncapped() == 1);

        // Standalone hotkey (F10 = 0x79) with no modifiers toggles back to OFF
        fake.key_fn(fake.key_user, 0x79u, 1, VISE_KEY_MOD_CTRL);
        fake.tick_fn(fake.tick_user, 0.016);
        CHECK(pub->is_uncapped() == 1);
        fake.key_fn(fake.key_user, 0x79u, 1, VISE_KEY_MOD_NONE);
        fake.tick_fn(fake.tick_user, 0.016);
        CHECK(pub->is_uncapped() == 0);

        // Diagnostics event writes money_uncap_diag.log cleanly
        deliver(fake, "money_uncap:diag", "{}");
        CHECK(std::filesystem::exists(diag_path));

        shut_fn(&host);
        CHECK(pub->set_uncapped(1) == VISE_ERR_UNAVAILABLE);
        for (const auto& rec : fake.hooks) {
            CHECK(rec.unregistered == true);
        }
    }

    // --- Pass 2: Simulate full runner config wipe + standby host -> restores from mirror ---
    {
        std::error_code ec;
        std::filesystem::remove_all(cfg_dir, ec);
        money_uncap::Config saved_on{};
        saved_on.remove_money_cap = true;
        CHECK(money_uncap::save_config_file_atomic(mirror_cfg_path, saved_on));

        FakeHost fake{};
        fake.report_1021_image = false;
        vise_host_api_v1 host = make_host(fake);
        vise_plugin_info_v1 info{};
        CHECK(init_fn(&host, &info) == VISE_OK);
        CHECK(fake.hooks.empty());
        CHECK(get_api_fn()->get_mode() == MONEY_UNCAP_MODE_STANDBY);
        CHECK(get_api_fn()->is_uncapped() == 1);
        CHECK(std::filesystem::exists(primary_cfg_path));
        shut_fn(&host);
    }

    FreeLibrary(mod);

    if (g_failures > 0) {
        std::fprintf(stderr, "money_uncap_abi_smoke_tests: %d FAILED\n", g_failures);
        return EXIT_FAILURE;
    }
    std::printf("money_uncap_abi_smoke_tests: ALL PASSED\n");
    return EXIT_SUCCESS;
#else
    (void)argc;
    (void)argv;
    return EXIT_SUCCESS;
#endif
}

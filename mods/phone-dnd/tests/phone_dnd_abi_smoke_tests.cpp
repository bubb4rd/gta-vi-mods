// End-to-end VISE C ABI smoke test: loads compiled phone_dnd.asi, verifies
// vise_plugin_init, 1.0.2.1 hook registration & unregistration, Pause Menu
// entry registration, exported phone_dnd_get_api_v1() C11 table, event bus
// toggle/set/query/diag, and clean vise_plugin_shutdown.

#include "phone_dnd/api.h"
#include "phone_dnd/config.hpp"

#include <vise.h>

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
    bool report_1021_image = true;
    vise_tick_fn tick_fn = nullptr;
    void* tick_user = nullptr;
    vise_pause_select_fn pause_select_fn = nullptr;
    void* pause_user = nullptr;
    struct Sub {
        std::string name;
        vise_event_fn fn = nullptr;
        void* user = nullptr;
    };
    struct HookRec {
        uint32_t id = 0u;
        uint64_t rva = 0ull;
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
    *out = (sv == "natives" || sv == "events" || sv == "keyboard" ||
            sv == "hooks" || sv == "pause_menu") ? 1 : 0;
    return VISE_OK;
}

vise_status_t VISE_CALL fake_target_image(void* ctx, vise_target_image_info_v1* out)
{
    auto* h = static_cast<FakeHost*>(ctx);
    if (!h->report_1021_image || !out)
        return VISE_ERR_UNAVAILABLE;
    out->coff_timestamp = phone_dnd::kBuild1021CoffTimestamp;
    out->base_address = 0x140000000ull;
    out->image_size = 0x0B06D000ull;
    out->build = {"1.0.2.1", 7u};
    return VISE_OK;
}

vise_status_t VISE_CALL fake_sub_event(void* ctx, vise_str_view_t name, vise_event_fn fn,
                                       void* user, vise_handle_t* out)
{
    auto* h = static_cast<FakeHost*>(ctx);
    h->subs.push_back({std::string(name.data ? name.data : "", name.len), fn, user});
    if (out)
        *out = {static_cast<uint32_t>(h->subs.size() + 10u), 1u};
    return VISE_OK;
}

vise_status_t VISE_CALL fake_emit_event(void* ctx, vise_str_view_t name,
                                        vise_str_view_t payload, uint32_t /*flags*/)
{
    auto* h = static_cast<FakeHost*>(ctx);
    h->emitted.emplace_back(std::string(name.data ? name.data : "", name.len),
                            std::string(payload.data ? payload.data : "", payload.len));
    return VISE_OK;
}

vise_status_t VISE_CALL fake_reg_pause_entry(void* ctx, const vise_pause_entry_desc_v1* desc,
                                             vise_handle_t* out)
{
    auto* h = static_cast<FakeHost*>(ctx);
    if (!desc)
        return VISE_ERR_INVALID_ARG;
    h->pause_select_fn = desc->on_select;
    h->pause_user = desc->user;
    if (out)
        *out = {50u, 1u};
    return VISE_OK;
}

vise_status_t VISE_CALL fake_reg_hook(void* ctx, const vise_hook_desc_v1* desc, vise_handle_t* out)
{
    auto* h = static_cast<FakeHost*>(ctx);
    if (!desc || !desc->detour)
        return VISE_ERR_INVALID_ARG;
    const uint32_t id = static_cast<uint32_t>(h->hooks.size() + 100u);
    h->hooks.push_back({id, desc->target_rva, false});
    if (out)
        *out = {id, 1u};
    return VISE_OK;
}

vise_status_t VISE_CALL fake_unreg_hook(void* ctx, vise_handle_t handle)
{
    auto* h = static_cast<FakeHost*>(ctx);
    for (auto& rec : h->hooks) {
        if (rec.id == handle.id) {
            rec.unregistered = true;
            return VISE_OK;
        }
    }
    return VISE_ERR_NOT_FOUND;
}

void fire_event(FakeHost& host, std::string_view name, std::string_view payload)
{
    for (const auto& s : host.subs) {
        if (s.name == name && s.fn) {
            s.fn(s.user, {name.data(), name.size()}, {payload.data(), payload.size()});
        }
    }
}

} // namespace

int main(int argc, char** argv)
{
#if !defined(_WIN32)
    (void)argc;
    (void)argv;
    return 0;
#else
    if (argc < 2) {
        std::fprintf(stderr, "usage: phone_dnd_abi_smoke_tests <path-to-phone_dnd.asi>\n");
        return 2;
    }

    const std::filesystem::path dll_path(argv[1]);
    const std::filesystem::path cfg_path = dll_path.parent_path() / "phone_dnd.json";
    const std::filesystem::path cfg_dir = dll_path.parent_path() / "config";
    const std::filesystem::path backup_dir =
        std::filesystem::temp_directory_path() / "phone_dnd_abi_smoke_backup";
    std::error_code ec;
    std::filesystem::remove(cfg_path, ec);
    std::filesystem::remove_all(cfg_dir, ec);
    std::filesystem::remove_all(backup_dir, ec);
    SetEnvironmentVariableW(L"GTAVIMODS_CONFIG_BACKUP_DIR", backup_dir.c_str());

    HMODULE mod = LoadLibraryW(dll_path.c_str());
    CHECK(mod != nullptr);
    if (!mod)
        return 1;

    auto init_fn = reinterpret_cast<vise_plugin_entry_fn>(GetProcAddress(mod, "vise_plugin_init"));
    auto shut_fn = reinterpret_cast<vise_plugin_shutdown_fn>(GetProcAddress(mod, "vise_plugin_shutdown"));
    auto api_fn = reinterpret_cast<phone_dnd_get_api_v1_fn>(GetProcAddress(mod, "phone_dnd_get_api_v1"));
    CHECK(init_fn != nullptr);
    CHECK(shut_fn != nullptr);
    CHECK(api_fn != nullptr);

    FakeHost fake{};
    vise_host_api_v1 host{};
    host.size = sizeof(host);
    host.abi_major = VISE_ABI_MAJOR;
    host.abi_minor = VISE_ABI_MINOR;
    host.ctx = &fake;
    host.log = &fake_log;
    host.register_tick = &fake_reg_tick;
    host.unregister_tick = &fake_unreg;
    host.query_capability = &fake_query_cap;
    host.target_image = &fake_target_image;
    host.subscribe_event = &fake_sub_event;
    host.unsubscribe_event = &fake_unreg;
    host.emit_event = &fake_emit_event;
    host.register_pause_entry = &fake_reg_pause_entry;
    host.unregister_pause_entry = &fake_unreg;
    host.register_hook = &fake_reg_hook;
    host.unregister_hook = &fake_unreg_hook;

    // Real VISE core passes a zero-initialized vise_plugin_info_v1 (size == 0)
    // and expects vise_plugin_init to fill info.size before returning.
    vise_plugin_info_v1 info{};
    CHECK(init_fn(&host, &info) == VISE_OK);
    CHECK(info.size == sizeof(vise_plugin_info_v1));
    CHECK(info.name.data != nullptr);
    CHECK(fake.tick_fn != nullptr);
    CHECK(fake.pause_select_fn != nullptr);
    CHECK(fake.hooks.size() == 17u);

    const phone_dnd_api_v1* api = api_fn();
    CHECK(api != nullptr);
    if (api) {
        CHECK(api->size == sizeof(phone_dnd_api_v1));
        CHECK(api->abi_major == PHONE_DND_API_MAJOR);
        CHECK(api->is_enabled() == 0);
        CHECK(api->get_active_categories() == 0u);
        CHECK(api->get_hook_count() == 17u);

        CHECK(api->set_enabled(1) == VISE_OK);
        CHECK(api->is_enabled() == 1);
        CHECK(api->get_active_categories() != 0u);
        CHECK(!fake.emitted.empty());
        CHECK(fake.emitted.back().first == "phone_dnd:changed");

        // Toggle via Event Bus
        fire_event(fake, "phone_dnd:toggle", "");
        CHECK(api->is_enabled() == 0);

        // Explicit set via Event Bus
        fire_event(fake, "phone_dnd:set", "{\"enabled\": true}");
        CHECK(api->is_enabled() == 1);

        // Run a tick cleanly
        fake.tick_fn(fake.tick_user, 0.016);
    }

    shut_fn(&host);
    for (const auto& h : fake.hooks)
        CHECK(h.unregistered);

    FreeLibrary(mod);
    SetEnvironmentVariableW(L"GTAVIMODS_CONFIG_BACKUP_DIR", nullptr);
    std::filesystem::remove(cfg_path, ec);
    std::filesystem::remove_all(cfg_dir, ec);
    std::filesystem::remove_all(backup_dir, ec);

    if (g_failures == 0)
        std::printf("phone_dnd_abi_smoke_tests: PASS\n");
    return g_failures == 0 ? 0 : 1;
#endif
}

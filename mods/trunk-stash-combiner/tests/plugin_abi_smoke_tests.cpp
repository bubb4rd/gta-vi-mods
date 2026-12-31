// End-to-end VISE C ABI 1.7/1.11 smoke test that dynamically loads the compiled
// trunk_bag_combiner.asi binary, attaches a fake GTA VI 1.0.2.1 host with a
// vehicle trunk containing 2 partial stash bags, drives plugin ticks and ABI 1.3
// events, and verifies native dispatch, event broadcasts, and clean shutdown.

#include <vise.h>
#include <vise_builtins.hpp>
#include <vise_natives.hpp>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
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
    vise_tick_fn tick_fn = nullptr;
    void* tick_user = nullptr;
    vise_key_fn key_fn = nullptr;
    void* key_user = nullptr;
    struct Sub {
        std::string name;
        vise_event_fn fn = nullptr;
        void* user = nullptr;
    };
    std::vector<Sub> subs;
    std::vector<std::pair<std::string, std::string>> emitted_events;
    std::vector<std::string> logs;

    // Simulated gameplay readiness + AttachedObjectLootCash trunk: 2 bags ($45k + $15k).
    bool loading_screen_active = true;
    bool player_playing = true;
    bool in_range = true;
    int32_t bag0_cash = 45000;
    int32_t bag1_cash = 15000;
    bool bag0_exists = true;
    bool bag1_exists = true;
    bool bag1_carried = false;
    bool block_removal = false;
    bool repeat_on_result = false;
    uint32_t delete_calls = 0u;
    uint32_t pool_native_calls = 0u;
    uint32_t itemset_created = 0u;
    uint32_t itemset_destroyed = 0u;
    uint32_t vehicle_queries_while_loading = 0u;
    int32_t next_itemset_id = 100;
    int32_t active_itemset_id = -1;
    std::vector<std::pair<uint64_t, uint64_t>> itemset_entries;
    alignas(16) uint8_t fake_ysc_array[0x28 + 32]{};
    uint32_t ysc_attached_calls = 0u;
};

constexpr uint64_t kPedLo = 0x1001u, kPedHi = 0x2001u;
constexpr uint64_t kVehLo = 0x3001u, kVehHi = 0x4001u;
constexpr uint64_t kBag0Lo = 0x5001u, kBag0Hi = 0x6001u;
constexpr uint64_t kBag1Lo = 0x5002u, kBag1Hi = 0x6002u;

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

vise_status_t VISE_CALL fake_unreg_handle(void* /*ctx*/, vise_handle_t /*handle*/)
{
    return VISE_OK;
}

vise_status_t VISE_CALL fake_query_cap(void* /*ctx*/, vise_str_view_t name, int32_t* out)
{
    if (!out)
        return VISE_ERR_INVALID_ARG;
    const std::string_view sv(name.data ? name.data : "", name.len);
    *out = (sv == "natives" || sv == "events" || sv == "keyboard" || sv == "overlay_draw") ? 1 : 0;
    return VISE_OK;
}

vise_status_t VISE_CALL fake_target_image(void* /*ctx*/, vise_target_image_info_v1* /*out*/)
{
    return VISE_ERR_UNAVAILABLE;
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

void deliver_event(FakeHost& host, std::string_view name, std::string_view payload);

vise_status_t VISE_CALL fake_emit(void* ctx, vise_str_view_t name, vise_str_view_t payload,
                                  uint32_t /*flags*/)
{
    auto* h = static_cast<FakeHost*>(ctx);
    h->emitted_events.emplace_back(
        std::string(name.data ? name.data : "", name.len),
        std::string(payload.data ? payload.data : "", payload.len));
    if (h->repeat_on_result && h->emitted_events.back().first == "trunk_combiner:result") {
        h->repeat_on_result = false;
        deliver_event(*h, "trunk_combiner:cmd_combine", R"({"dry_run":false})");
    }
    return VISE_OK;
}

vise_status_t VISE_CALL fake_reg_key(void* ctx, vise_key_fn fn, void* user,
                                     vise_handle_t* out)
{
    auto* h = static_cast<FakeHost*>(ctx);
    h->key_fn = fn;
    h->key_user = user;
    if (out)
        *out = {10u, 1u};
    return VISE_OK;
}

vise_status_t VISE_CALL fake_reg_hud(void* /*ctx*/, vise_hud_fn /*fn*/, void* /*user*/,
                                     vise_handle_t* out)
{
    if (out)
        *out = {11u, 1u};
    return VISE_OK;
}

vise_status_t VISE_CALL fake_invoke_native(void* ctx, uint64_t hash, vise_native_ctx_v1* nc)
{
    auto* h = static_cast<FakeHost*>(ctx);
    nc->return_count = 1u;
    nc->returns[0] = 0u;
    nc->returns[1] = 0u;

    if (hash == vise::pools::find_nearest_hash || hash == vise::pools::snapshot_hash ||
        hash == vise::pools::snapshot_at_hash || hash == vise::pools::count_in_radius_hash ||
        hash == vise::pools::get_capacity_hash || hash == vise::pools::get_count_hash) {
        ++h->pool_native_calls;
        return VISE_ERR_UNAVAILABLE;
    }

    if (hash == vise::natives::DLC::GET_IS_LOADING_SCREEN_ACTIVE) {
        nc->returns[0] = h->loading_screen_active ? 1u : 0u;
    } else if (hash == vise::natives::DLC::GET_IS_INITIAL_LOADING_SCREEN_ACTIVE ||
               hash == vise::natives::STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS ||
               hash == vise::natives::ANIMSCENE::_IS_CUTSCENE_PLAYING) {
        nc->returns[0] = 0u;
    } else if (hash == vise::natives::PLAYER::IS_PLAYER_PLAYING) {
        nc->returns[0] = h->player_playing ? 1u : 0u;
    } else if (hash == vise::natives::PED::IS_PED_IN_ANY_VEHICLE) {
        nc->returns[0] = 0u;
    } else if (hash == vise::natives::PLAYER::PLAYER_PED_ID) {
        nc->return_count = 2u;
        nc->returns[0] = kPedLo;
        nc->returns[1] = kPedHi;
    } else if (hash == vise::natives::ENTITY::DOES_ENTITY_EXIST) {
        const uint64_t lo = nc->args[0], hi = nc->args[1];
        bool ok = (lo == kPedLo && hi == kPedHi) || (lo == kVehLo && hi == kVehHi) ||
                  (lo == kBag0Lo && hi == kBag0Hi && h->bag0_exists) ||
                  (lo == kBag1Lo && hi == kBag1Hi && h->bag1_exists);
        nc->returns[0] = ok ? 1u : 0u;
    } else if (hash == vise::natives::ENTITY::GET_ENTITY_COORDS) {
        nc->return_count = 2u;
        nc->returns[0] = 0u;
        nc->returns[1] = 0u;
    } else if (hash == vise::natives::ENTITY::GET_ENTITY_MODEL) {
        nc->returns[0] = 0xF061C09618DF81F2ULL;
    } else if (hash == vise::natives::VEHICLE::GET_CLOSEST_VEHICLE) {
        if (h->loading_screen_active)
            ++h->vehicle_queries_while_loading;
        nc->return_count = 2u;
        nc->returns[0] = h->in_range ? kVehLo : 0u;
        nc->returns[1] = h->in_range ? kVehHi : 0u;
    } else if (hash == vise::natives::ENTITY::_GET_ALL_ATTACHED_ENTITIES) {
        ++h->ysc_attached_calls;
        if (nc->args[0] == kVehLo || nc->args[0] == kPedLo) {
            std::memset(h->fake_ysc_array, 0, sizeof(h->fake_ysc_array));
            uint32_t cnt = 0u;
            auto push_ent = [&](uint64_t lo, uint64_t hi) {
                std::memcpy(h->fake_ysc_array + 0x28u + cnt * 16u, &lo, 8u);
                std::memcpy(h->fake_ysc_array + 0x28u + cnt * 16u + 8u, &hi, 8u);
                ++cnt;
            };
            if (h->bag0_exists && nc->args[0] == kVehLo)
                push_ent(kBag0Lo, kBag0Hi);
            if (h->bag1_exists && h->bag1_carried == (nc->args[0] == kPedLo))
                push_ent(kBag1Lo, kBag1Hi);
            const uint32_t cap = 2u;
            const uint32_t esize = 16u;
            std::memcpy(h->fake_ysc_array + 0x08u, &cnt, 4u);
            std::memcpy(h->fake_ysc_array + 0x0Cu, &cap, 4u);
            std::memcpy(h->fake_ysc_array + 0x10u, &esize, 4u);
            nc->returns[0] = reinterpret_cast<uint64_t>(h->fake_ysc_array);
        }
    } else if (hash == vise::natives::ITEMSETS::CREATE_ITEMSET) {
        if (h->loading_screen_active)
            ++h->vehicle_queries_while_loading;
        h->active_itemset_id = h->next_itemset_id++;
        h->itemset_entries.clear();
        ++h->itemset_created;
        nc->returns[0] = static_cast<uint64_t>(h->active_itemset_id);
    } else if (hash == vise::natives::ITEMSETS::IS_ITEMSET_VALID) {
        const auto id = static_cast<int32_t>(nc->args[0]);
        nc->returns[0] = (id == h->active_itemset_id && id > 0) ? 1u : 0u;
    } else if (hash == vise::natives::PED::FIND_ALL_ATTACHED_CARRIABLE_ENTITIES) {
        const uint64_t ent_lo = nc->args[0];
        const auto id = static_cast<int32_t>(nc->args[2]);
        if (ent_lo == kVehLo && id == h->active_itemset_id) {
            h->itemset_entries.clear();
            if (h->bag0_exists)
                h->itemset_entries.emplace_back(kBag0Lo, kBag0Hi);
            if (h->bag1_exists)
                h->itemset_entries.emplace_back(kBag1Lo, kBag1Hi);
        }
    } else if (hash == vise::natives::ITEMSETS::GET_ITEMSET_SIZE) {
        const auto id = static_cast<int32_t>(nc->args[0]);
        nc->returns[0] = (id == h->active_itemset_id) ? h->itemset_entries.size() : 0u;
    } else if (hash == vise::natives::ITEMSETS::GET_INDEXED_ITEM_IN_ITEMSET) {
        const auto idx = static_cast<std::size_t>(nc->args[0]);
        const auto id = static_cast<int32_t>(nc->args[1]);
        nc->return_count = 2u;
        if (id == h->active_itemset_id && idx < h->itemset_entries.size()) {
            nc->returns[0] = h->itemset_entries[idx].first;
            nc->returns[1] = h->itemset_entries[idx].second;
        }
    } else if (hash == vise::natives::ITEMSETS::DESTROY_ITEMSET) {
        const auto id = static_cast<int32_t>(nc->args[0]);
        if (id == h->active_itemset_id) {
            h->active_itemset_id = -1;
            h->itemset_entries.clear();
            ++h->itemset_destroyed;
        }
    } else if (hash == vise::natives::ITEMDATABASE::_GET_ITEM_CATEGORY) {
        nc->returns[0] = 0x5E6761A0u;
    } else if (hash == vise::natives::ENTITY::_GET_OBJECT_ITEM_HASH) {
        nc->returns[0] = 0x77770001u;
    } else if (hash == vise::natives::ENTITY::_GET_LEFTOVER_LOOT_CASH_AMOUNT) {
        if (nc->args[0] == kBag0Lo)
            nc->returns[0] = static_cast<uint64_t>(h->bag0_cash);
        else if (nc->args[0] == kBag1Lo)
            nc->returns[0] = static_cast<uint64_t>(h->bag1_cash);
    } else if (hash == vise::natives::ENTITY::_SET_LOOT_CASH_AMOUNT) {
        const auto val = static_cast<int32_t>(nc->args[2]);
        if (nc->args[0] == kBag0Lo) {
            h->bag0_cash = val;
            nc->returns[0] = 1u;
        } else if (nc->args[0] == kBag1Lo) {
            h->bag1_cash = val;
            nc->returns[0] = 1u;
        }
    } else if (hash == vise::natives::ENTITY::_DELETE_CARRIABLE) {
        auto* ptr = reinterpret_cast<vise::NativeHandle*>(static_cast<uintptr_t>(nc->args[0]));
        if (ptr) {
            if (ptr->lo == kBag1Lo && !h->block_removal) {
                h->bag1_exists = false;
                ++h->delete_calls;
            }
            ptr->lo = 0u;
            ptr->hi = 0u;
        }
    }
    return VISE_OK;
}

void deliver_event(FakeHost& host, std::string_view name, std::string_view payload)
{
    for (const auto& sub : host.subs) {
        if (sub.name == name && sub.fn) {
            sub.fn(sub.user, {name.data(), name.size()}, {payload.data(), payload.size()});
        }
    }
}

} // namespace

int main(int argc, char** argv)
{
#if defined(_WIN32)
    if (argc < 2) {
        std::fprintf(stderr, "Usage: %s <path/to/trunk_bag_combiner.asi>\n", argv[0]);
        return EXIT_FAILURE;
    }

    // Isolate user config & backup mirror so repeated runs are completely stateless.
    const std::filesystem::path asi_path(argv[1]);
    const std::filesystem::path test_ini = asi_path.parent_path() / "trunk_bag_combiner.ini";
    const std::filesystem::path cfg_dir = asi_path.parent_path() / "config";
    const std::filesystem::path backup_dir =
        std::filesystem::temp_directory_path() / "trunk_combiner_abi_smoke_backup";
    SetEnvironmentVariableW(L"GTAVIMODS_CONFIG_BACKUP_DIR", backup_dir.c_str());
    struct IniCleanup {
        std::filesystem::path path;
        std::filesystem::path cfg;
        std::filesystem::path bak;
        ~IniCleanup()
        {
            SetEnvironmentVariableW(L"GTAVIMODS_CONFIG_BACKUP_DIR", nullptr);
            std::error_code ec;
            std::filesystem::remove(path, ec);
            std::filesystem::remove_all(cfg, ec);
            std::filesystem::remove_all(bak, ec);
        }
    } ini_cleanup{test_ini, cfg_dir, backup_dir};
    {
        std::error_code ec;
        std::filesystem::remove(test_ini, ec);
        std::filesystem::remove_all(cfg_dir, ec);
        std::filesystem::remove_all(backup_dir, ec);
    }

    HMODULE mod = LoadLibraryA(argv[1]);
    CHECK(mod != nullptr);
    if (!mod)
        return EXIT_FAILURE;

    auto init_fn = reinterpret_cast<vise_plugin_entry_fn>(GetProcAddress(mod, "vise_plugin_init"));
    auto shut_fn =
        reinterpret_cast<vise_plugin_shutdown_fn>(GetProcAddress(mod, "vise_plugin_shutdown"));
    CHECK(init_fn != nullptr);
    CHECK(shut_fn != nullptr);
    if (!init_fn || !shut_fn) {
        FreeLibrary(mod);
        return EXIT_FAILURE;
    }

    FakeHost fake{};
    vise_host_api_v1 api{};
    api.size = sizeof(api);
    api.abi_major = 1u;
    api.abi_minor = 7u; // Explicitly test backwards compatibility on an ABI 1.7 host!
    api.ctx = &fake;
    api.log = &fake_log;
    api.register_tick = &fake_reg_tick;
    api.unregister_tick = &fake_unreg_handle;
    api.query_capability = &fake_query_cap;
    api.invoke_native = &fake_invoke_native;
    api.target_image = &fake_target_image;
    api.subscribe_event = &fake_subscribe;
    api.unsubscribe_event = &fake_unreg_handle;
    api.emit_event = &fake_emit;
    api.register_key = &fake_reg_key;
    api.unregister_key = &fake_unreg_handle;
    api.register_hud = &fake_reg_hud;
    api.unregister_hud = &fake_unreg_handle;

    vise_plugin_info_v1 info{};
    const vise_status_t st = init_fn(&api, &info);
    CHECK(st == VISE_OK);
    CHECK(info.abi_major == 1u);
    CHECK(info.abi_minor == 7u);
    CHECK(fake.tick_fn != nullptr);
    CHECK(fake.subs.size() == 7u);

    // 1. Verify loading-screen guard: while loading is active, ticking must not probe
    //    vehicles, ItemSets, or pools, and bags remain untouched.
    fake.loading_screen_active = true;
    for (int i = 0; i < 10; ++i)
        fake.tick_fn(fake.tick_user, 0.5);
    CHECK(fake.vehicle_queries_while_loading == 0u);
    CHECK(fake.pool_native_calls == 0u);
    CHECK(fake.bag0_cash == 45000);
    CHECK(fake.bag1_cash == 15000);

    // A loaded or newly approached trunk is a read-only baseline. A pending
    // stow must be cancelled when the player walks away before it settles.
    fake.loading_screen_active = false;
    for (int i = 0; i < 16; ++i)
        fake.tick_fn(fake.tick_user, 0.5);
    CHECK(fake.ysc_attached_calls > 0u);
    CHECK(fake.bag0_cash == 45000 && fake.bag1_cash == 15000 && fake.delete_calls == 0u);
    fake.bag0_cash = 44000;
    fake.tick_fn(fake.tick_user, 1.0);
    fake.in_range = false;
    fake.tick_fn(fake.tick_user, 1.0);
    fake.bag0_cash = 45000;
    fake.in_range = true;
    for (int i = 0; i < 6; ++i)
        fake.tick_fn(fake.tick_user, 0.5);
    CHECK(fake.bag0_cash == 45000 && fake.bag1_cash == 15000 && fake.delete_calls == 0u);

    // 2. Neither a queued nor a reentrant duplicate can convert a preview to an edit.
    fake.emitted_events.clear();
    fake.repeat_on_result = true;
    deliver_event(fake, "trunk_combiner:cmd_combine", R"({"dry_run":true})");
    deliver_event(fake, "trunk_combiner:cmd_combine", R"({"dry_run":false})");
    fake.tick_fn(fake.tick_user, 0.016);
    fake.tick_fn(fake.tick_user, 0.016);
    unsigned previews = 0u;
    for (const auto& [name, payload] : fake.emitted_events) {
        if (name != "trunk_combiner:result")
            continue;
        ++previews;
        CHECK(payload.find(R"("dry_run":true)") != std::string::npos);
        CHECK(payload.find(R"("automatic":false)") != std::string::npos);
    }
    CHECK(previews == 1u);
    CHECK(fake.bag0_cash == 45000 && fake.bag1_cash == 15000 && fake.delete_calls == 0u);

    // 3. A fresh request after the reply must still work.
    fake.emitted_events.clear();
    deliver_event(fake, "trunk_combiner:cmd_combine", "{\"dry_run\":false}");
    fake.tick_fn(fake.tick_user, 0.016);

    // Verify both bags merged ($45,000 + $15,000 -> $60,000 in bag0, $0 in bag1, bag1 deleted),
    // zero VISE::_POOL_* calls were ever made, and every created ItemSet was destroyed cleanly.
    CHECK(fake.pool_native_calls == 0u);
    CHECK(fake.ysc_attached_calls > 0u);
    CHECK(fake.itemset_created > 0u);
    CHECK(fake.itemset_created == fake.itemset_destroyed);
    CHECK(fake.bag0_cash == 60000);
    CHECK(fake.bag1_cash == 0);
    CHECK(fake.bag0_exists);
    CHECK(!fake.bag1_exists);
    CHECK(fake.delete_calls == 1u);

    bool saw_result_event = false;
    for (const auto& [name, payload] : fake.emitted_events) {
        if (name == "trunk_combiner:result" &&
            payload.find("\"ok\":true") != std::string::npos &&
            payload.find("\"bags_freed\":1") != std::string::npos &&
            payload.find("\"cash_moved\":15000") != std::string::npos) {
            saw_result_event = true;
        }
    }
    CHECK(saw_result_event);

    // 4. Restow a different pair and let the passive scanner combine them. If the
    //    emptied bag remains, report the packed cash without crediting another slot.
    fake.emitted_events.clear();
    fake.bag0_cash = 44000;
    fake.bag1_cash = 16000;
    fake.bag1_exists = true;
    fake.block_removal = true;
    for (int i = 0; i < 14; ++i)
        fake.tick_fn(fake.tick_user, 0.5);
    unsigned automatic_results = 0u;
    bool correct_stats = false;
    for (const auto& [name, payload] : fake.emitted_events) {
        if (name == "trunk_combiner:result") {
            ++automatic_results;
            CHECK(payload.find(R"("automatic":true)") != std::string::npos);
            CHECK(payload.find(R"("ok":false)") != std::string::npos);
            CHECK(payload.find(R"("bags_freed":0)") != std::string::npos);
            CHECK(payload.find(R"("removals_unconfirmed":1)") != std::string::npos);
        } else if (name == "trunk_combiner:state") {
            correct_stats = payload.find(R"("total_bags_freed":1,)") != std::string::npos &&
                            payload.find(R"("total_cash_moved":31000,)") != std::string::npos;
        }
    }
    CHECK(automatic_results == 1u);
    CHECK(correct_stats);
    CHECK(fake.bag0_cash == 60000 && fake.bag1_cash == 0 && fake.bag1_exists);
    CHECK(fake.itemset_created == fake.itemset_destroyed);

    // One stowed bag and a carried stash. Passive polling leaves the player alone.
    fake.bag0_cash = 58000;
    fake.bag1_cash = 12000;
    fake.bag1_carried = true;
    fake.block_removal = false;
    for (int i = 0; i < 10; ++i)
        fake.tick_fn(fake.tick_user, 0.5);
    CHECK(fake.bag0_cash == 58000 && fake.bag1_cash == 12000);
    fake.emitted_events.clear();
    deliver_event(fake, "trunk_combiner:cmd_inspect", "{}");
    fake.tick_fn(fake.tick_user, 0.016);
    bool carried_preview = false;
    for (const auto& [name, payload] : fake.emitted_events) {
        if (name == "trunk_combiner:inspect_data")
            carried_preview = payload.find(R"("bag_count":1,)") != std::string::npos &&
                              payload.find(R"("has_carried":true)") != std::string::npos &&
                              payload.find(R"("planned_cash":2000,)") != std::string::npos;
    }
    CHECK(carried_preview);
    CHECK(fake.bag0_cash == 58000 && fake.bag1_cash == 12000);
    fake.emitted_events.clear();
    deliver_event(fake, "trunk_combiner:cmd_combine", R"({"dry_run":false})");
    fake.tick_fn(fake.tick_user, 0.016);
    CHECK(fake.bag0_cash == 60000 && fake.bag1_cash == 10000);
    bool saw_carried_result = false;
    for (const auto& [name, payload] : fake.emitted_events) {
        if (name == "trunk_combiner:result" &&
            payload.find(R"("has_carried":true)") != std::string::npos &&
            payload.find(R"("carried_cash_moved":2000)") != std::string::npos) {
            saw_carried_result = true;
        }
    }
    CHECK(saw_carried_result);

    fake.bag0_cash = 50000;
    deliver_event(fake, "trunk_combiner:cmd_combine", R"({"dry_run":false})");
    fake.tick_fn(fake.tick_user, 0.016);
    CHECK(fake.bag0_cash == 60000 && fake.bag1_cash == 0);
    CHECK(fake.bag1_exists && fake.delete_calls == 1u);
    CHECK(fake.itemset_created == fake.itemset_destroyed);

    // 5. Verify new IPC config fields (hotkeys, gamepad, HUD anchor/insets, settle_delay 4000),
    //    reload_config, and ui_disconnect restoring standalone C++ hotkey handling.
    fake.emitted_events.clear();
    deliver_event(fake, "trunk_combiner:cmd_set_config",
                  R"({"settle_delay_ms":4000,"combine_hotkey_name":"F6","gamepad_combine_chord":"LB+RB","hud_anchor":2,"hud_inset_x_pct":12.5,"hud_inset_y_pct":4})");
    fake.tick_fn(fake.tick_user, 0.016);
    bool saw_updated_state = false;
    for (const auto& [name, payload] : fake.emitted_events) {
        if (name == "trunk_combiner:state" &&
            payload.find(R"("settle_delay_ms":4000)") != std::string::npos &&
            payload.find(R"("combine_hotkey_name":"F6")") != std::string::npos &&
            payload.find(R"("gamepad_combine_chord":"LB+RB")") != std::string::npos &&
            payload.find(R"("hud_anchor":2)") != std::string::npos &&
            payload.find(R"("hud_inset_x_pct":12.5)") != std::string::npos) {
            saw_updated_state = true;
        }
    }
    CHECK(saw_updated_state);

    fake.emitted_events.clear();
    deliver_event(fake, "trunk_combiner:cmd_reload_config", "{}");
    fake.tick_fn(fake.tick_user, 0.016);
    bool saw_reloaded = false;
    for (const auto& [name, payload] : fake.emitted_events) {
        if (name == "trunk_combiner:state" &&
            payload.find(R"("combine_hotkey_name":"F6")") != std::string::npos) {
            saw_reloaded = true;
        }
    }
    CHECK(saw_reloaded);

    // After Luau disconnects, standalone C++ on_key must respond to F6 (0x75) without Ctrl.
    CHECK(fake.key_fn != nullptr);
    deliver_event(fake, "trunk_combiner:ui_disconnect", "{}");
    fake.bag0_cash = 55000;
    fake.bag1_cash = 5000;
    fake.key_fn(fake.key_user, 0x75u, 1, VISE_KEY_MOD_CTRL); // Modifier held -> ignored
    fake.tick_fn(fake.tick_user, 0.016);
    CHECK(fake.bag0_cash == 55000 && fake.bag1_cash == 5000);
    fake.key_fn(fake.key_user, 0x75u, 1, VISE_KEY_MOD_NONE); // Plain F6 -> combines!
    fake.tick_fn(fake.tick_user, 0.016);
    CHECK(fake.bag0_cash == 60000 && fake.bag1_cash == 0);

    shut_fn(&api);
    FreeLibrary(mod);

    if (g_failures > 0) {
        std::fprintf(stderr, "ABI SMOKE FAILURES: %d\n", g_failures);
        return EXIT_FAILURE;
    }
    std::printf("trunk_bag_combiner.asi C ABI 1.7 end-to-end smoke test PASSED.\n");
    return EXIT_SUCCESS;
#else
    (void)argc;
    (void)argv;
    return EXIT_SUCCESS;
#endif
}

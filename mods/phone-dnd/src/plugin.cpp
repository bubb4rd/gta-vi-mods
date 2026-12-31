#include "phone_dnd/api.h"
#include "phone_dnd/config.hpp"
#include "phone_dnd/icons.hpp"
#include "phone_dnd/vise_menu_ext.h"

#include <gta6_mods/user_config_store.hpp>
#include <vise.hpp>
#include <vise_game_ui.hpp>
#include <vise_natives.hpp>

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
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

#ifndef PHONE_DND_VERSION
#define PHONE_DND_VERSION "0.2.2"
#endif

constexpr uintptr_t kMinValidPtr = 0x10000u;
constexpr uintptr_t kMaxUserPtr  = 0x00007FFFFFFEFFFFull;

// Verified 1.0.2.1 phone home live-tile update RVAs & prologues (VISE core/src/game_ui.cpp).
constexpr uintptr_t kRvaHudLock1021            = 0x00004B40u;
constexpr uintptr_t kRvaHudUnlock1021          = 0x04D9DAB0u;
constexpr uintptr_t kRvaPhoneLockObject1021    = 0x0AAD44E0u;
constexpr uintptr_t kRvaPhoneFieldImpl1021     = 0x01517F10u;
constexpr uintptr_t kRvaPhoneBindingTable1021  = 0x09E24948u;
constexpr uintptr_t kRvaPhoneResolveBind1021   = 0x01540FD0u;

constexpr uint32_t kPhoneNameHome        = 0x5AF9E133u;
constexpr uint32_t kPhoneClassHome       = 0x910D6A0Fu;
constexpr uint32_t kPhoneClassWrapper    = 0x3300F2B0u;
constexpr uint32_t kPhoneClassGridItem   = 0x5E564F80u;
constexpr uint64_t kVmHeaderPtrMask      = 0x00FFFFFFFFFFFFFFull; // RAGE9 GC high-byte tag mask
constexpr uint32_t kDndLiveLabelOffHash  = 0x50444E30u; // "PDN0" custom text_set hash ("Do Not Disturb")
constexpr uint32_t kDndLiveLabelOnHash   = 0x50444E31u; // "PDN1" custom text_set hash ("Do Not Disturb: ON")

constexpr std::array<uint8_t, 15> kProloguePhoneLock1021 = {
    0x41u, 0x57u, 0x41u, 0x56u, 0x56u, 0x57u, 0x55u, 0x53u,
    0x48u, 0x83u, 0xECu, 0x28u, 0x8Bu, 0x69u, 0x1Cu,
};
constexpr std::array<uint8_t, 16> kProloguePhoneUnlock1021 = {
    0x48u, 0x8Bu, 0x01u, 0xFFu, 0x49u, 0x10u, 0x75u, 0x2Au,
    0x49u, 0xB8u, 0x00u, 0x00u, 0x00u, 0x00u, 0xFFu, 0xFFu,
};
constexpr std::array<uint8_t, 11> kProloguePhoneFieldImpl1021 = {
    0x56u, 0x57u, 0x53u, 0x48u, 0x83u, 0xECu, 0x30u, 0x48u,
    0x89u, 0xCEu, 0xE8u,
};
constexpr std::array<uint8_t, 20> kProloguePhoneAppendedImpl1021 = {
    0x56u, 0x57u, 0x53u, 0x48u, 0x83u, 0xECu, 0x60u, 0x48u,
    0x8Du, 0x54u, 0x24u, 0x20u, 0x48u, 0xC7u, 0x02u, 0x00u,
    0x00u, 0x00u, 0x00u, 0xE8u,
};
constexpr std::array<uint8_t, 15> kProloguePhoneResolveBind1021 = {
    0x56u, 0x48u, 0x83u, 0xECu, 0x30u, 0x85u, 0xC9u, 0x0Fu,
    0x84u, 0x8Du, 0x00u, 0x00u, 0x00u, 0x89u, 0xCEu,
};

// Binary-verified 1.0.2.1 prologues (docs/re-deep/* & VISE core/src/game_ui.cpp).
constexpr std::array<uint8_t, 15> kPrologueHudPost1021 = {
    0x56u, 0x57u, 0x55u, 0x53u, 0x48u, 0x83u, 0xECu, 0x38u,
    0x4Cu, 0x89u, 0xC6u, 0x45u, 0x8Bu, 0x40u, 0x34u,
};
constexpr std::array<uint8_t, 16> kPrologueGetNextSocialPost1021 = {
    0x56u, 0x57u, 0x48u, 0x83u, 0xECu, 0x38u, 0x83u, 0x79u,
    0x10u, 0x00u, 0x48u, 0x89u, 0xCEu, 0x78u, 0x3Bu, 0x48u,
};
constexpr std::array<uint8_t, 16> kPrologueGetNextNewsItem1021 = {
    0x56u, 0x57u, 0x53u, 0x48u, 0x83u, 0xECu, 0x40u, 0x83u,
    0x79u, 0x10u, 0x00u, 0x48u, 0x89u, 0xCEu, 0x78u, 0x4Eu,
};
constexpr std::array<uint8_t, 20> kPrologueHudVisUpdate1021 = {
    0x41u, 0x56u, 0x56u, 0x57u, 0x53u, 0x48u, 0x83u, 0xECu,
    0x28u, 0x44u, 0x89u, 0xC3u, 0x48u, 0x89u, 0xD6u, 0x48u,
    0x89u, 0xCFu, 0x80u, 0xF3u,
};

// RAGE script native call context (verified in VISE 1.0.2.1 RE docs & game_ui.cpp).
struct RageNativeCtx {
    uint64_t* args;      // +0x00
    uint64_t* returns;   // +0x08
    int32_t   arg_count; // +0x10 (< 0 means metadata query — always pass through!)
};

using HudPostFn      = uint32_t (*)(void* manager, uint32_t msg_type, void* message);
using HudVisUpdateFn = void (*)(uint8_t* node, void* ctx, bool recurse);
using RageNativeFn   = void (*)(RageNativeCtx* ctx);
using UiFieldImplFn  = void (*)(void* field);

// ---------------------------------------------------------------------------
// Lock-free atomic runtime state read from game detours on any thread
// ---------------------------------------------------------------------------
std::atomic<bool>     g_enabled{false};
std::atomic<bool>     g_silence_texts{true};
std::atomic<bool>     g_silence_calls{true};
std::atomic<bool>     g_silence_snapmatic{true};
std::atomic<bool>     g_silence_world_feeds{true};
std::atomic<bool>     g_silence_audio{true};
std::atomic<bool>     g_suppress_prompts{true};
std::atomic<bool>     g_diag_trace{false};
std::atomic<bool>     g_phone_is_open{false};
std::atomic<uint32_t> g_hook_count{0u};
std::atomic<uint64_t> g_suppressed_count{0u};
std::atomic<uint64_t> g_social_polls_paused{0u};
std::atomic<uintptr_t> g_image_base{0u};

constexpr std::size_t kMaxExtraIds = 32u;
std::atomic<uint32_t> g_hidden_vis_count{0u};
std::array<std::atomic<int32_t>, kMaxExtraIds>  g_hidden_vis_nodes{};
std::atomic<uint32_t> g_extra_bank_count{0u};
std::array<std::atomic<uint32_t>, kMaxExtraIds> g_extra_banks{};
std::atomic<uint32_t> g_extra_cue_count{0u};
std::array<std::atomic<uint32_t>, kMaxExtraIds> g_extra_cues{};

// Lock-free tracking of audio soundbank handles and sound handles.
constexpr std::size_t kAudioTableSize = 128u;
struct BankTrackEntry {
    std::atomic<int32_t>  handle{-1};
    std::atomic<uint32_t> bank_hash{0u};
};
struct SoundTrackEntry {
    std::atomic<int32_t>  handle{-1};
    std::atomic<uint32_t> bank_hash{0u};
    std::atomic<uint32_t> cue_hash{0u};
};
std::array<BankTrackEntry, kAudioTableSize>  g_bank_table{};
std::array<SoundTrackEntry, kAudioTableSize> g_sound_table{};
std::atomic<uint32_t> g_bank_write_idx{0u};
std::atomic<uint32_t> g_sound_write_idx{0u};

// Lock-free queues from detours -> script tick for safe native invocations.
constexpr std::size_t kQueueCap = 64u;
struct PendingQueue32 {
    std::array<std::atomic<uint32_t>, kQueueCap> items{};
    std::atomic<uint32_t> head{0u};
    std::atomic<uint32_t> tail{0u};

    void push(uint32_t value) noexcept
    {
        if (value == 0u)
            return;
        const uint32_t idx = tail.fetch_add(1u, std::memory_order_acq_rel) % kQueueCap;
        items[idx].store(value, std::memory_order_release);
    }

    bool pop(uint32_t& out) noexcept
    {
        uint32_t h = head.load(std::memory_order_acquire);
        const uint32_t t = tail.load(std::memory_order_acquire);
        if (h == t)
            return false;
        if (t - h > kQueueCap)
            h = t - static_cast<uint32_t>(kQueueCap);
        out = items[h % kQueueCap].exchange(0u, std::memory_order_acq_rel);
        head.store(h + 1u, std::memory_order_release);
        return out != 0u;
    }
};

PendingQueue32 g_pending_clear_hud_msgs{};
PendingQueue32 g_pending_hide_prompts{};
std::atomic<bool> g_stop_active_phone_audio_requested{false};

// Lock-free diagnostic trace ring buffer (flushed to phone_dnd_diag.log on script tick / dump).
enum class TraceKind : uint8_t {
    None = 0,
    HudPost = 1,
    FeedGetter = 2,
    SoundbankCreate = 3,
    SoundCreate = 4,
    SoundPlay = 5,
    NotifListAppend = 6,
    PromptAttr = 7,
    SocialDelivery = 8,
};

struct TraceEvent {
    std::atomic<uint32_t> seq{0u};
    TraceKind kind = TraceKind::None;
    uint8_t suppressed = 0u;
    uint32_t a = 0u;
    uint32_t b = 0u;
    uint32_t c = 0u;
    uint32_t d = 0u;
};

constexpr std::size_t kTraceCap = 256u;
std::array<TraceEvent, kTraceCap> g_trace_ring{};
std::atomic<uint32_t> g_trace_write_seq{0u};
uint32_t g_trace_read_seq = 0u;

void record_trace(TraceKind kind, bool suppressed, uint32_t a, uint32_t b, uint32_t c,
                  uint32_t d = 0u) noexcept
{
    if (!g_diag_trace.load(std::memory_order_relaxed))
        return;
    const uint32_t seq = g_trace_write_seq.fetch_add(1u, std::memory_order_acq_rel) + 1u;
    TraceEvent& slot = g_trace_ring[(seq - 1u) % kTraceCap];
    slot.seq.store(0u, std::memory_order_release);
    slot.kind = kind;
    slot.suppressed = suppressed ? 1u : 0u;
    slot.a = a;
    slot.b = b;
    slot.c = c;
    slot.d = d;
    slot.seq.store(seq, std::memory_order_release);
}

// Original function trampolines.
HudPostFn      g_orig_hud_post = nullptr;
HudVisUpdateFn g_orig_hud_vis_update = nullptr;
RageNativeFn   g_orig_get_ui_feed = nullptr;
RageNativeFn   g_orig_get_prog_notifs = nullptr;
RageNativeFn   g_orig_get_prog_activity = nullptr;
RageNativeFn   g_orig_get_prog_mission = nullptr;
RageNativeFn   g_orig_get_prog_pickups = nullptr;
RageNativeFn   g_orig_get_prog_skills = nullptr;
RageNativeFn   g_orig_prompt_set_attr = nullptr;
RageNativeFn   g_orig_array_appended = nullptr;
RageNativeFn   g_orig_array_added_at = nullptr;
RageNativeFn   g_orig_array_all_changed = nullptr;
UiFieldImplFn  g_orig_phone_appended_impl = nullptr;
UiFieldImplFn  g_orig_phone_field_impl = nullptr;
RageNativeFn   g_orig_soundbank_create = nullptr;
RageNativeFn   g_orig_sound_create = nullptr;
RageNativeFn   g_orig_sound_play = nullptr;
RageNativeFn   g_orig_next_social_post = nullptr;
RageNativeFn   g_orig_next_news_item = nullptr;

bool valid_ptr(const void* ptr) noexcept
{
    const auto addr = reinterpret_cast<uintptr_t>(ptr);
    return addr >= kMinValidPtr && addr < kMaxUserPtr;
}

bool valid_aligned_ptr(const void* ptr) noexcept
{
    const auto addr = reinterpret_cast<uintptr_t>(ptr);
    return addr >= kMinValidPtr && addr < kMaxUserPtr && (addr & 0x7u) == 0u;
}

bool is_extra_bank_muted(uint32_t bank_hash) noexcept
{
    const uint32_t n = std::min<uint32_t>(g_extra_bank_count.load(std::memory_order_acquire),
                                          static_cast<uint32_t>(kMaxExtraIds));
    for (uint32_t i = 0u; i < n; ++i) {
        if (g_extra_banks[i].load(std::memory_order_relaxed) == bank_hash)
            return true;
    }
    return false;
}

bool is_extra_cue_muted(uint32_t cue_hash) noexcept
{
    const uint32_t n = std::min<uint32_t>(g_extra_cue_count.load(std::memory_order_acquire),
                                          static_cast<uint32_t>(kMaxExtraIds));
    for (uint32_t i = 0u; i < n; ++i) {
        if (g_extra_cues[i].load(std::memory_order_relaxed) == cue_hash)
            return true;
    }
    return false;
}

bool is_vis_node_hidden_fast(int32_t component_id) noexcept
{
    if (!g_enabled.load(std::memory_order_relaxed) || component_id <= 0)
        return false;
    if (component_id == phone_dnd::kHudVisNodeSimpleNotifications &&
        (g_silence_texts.load(std::memory_order_relaxed) ||
         g_silence_calls.load(std::memory_order_relaxed))) {
        return true;
    }
    const uint32_t n = std::min<uint32_t>(g_hidden_vis_count.load(std::memory_order_acquire),
                                          static_cast<uint32_t>(kMaxExtraIds));
    for (uint32_t i = 0u; i < n; ++i) {
        if (g_hidden_vis_nodes[i].load(std::memory_order_relaxed) == component_id)
            return true;
    }
    return false;
}

bool should_suppress_hud_msg_fast(uint32_t msg_type) noexcept
{
    if (!g_enabled.load(std::memory_order_relaxed))
        return false;
    switch (msg_type) {
    case 12u:
        return g_silence_texts.load(std::memory_order_relaxed) ||
               g_silence_snapmatic.load(std::memory_order_relaxed) ||
               g_silence_world_feeds.load(std::memory_order_relaxed);
    case 11u:
        return g_silence_snapmatic.load(std::memory_order_relaxed) ||
               g_silence_world_feeds.load(std::memory_order_relaxed);
    case 3u:
    case 6u:
    case 8u:
        return g_silence_world_feeds.load(std::memory_order_relaxed);
    default:
        // Never suppress gameplay tips (4), banners (0), big titles (1), or choice bands (7).
        return false;
    }
}

bool should_suppress_sound_fast(uint32_t bank_hash, uint32_t cue_hash) noexcept
{
    if (!g_enabled.load(std::memory_order_relaxed) ||
        !g_silence_audio.load(std::memory_order_relaxed)) {
        return false;
    }
    if (cue_hash == phone_dnd::kCuePhoneNotification ||
        cue_hash == phone_dnd::kCuePhoneRing ||
        (cue_hash != 0u && is_extra_cue_muted(cue_hash))) {
        return true;
    }
    const bool is_phone_bank =
        (bank_hash == phone_dnd::kSoundbankPhoneDefault) ||
        (bank_hash != 0u && is_extra_bank_muted(bank_hash));
    if (!is_phone_bank)
        return false;
    return !g_phone_is_open.load(std::memory_order_relaxed);
}

void track_bank_handle(int32_t handle, uint32_t bank_hash) noexcept
{
    if (handle < 0 || bank_hash == 0u)
        return;
    for (auto& e : g_bank_table) {
        if (e.handle.load(std::memory_order_relaxed) == handle) {
            e.bank_hash.store(bank_hash, std::memory_order_release);
            return;
        }
    }
    const uint32_t idx = g_bank_write_idx.fetch_add(1u, std::memory_order_relaxed) % kAudioTableSize;
    g_bank_table[idx].bank_hash.store(bank_hash, std::memory_order_relaxed);
    g_bank_table[idx].handle.store(handle, std::memory_order_release);
}

uint32_t lookup_bank_hash(int32_t handle) noexcept
{
    if (handle < 0)
        return 0u;
    for (const auto& e : g_bank_table) {
        if (e.handle.load(std::memory_order_acquire) == handle)
            return e.bank_hash.load(std::memory_order_relaxed);
    }
    return 0u;
}

void track_sound_handle(int32_t sound_handle, uint32_t bank_hash, uint32_t cue_hash) noexcept
{
    if (sound_handle < 0)
        return;
    for (auto& e : g_sound_table) {
        if (e.handle.load(std::memory_order_relaxed) == sound_handle) {
            e.bank_hash.store(bank_hash, std::memory_order_relaxed);
            e.cue_hash.store(cue_hash, std::memory_order_release);
            return;
        }
    }
    const uint32_t idx = g_sound_write_idx.fetch_add(1u, std::memory_order_relaxed) % kAudioTableSize;
    g_sound_table[idx].bank_hash.store(bank_hash, std::memory_order_relaxed);
    g_sound_table[idx].cue_hash.store(cue_hash, std::memory_order_relaxed);
    g_sound_table[idx].handle.store(sound_handle, std::memory_order_release);
}

bool lookup_sound_info(int32_t sound_handle, uint32_t& out_bank, uint32_t& out_cue) noexcept
{
    if (sound_handle < 0)
        return false;
    for (const auto& e : g_sound_table) {
        if (e.handle.load(std::memory_order_acquire) == sound_handle) {
            out_bank = e.bank_hash.load(std::memory_order_relaxed);
            out_cue = e.cue_hash.load(std::memory_order_relaxed);
            return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// SEH-guarded memory helpers for detours
// ---------------------------------------------------------------------------
#ifdef _WIN32
bool read_hud_message_meta_seh(void* message, uint32_t& out_category, float& out_seconds) noexcept
{
    if (!valid_aligned_ptr(message))
        return false;
    __try {
        const auto* bytes = static_cast<const uint8_t*>(message);
        std::memcpy(&out_category, bytes + 0x34u, sizeof(out_category));
        std::memcpy(&out_seconds, bytes + 0x4Cu, sizeof(out_seconds));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void prepare_hud_message_refusal_seh(void* message) noexcept
{
    if (!valid_aligned_ptr(message))
        return;
    __try {
        auto* bytes = static_cast<uint8_t*>(message);
        const uint32_t zero = 0u;
        const uint32_t refused_type = 2u; // Type 2 is filter-refused & freed cleanly by hud.post
        std::memcpy(bytes + 0x3Cu, &zero, sizeof(zero));         // rec_sound_a
        std::memcpy(bytes + 0x40u, &zero, sizeof(zero));         // rec_sound_b
        std::memcpy(bytes + 0x48u, &refused_type, sizeof(refused_type)); // rec_type
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

bool is_ui_notifications_provider_at_offset_seh(uint64_t field_addr, uint64_t field_offset) noexcept
{
    if (field_addr < kMinValidPtr + field_offset || field_addr >= kMaxUserPtr)
        return false;
    const uint64_t provider = field_addr - field_offset;
    if ((provider & 0x7u) != 0u)
        return false;
    __try {
        uint64_t klass = 0u;
        std::memcpy(&klass, reinterpret_cast<const void*>(static_cast<uintptr_t>(provider)),
                    sizeof(klass));
        klass &= kVmHeaderPtrMask;
        if (klass < kMinValidPtr || klass >= kMaxUserPtr || (klass & 0x7u) != 0u)
            return false;
        uint32_t class_hash = 0u;
        std::memcpy(&class_hash,
                    reinterpret_cast<const void*>(static_cast<uintptr_t>(klass + 0x18u)),
                    sizeof(class_hash));
        return class_hash == phone_dnd::kUiNotificationsProviderClass;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool is_ui_notifications_provider_list_field_seh(uint64_t field_addr) noexcept
{
    return is_ui_notifications_provider_at_offset_seh(field_addr,
                                                      phone_dnd::kUiNotificationsListOffset);
}

bool suppress_ui_notifications_bool_field_seh(uint64_t field_addr) noexcept
{
    // UiNotificationsDataProvider (0x16978FA7) boolean visibility fields:
    //   +0x0E _showCaption, +0x20 _showIncomingTypingIndicator, +0x22 _hasNotifications
    constexpr uint64_t kOffsets[3] = {0x22u, 0x0Eu, 0x20u};
    for (uint64_t off : kOffsets) {
        if (!is_ui_notifications_provider_at_offset_seh(field_addr, off))
            continue;
        __try {
            const uint8_t zero = 0u;
            std::memcpy(reinterpret_cast<void*>(static_cast<uintptr_t>(field_addr)), &zero, 1u);
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }
    return false;
}

bool read_and_hide_vis_node_seh(uint8_t* node) noexcept
{
    if (!valid_aligned_ptr(node))
        return false;
    __try {
        int32_t comp_id = -1;
        std::memcpy(&comp_id, node + 0x0Cu, sizeof(comp_id));
        if (!is_vis_node_hidden_fast(comp_id))
            return false;
        const uint32_t hidden_state = 0x2u;
        std::memcpy(node + 0x04u, &hidden_state, sizeof(hidden_state));
        // Also propagate hidden state to direct children if this is a container node.
        uint64_t children_ptr = 0u;
        uint16_t child_count = 0u;
        std::memcpy(&children_ptr, node + 0x20u, sizeof(children_ptr));
        std::memcpy(&child_count, node + 0x28u, sizeof(child_count));
        if (children_ptr >= kMinValidPtr && children_ptr < kMaxUserPtr &&
            (children_ptr & 0x7u) == 0u && child_count > 0u && child_count <= 64u) {
            for (uint16_t i = 0u; i < child_count; ++i) {
                uint64_t child = 0u;
                std::memcpy(&child,
                            reinterpret_cast<const void*>(
                                static_cast<uintptr_t>(children_ptr + static_cast<uint64_t>(i) * 8u)),
                            sizeof(child));
                if (child >= kMinValidPtr && child < kMaxUserPtr && (child & 0x7u) == 0u) {
                    std::memcpy(reinterpret_cast<void*>(static_cast<uintptr_t>(child + 0x04u)),
                                &hidden_state, sizeof(hidden_state));
                }
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool read_native_ctx_safe_seh(RageNativeCtx* ctx, int32_t& out_argc,
                              uint64_t* out_args, int32_t max_args) noexcept
{
    if (!valid_aligned_ptr(ctx))
        return false;
    __try {
        out_argc = ctx->arg_count;
        if (out_argc < 0)
            return true;
        if (out_argc > 0 && valid_aligned_ptr(ctx->args)) {
            const int32_t n = std::min(out_argc, max_args);
            for (int32_t i = 0; i < n; ++i)
                out_args[i] = ctx->args[i];
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool read_native_return_u64_seh(RageNativeCtx* ctx, uint64_t& out_val) noexcept
{
    if (!valid_aligned_ptr(ctx))
        return false;
    __try {
        if (!valid_aligned_ptr(ctx->returns))
            return false;
        out_val = ctx->returns[0];
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool write_native_return_u64_seh(RageNativeCtx* ctx, uint64_t val) noexcept
{
    if (!valid_aligned_ptr(ctx))
        return false;
    __try {
        if (!valid_aligned_ptr(ctx->returns))
            return false;
        ctx->returns[0] = val;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool read_code_prefix_seh(uintptr_t addr, std::array<uint8_t, 16>& out) noexcept
{
    if (addr < kMinValidPtr || addr >= kMaxUserPtr)
        return false;
    __try {
        std::memcpy(out.data(), reinterpret_cast<const void*>(addr), out.size());
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

int32_t snapshot_active_vis_nodes_seh(uintptr_t base,
                                      int32_t* out_ids,
                                      uint32_t* out_states,
                                      int32_t max_count) noexcept
{
    if (base == 0u || !out_ids || !out_states || max_count <= 0)
        return -1;
    __try {
        uintptr_t mgr = 0u;
        std::memcpy(&mgr,
                    reinterpret_cast<const void*>(base + phone_dnd::kRvaHudVisTreeGlobal1021),
                    sizeof(mgr));
        if (mgr < kMinValidPtr || mgr >= kMaxUserPtr || (mgr & 0x7u) != 0u)
            return -1;
        int32_t count = 0;
        for (int32_t slot = 0; slot < 125 && count < max_count; ++slot) {
            uintptr_t node = 0u;
            std::memcpy(&node,
                        reinterpret_cast<const void*>(mgr + 0x20u + static_cast<uintptr_t>(slot) * 8u),
                        sizeof(node));
            if (node < kMinValidPtr || node >= kMaxUserPtr || (node & 0x7u) != 0u)
                continue;
            uint32_t eval_state = 0u;
            int32_t comp_id = -1;
            std::memcpy(&eval_state, reinterpret_cast<const void*>(node + 0x04u), sizeof(eval_state));
            std::memcpy(&comp_id, reinterpret_cast<const void*>(node + 0x0Cu), sizeof(comp_id));
            if ((eval_state & 0x0Au) == 0u && eval_state != 0u) {
                out_ids[count] = comp_id;
                out_states[count] = eval_state;
                ++count;
            }
        }
        return count;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -2;
    }
}

bool verify_bytes_seh(uintptr_t addr, const uint8_t* expected, std::size_t len) noexcept
{
    if (addr < kMinValidPtr || addr >= kMaxUserPtr || !expected || len == 0u)
        return false;
    __try {
        return std::memcmp(reinterpret_cast<const void*>(addr), expected, len) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Clancy/Tequila's CLANCY_SPIN_FIX patches the entry of hud.lock (0x4B40) with
// a jump trampoline (E9 rel32 / FF 25 / 48 B8). Accept either the stock prologue
// or a valid jump trampoline on 0x4B40 while still strictly verifying unlock,
// field_impl, and resolve_binding.
bool verify_lock_entry_seh(uintptr_t addr) noexcept
{
    if (addr < kMinValidPtr || addr >= kMaxUserPtr)
        return false;
    __try {
        const auto* b = reinterpret_cast<const uint8_t*>(addr);
        if (std::memcmp(b, kProloguePhoneLock1021.data(), kProloguePhoneLock1021.size()) == 0)
            return true;
        if (b[0] == 0xE9u || (b[0] == 0xFFu && b[1] == 0x25u) ||
            (b[0] == 0x48u && b[1] == 0xB8u)) {
            return true;
        }
        return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Live in-place update of our phone home tile's icon texture (+0x08), pulse (+0x12),
// and (if currently focused) the bottom pill label (+0x44/+0x48) while the phone is open.
// Returns: 1 = updated, 0 = tile not found, -1 = symbol check failed, -2 = home not found, -3 = fault.
int update_live_phone_tile_visual_seh(uintptr_t base,
                                      uint32_t app_id,
                                      uint64_t new_icon_key,
                                      uint32_t live_pill_label_hash,
                                      bool trigger_pulse) noexcept
{
    if (base == 0u || app_id == 0u || new_icon_key == 0u)
        return -1;
    const bool have_field_tramp = (g_orig_phone_field_impl != nullptr);
    if (!verify_lock_entry_seh(base + kRvaHudLock1021) ||
        !verify_bytes_seh(base + kRvaHudUnlock1021, kProloguePhoneUnlock1021.data(),
                          kProloguePhoneUnlock1021.size()) ||
        (!have_field_tramp &&
         !verify_bytes_seh(base + kRvaPhoneFieldImpl1021, kProloguePhoneFieldImpl1021.data(),
                           kProloguePhoneFieldImpl1021.size())) ||
        !verify_bytes_seh(base + kRvaPhoneResolveBind1021, kProloguePhoneResolveBind1021.data(),
                          kProloguePhoneResolveBind1021.size())) {
        return -1;
    }

    using LockFn = void (*)(void*);
    using ResolveFn = void* (*)(uint32_t);
    using FieldNotifyFn = void (*)(void*);
    const auto lock_fn = reinterpret_cast<LockFn>(base + kRvaHudLock1021);
    const auto unlock_fn = reinterpret_cast<LockFn>(base + kRvaHudUnlock1021);
    auto* const lock_obj = reinterpret_cast<void*>(base + kRvaPhoneLockObject1021);
    const auto resolve_fn = reinterpret_cast<ResolveFn>(base + kRvaPhoneResolveBind1021);
    const auto field_notify_fn =
        have_field_tramp ? g_orig_phone_field_impl
                         : reinterpret_cast<FieldNotifyFn>(base + kRvaPhoneFieldImpl1021);

    bool locked = false;
    int result = -2;
    __try {
        lock_fn(lock_obj);
        locked = true;

        // 1. Resolve live UiHomeScreenApp object from the binding name table.
        const uintptr_t registry = base + kRvaPhoneBindingTable1021;
        uint32_t groups = 0u;
        uint64_t storage = 0u;
        std::memcpy(&groups, reinterpret_cast<const void*>(registry), sizeof(groups));
        std::memcpy(&storage, reinterpret_cast<const void*>(registry + 8u), sizeof(storage));
        uint64_t home_obj = 0u;
        if (groups > 0u && groups <= 4096u && (groups & (groups - 1u)) == 0u &&
            storage >= kMinValidPtr && storage < kMaxUserPtr) {
            uint32_t hash = kPhoneNameHome;
            hash = (hash ^ (hash >> 16u)) * 0x85EBCA6Bu;
            hash = (hash ^ (hash >> 13u)) * 0xC2B2AE35u;
            hash ^= hash >> 16u;
            for (uint32_t probe = 0u; probe < groups && home_obj == 0u; ++probe) {
                const uint32_t index = ((hash >> 7u) + probe) & (groups - 1u);
                const uint64_t group = storage + static_cast<uint64_t>(index) * 0x190u;
                bool has_empty = false;
                for (uint32_t slot = 0u; slot < 16u; ++slot) {
                    uint8_t control = 0u;
                    std::memcpy(&control,
                                reinterpret_cast<const void*>(static_cast<uintptr_t>(group + slot)),
                                1u);
                    if (control == 0x80u)
                        has_empty = true;
                    if (control != (hash & 0x7Fu))
                        continue;
                    const uint64_t entry = group + 0x10u + static_cast<uint64_t>(slot) * 0x18u;
                    uint32_t key = 0u;
                    std::memcpy(&key, reinterpret_cast<const void*>(static_cast<uintptr_t>(entry)),
                                sizeof(key));
                    if (key != kPhoneNameHome)
                        continue;
                    uint64_t binding = 0u;
                    std::memcpy(&binding,
                                reinterpret_cast<const void*>(static_cast<uintptr_t>(entry + 8u)),
                                sizeof(binding));
                    if (binding < kMinValidPtr || binding >= kMaxUserPtr)
                        break;
                    uint32_t handle = 0u;
                    uint32_t class_id = 0u;
                    std::memcpy(&handle,
                                reinterpret_cast<const void*>(static_cast<uintptr_t>(binding + 0x4C0u)),
                                sizeof(handle));
                    std::memcpy(&class_id,
                                reinterpret_cast<const void*>(static_cast<uintptr_t>(binding + 0x4C8u)),
                                sizeof(class_id));
                    if ((handle & 0x8000000Fu) == 0x80000002u && class_id == kPhoneClassHome) {
                        const auto obj = reinterpret_cast<uint64_t>(resolve_fn(handle));
                        if (obj >= kMinValidPtr && obj < kMaxUserPtr && (obj & 0x7u) == 0u) {
                            uint64_t klass = 0u;
                            uint32_t obj_type = 0u;
                            std::memcpy(&klass,
                                        reinterpret_cast<const void*>(static_cast<uintptr_t>(obj)),
                                        sizeof(klass));
                            klass &= kVmHeaderPtrMask;
                            if (klass >= kMinValidPtr && klass < kMaxUserPtr && (klass & 0x7u) == 0u) {
                                std::memcpy(&obj_type,
                                            reinterpret_cast<const void*>(static_cast<uintptr_t>(klass + 0x18u)),
                                            sizeof(obj_type));
                                if (obj_type == kPhoneClassHome)
                                    home_obj = obj;
                            }
                        }
                    }
                    break;
                }
                if (has_empty)
                    break;
            }
        }

        // 2. Walk the home grid list (+0x28 default, +0x30 alternate) and update our tile.
        if (home_obj != 0u) {
            result = 0;
            const uint64_t home = home_obj + 8u;
            const uint64_t grid_offsets[2] = {0x28u, 0x30u};
            for (uint64_t goff : grid_offsets) {
                uint64_t list = 0u;
                std::memcpy(&list,
                            reinterpret_cast<const void*>(static_cast<uintptr_t>(home + goff)),
                            sizeof(list));
                if (list < kMinValidPtr || list >= kMaxUserPtr || (list & 0x7u) != 0u)
                    continue;
                uint64_t arr = 0u;
                uint32_t count = 0u;
                std::memcpy(&arr,
                            reinterpret_cast<const void*>(static_cast<uintptr_t>(list + 8u)),
                            sizeof(arr));
                std::memcpy(&count,
                            reinterpret_cast<const void*>(static_cast<uintptr_t>(list + 0x10u)),
                            sizeof(count));
                if (arr < kMinValidPtr || arr >= kMaxUserPtr || (arr & 0x7u) != 0u ||
                    count == 0u || count > 64u) {
                    continue;
                }
                uint32_t arr_len = 0u;
                std::memcpy(&arr_len,
                            reinterpret_cast<const void*>(static_cast<uintptr_t>(arr + 8u)),
                            sizeof(arr_len));
                if (arr_len < count || arr_len > 64u)
                    continue;

                for (uint32_t i = 0u; i < count; ++i) {
                    uint64_t wrapper = 0u;
                    std::memcpy(&wrapper,
                                reinterpret_cast<const void*>(static_cast<uintptr_t>(arr + 0x28u + static_cast<uint64_t>(i) * 8u)),
                                sizeof(wrapper));
                    if (wrapper < kMinValidPtr || wrapper >= kMaxUserPtr || (wrapper & 0x7u) != 0u)
                        continue;
                    uint64_t wklass = 0u;
                    uint32_t wtype = 0u;
                    std::memcpy(&wklass,
                                reinterpret_cast<const void*>(static_cast<uintptr_t>(wrapper)),
                                sizeof(wklass));
                    wklass &= kVmHeaderPtrMask;
                    if (wklass < kMinValidPtr || wklass >= kMaxUserPtr || (wklass & 0x7u) != 0u)
                        continue;
                    std::memcpy(&wtype,
                                reinterpret_cast<const void*>(static_cast<uintptr_t>(wklass + 0x18u)),
                                sizeof(wtype));
                    if (wtype != kPhoneClassWrapper)
                        continue;

                    uint64_t item = 0u;
                    std::memcpy(&item,
                                reinterpret_cast<const void*>(static_cast<uintptr_t>(wrapper + 8u)),
                                sizeof(item));
                    if (item < kMinValidPtr || item >= kMaxUserPtr || (item & 0x7u) != 0u)
                        continue;
                    uint64_t iklass = 0u;
                    uint32_t itype = 0u;
                    std::memcpy(&iklass,
                                reinterpret_cast<const void*>(static_cast<uintptr_t>(item)),
                                sizeof(iklass));
                    iklass &= kVmHeaderPtrMask;
                    if (iklass < kMinValidPtr || iklass >= kMaxUserPtr || (iklass & 0x7u) != 0u)
                        continue;
                    std::memcpy(&itype,
                                reinterpret_cast<const void*>(static_cast<uintptr_t>(iklass + 0x18u)),
                                sizeof(itype));
                    if (itype != kPhoneClassGridItem)
                        continue;

                    const uint64_t field = item + 8u;
                    uint32_t tile_id = 0u;
                    std::memcpy(&tile_id,
                                reinterpret_cast<const void*>(static_cast<uintptr_t>(field)),
                                sizeof(tile_id));
                    if (tile_id != app_id)
                        continue;

                    // Read previous tile label hash before updating so we can tell if our
                    // tile currently owns the bottom pill.
                    uint32_t prev_tile_label = 0u;
                    std::memcpy(&prev_tile_label,
                                reinterpret_cast<const void*>(static_cast<uintptr_t>(field + 0x04u)),
                                sizeof(prev_tile_label));

                    // Swap _appTiledTextureId (+0x08), label (+0x04), keep dot off (+0x10 = 0),
                    // and optionally pulse (+0x12).
                    const uint8_t dot_off = 0u;
                    const uint8_t pulse_val = trigger_pulse ? 1u : 0u;
                    if (live_pill_label_hash != 0u) {
                        std::memcpy(reinterpret_cast<void*>(static_cast<uintptr_t>(field + 0x04u)),
                                    &live_pill_label_hash, sizeof(live_pill_label_hash));
                    }
                    std::memcpy(reinterpret_cast<void*>(static_cast<uintptr_t>(field + 0x08u)),
                                &new_icon_key, sizeof(new_icon_key));
                    std::memcpy(reinterpret_cast<void*>(static_cast<uintptr_t>(field + 0x10u)),
                                &dot_off, sizeof(dot_off));
                    std::memcpy(reinterpret_cast<void*>(static_cast<uintptr_t>(field + 0x12u)),
                                &pulse_val, sizeof(pulse_val));

                    if (live_pill_label_hash != 0u)
                        field_notify_fn(reinterpret_cast<void*>(static_cast<uintptr_t>(field + 0x04u)));
                    field_notify_fn(reinterpret_cast<void*>(static_cast<uintptr_t>(field + 0x08u)));
                    field_notify_fn(reinterpret_cast<void*>(static_cast<uintptr_t>(field + 0x10u)));
                    if (trigger_pulse)
                        field_notify_fn(reinterpret_cast<void*>(static_cast<uintptr_t>(field + 0x12u)));

                    // Update bottom pill text & narration immediately if our tile currently has focus.
                    if (live_pill_label_hash != 0u) {
                        uint32_t cur_pill = 0u;
                        std::memcpy(&cur_pill,
                                    reinterpret_cast<const void*>(static_cast<uintptr_t>(home + 0x44u)),
                                    sizeof(cur_pill));
                        if (cur_pill == prev_tile_label || cur_pill == kDndLiveLabelOffHash ||
                            cur_pill == kDndLiveLabelOnHash) {
                            std::memcpy(reinterpret_cast<void*>(static_cast<uintptr_t>(home + 0x44u)),
                                        &live_pill_label_hash, sizeof(live_pill_label_hash));
                            std::memcpy(reinterpret_cast<void*>(static_cast<uintptr_t>(home + 0x48u)),
                                        &live_pill_label_hash, sizeof(live_pill_label_hash));
                            field_notify_fn(reinterpret_cast<void*>(static_cast<uintptr_t>(home + 0x44u)));
                            field_notify_fn(reinterpret_cast<void*>(static_cast<uintptr_t>(home + 0x48u)));
                        }
                    }
                    result = 1;
                    break;
                }
                if (result == 1)
                    break;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        result = -3;
    }

    if (locked) {
        __try {
            unlock_fn(lock_obj);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }
    return result;
}
#endif

// ---------------------------------------------------------------------------
// 1.0.2.1 Detour Implementations
// ---------------------------------------------------------------------------
#ifdef _WIN32
uint32_t hud_post_detour(void* manager, uint32_t msg_type, void* message) noexcept
{
    uint32_t category = 0u;
    float seconds = 0.0f;
    (void)read_hud_message_meta_seh(message, category, seconds);

    const bool suppress = should_suppress_hud_msg_fast(msg_type);
    uint32_t post_type = msg_type;
    if (suppress) {
        // Route through hud.post's built-in type-2 filter refusal so the engine
        // drops and frees the heap-allocated record cleanly with ZERO rendered frames,
        // ZERO pop-in/exit flash, and ZERO audio.
        prepare_hud_message_refusal_seh(message);
        post_type = 2u;
    }

    const uint32_t id = g_orig_hud_post ? g_orig_hud_post(manager, post_type, message) : 0u;
    if (suppress) {
        if (id != 0u)
            g_pending_clear_hud_msgs.push(id);
        g_suppressed_count.fetch_add(1u, std::memory_order_relaxed);
    }
    record_trace(TraceKind::HudPost, suppress, msg_type, category, id,
                 static_cast<uint32_t>(seconds * 1000.0f));
    return id;
}

void hud_vis_update_detour(uint8_t* node, void* ctx, bool recurse) noexcept
{
    if (g_orig_hud_vis_update)
        g_orig_hud_vis_update(node, ctx, recurse);
    if (g_enabled.load(std::memory_order_relaxed))
        (void)read_and_hide_vis_node_seh(node);
}

void feed_getter_common(RageNativeCtx* ctx, RageNativeFn orig, phone_dnd::FeedSettingKind kind,
                        bool suppress_now) noexcept
{
    if (orig)
        orig(ctx);
    int32_t argc = -1;
    if (!read_native_ctx_safe_seh(ctx, argc, nullptr, 0) || argc < 0)
        return;

    uint64_t vanilla = 0u;
    (void)read_native_return_u64_seh(ctx, vanilla);
    if (suppress_now && vanilla != 0u) {
        if (write_native_return_u64_seh(ctx, 0ull))
            g_suppressed_count.fetch_add(1u, std::memory_order_relaxed);
        record_trace(TraceKind::FeedGetter, true, static_cast<uint32_t>(kind),
                     static_cast<uint32_t>(vanilla), 0u);
    } else if (g_diag_trace.load(std::memory_order_relaxed) && vanilla != 0u) {
        record_trace(TraceKind::FeedGetter, false, static_cast<uint32_t>(kind),
                     static_cast<uint32_t>(vanilla), 0u);
    }
}

void detour_get_ui_feed(RageNativeCtx* ctx) noexcept
{
    const bool sup = g_enabled.load(std::memory_order_relaxed) &&
                     (g_silence_texts.load(std::memory_order_relaxed) ||
                      g_silence_snapmatic.load(std::memory_order_relaxed) ||
                      g_silence_world_feeds.load(std::memory_order_relaxed));
    feed_getter_common(ctx, g_orig_get_ui_feed, phone_dnd::FeedSettingKind::UiFeed, sup);
}

void detour_get_prog_notifs(RageNativeCtx* ctx) noexcept
{
    const bool sup = g_enabled.load(std::memory_order_relaxed) &&
                     g_silence_world_feeds.load(std::memory_order_relaxed);
    feed_getter_common(ctx, g_orig_get_prog_notifs,
                       phone_dnd::FeedSettingKind::ProgressNotifications, sup);
}

void detour_get_prog_activity(RageNativeCtx* ctx) noexcept
{
    const bool sup = g_enabled.load(std::memory_order_relaxed) &&
                     g_silence_world_feeds.load(std::memory_order_relaxed);
    feed_getter_common(ctx, g_orig_get_prog_activity,
                       phone_dnd::FeedSettingKind::ProgressActivity, sup);
}

void detour_get_prog_mission(RageNativeCtx* ctx) noexcept
{
    const bool sup = g_enabled.load(std::memory_order_relaxed) &&
                     g_silence_world_feeds.load(std::memory_order_relaxed);
    feed_getter_common(ctx, g_orig_get_prog_mission,
                       phone_dnd::FeedSettingKind::ProgressMission, sup);
}

void detour_get_prog_pickups(RageNativeCtx* ctx) noexcept
{
    const bool sup = g_enabled.load(std::memory_order_relaxed) &&
                     g_silence_world_feeds.load(std::memory_order_relaxed);
    feed_getter_common(ctx, g_orig_get_prog_pickups,
                       phone_dnd::FeedSettingKind::ProgressPickups, sup);
}

void detour_get_prog_skills(RageNativeCtx* ctx) noexcept
{
    const bool sup = g_enabled.load(std::memory_order_relaxed) &&
                     g_silence_world_feeds.load(std::memory_order_relaxed);
    feed_getter_common(ctx, g_orig_get_prog_skills,
                       phone_dnd::FeedSettingKind::ProgressSkills, sup);
}

void detour_ui_prompt_set_attribute(RageNativeCtx* ctx) noexcept
{
    int32_t argc = -1;
    uint64_t args[3]{};
    if (read_native_ctx_safe_seh(ctx, argc, args, 3) && argc >= 3) {
        const auto prompt_handle = static_cast<uint32_t>(args[0]);
        const auto attr_id = static_cast<int32_t>(args[1]);
        const auto enabled_flag = static_cast<int32_t>(args[2]);
        if (attr_id == phone_dnd::kHudPromptAttrNotification && enabled_flag != 0) {
            const bool sup = g_enabled.load(std::memory_order_relaxed) &&
                             g_suppress_prompts.load(std::memory_order_relaxed);
            record_trace(TraceKind::PromptAttr, sup, prompt_handle,
                         static_cast<uint32_t>(attr_id), static_cast<uint32_t>(enabled_flag));
            if (sup) {
                g_pending_hide_prompts.push(prompt_handle);
                g_suppressed_count.fetch_add(1u, std::memory_order_relaxed);
                return; // Skip routing this prompt to the bottom-right notification bar.
            }
        }
    }
    if (g_orig_prompt_set_attr)
        g_orig_prompt_set_attr(ctx);
}

void array_notify_common(RageNativeCtx* ctx, RageNativeFn orig, uint32_t variant_tag) noexcept
{
    int32_t argc = -1;
    uint64_t args[1]{};
    if (read_native_ctx_safe_seh(ctx, argc, args, 1) && argc >= 1) {
        if (is_ui_notifications_provider_list_field_seh(args[0])) {
            const bool sup = g_enabled.load(std::memory_order_relaxed) &&
                             (g_silence_texts.load(std::memory_order_relaxed) ||
                              g_silence_calls.load(std::memory_order_relaxed));
            record_trace(TraceKind::NotifListAppend, sup,
                         static_cast<uint32_t>(args[0] & 0xFFFFFFFFull),
                         static_cast<uint32_t>(args[0] >> 32u), variant_tag);
            if (sup) {
                g_suppressed_count.fetch_add(1u, std::memory_order_relaxed);
                return; // Suppress UI notification without mutating script heap or save slots.
            }
        }
    }
    if (orig)
        orig(ctx);
}

void detour_array_appended(RageNativeCtx* ctx) noexcept
{
    array_notify_common(ctx, g_orig_array_appended, 1u);
}

void detour_array_added_at(RageNativeCtx* ctx) noexcept
{
    array_notify_common(ctx, g_orig_array_added_at, 2u);
}

void detour_array_all_changed(RageNativeCtx* ctx) noexcept
{
    array_notify_common(ctx, g_orig_array_all_changed, 3u);
}

void phone_appended_impl_detour(void* field) noexcept
{
    if (g_enabled.load(std::memory_order_relaxed) &&
        (g_silence_texts.load(std::memory_order_relaxed) ||
         g_silence_calls.load(std::memory_order_relaxed))) {
        const auto addr = reinterpret_cast<uint64_t>(field);
        if (is_ui_notifications_provider_list_field_seh(addr)) {
            record_trace(TraceKind::NotifListAppend, true,
                         static_cast<uint32_t>(addr & 0xFFFFFFFFull),
                         static_cast<uint32_t>(addr >> 32u), 10u);
            g_suppressed_count.fetch_add(1u, std::memory_order_relaxed);
            return;
        }
    }
    if (g_orig_phone_appended_impl)
        g_orig_phone_appended_impl(field);
}

void phone_field_impl_detour(void* field) noexcept
{
    if (g_enabled.load(std::memory_order_relaxed) &&
        (g_silence_texts.load(std::memory_order_relaxed) ||
         g_silence_calls.load(std::memory_order_relaxed))) {
        const auto addr = reinterpret_cast<uint64_t>(field);
        if (suppress_ui_notifications_bool_field_seh(addr)) {
            record_trace(TraceKind::NotifListAppend, true,
                         static_cast<uint32_t>(addr & 0xFFFFFFFFull),
                         static_cast<uint32_t>(addr >> 32u), 11u);
            g_suppressed_count.fetch_add(1u, std::memory_order_relaxed);
        }
    }
    if (g_orig_phone_field_impl)
        g_orig_phone_field_impl(field);
}

void detour_audio_soundbank_create(RageNativeCtx* ctx) noexcept
{
    int32_t argc = -1;
    uint64_t args[2]{};
    const bool ok = read_native_ctx_safe_seh(ctx, argc, args, 2);
    if (g_orig_soundbank_create)
        g_orig_soundbank_create(ctx);
    if (!ok || argc < 1)
        return;
    uint64_t ret = 0u;
    if (!read_native_return_u64_seh(ctx, ret))
        return;
    const auto bank_handle = static_cast<int32_t>(ret);
    const auto bank_hash = static_cast<uint32_t>(args[0]);
    track_bank_handle(bank_handle, bank_hash);
    record_trace(TraceKind::SoundbankCreate, false, bank_hash,
                 static_cast<uint32_t>(bank_handle), 0u);
}

void detour_audio_sound_create(RageNativeCtx* ctx) noexcept
{
    int32_t argc = -1;
    uint64_t args[3]{};
    const bool ok = read_native_ctx_safe_seh(ctx, argc, args, 3);
    if (g_orig_sound_create)
        g_orig_sound_create(ctx);
    if (!ok || argc < 2)
        return;
    uint64_t ret = 0u;
    if (!read_native_return_u64_seh(ctx, ret))
        return;
    const auto bank_handle = static_cast<int32_t>(args[0]);
    const auto cue_hash = static_cast<uint32_t>(args[1]);
    const auto sound_handle = static_cast<int32_t>(ret);
    const uint32_t bank_hash = lookup_bank_hash(bank_handle);
    track_sound_handle(sound_handle, bank_hash, cue_hash);
    record_trace(TraceKind::SoundCreate, false, bank_hash, cue_hash,
                 static_cast<uint32_t>(sound_handle));
}

void detour_audio_sound_play(RageNativeCtx* ctx) noexcept
{
    int32_t argc = -1;
    uint64_t args[2]{};
    if (read_native_ctx_safe_seh(ctx, argc, args, 2) && argc >= 1) {
        const auto sound_handle = static_cast<int32_t>(args[0]);
        uint32_t bank_hash = 0u;
        uint32_t cue_hash = 0u;
        if (lookup_sound_info(sound_handle, bank_hash, cue_hash)) {
            const bool sup = should_suppress_sound_fast(bank_hash, cue_hash);
            record_trace(TraceKind::SoundPlay, sup, bank_hash, cue_hash,
                         static_cast<uint32_t>(sound_handle),
                         g_phone_is_open.load(std::memory_order_relaxed) ? 1u : 0u);
            if (sup) {
                g_suppressed_count.fetch_add(1u, std::memory_order_relaxed);
                return;
            }
        }
    }
    if (g_orig_sound_play)
        g_orig_sound_play(ctx);
}

void detour_next_social_post(RageNativeCtx* ctx) noexcept
{
    int32_t argc = -1;
    if (read_native_ctx_safe_seh(ctx, argc, nullptr, 0) && argc >= 0 &&
        g_enabled.load(std::memory_order_relaxed) &&
        g_silence_snapmatic.load(std::memory_order_relaxed)) {
        if (write_native_return_u64_seh(ctx, static_cast<uint64_t>(static_cast<int64_t>(-1)))) {
            const uint64_t prev = g_social_polls_paused.fetch_add(1u, std::memory_order_relaxed);
            if (prev == 0u || (prev % 300u) == 0u)
                record_trace(TraceKind::SocialDelivery, true, 1u, static_cast<uint32_t>(prev + 1u), 0u);
            return;
        }
    }
    if (g_orig_next_social_post)
        g_orig_next_social_post(ctx);
}

void detour_next_news_item(RageNativeCtx* ctx) noexcept
{
    int32_t argc = -1;
    if (read_native_ctx_safe_seh(ctx, argc, nullptr, 0) && argc >= 0 &&
        g_enabled.load(std::memory_order_relaxed) &&
        g_silence_snapmatic.load(std::memory_order_relaxed)) {
        if (write_native_return_u64_seh(ctx, static_cast<uint64_t>(static_cast<int64_t>(-1)))) {
            const uint64_t prev = g_social_polls_paused.fetch_add(1u, std::memory_order_relaxed);
            if (prev == 0u || (prev % 300u) == 0u)
                record_trace(TraceKind::SocialDelivery, true, 2u, static_cast<uint32_t>(prev + 1u), 0u);
            return;
        }
    }
    if (g_orig_next_news_item)
        g_orig_next_news_item(ctx);
}
#endif

// ---------------------------------------------------------------------------
// Plugin Runtime State
// ---------------------------------------------------------------------------
struct HookSlot {
    const char* name = "";
    uint64_t rva = 0u;
    vise_handle_t handle{};
    bool active = false;
    vise_status_t status = VISE_ERR_NOT_SUPPORTED;
};

struct PluginState {
    const vise_host_api_v1* raw_host = nullptr;
    std::mutex mutex;

    phone_dnd::Config config{};
    gta6_mods::UserConfigLocation config_loc{};
    std::filesystem::path diag_path;
    uint32_t toggle_vk = 0u;

    // Host registration handles
    vise_handle_t tick_handle{};
    vise_handle_t key_handle{};
    vise_handle_t pause_entry_handle{};
    vise_handle_t ev_toggle{};
    vise_handle_t ev_set{};
    vise_handle_t ev_query{};
    vise_handle_t ev_diag{};

    // Hooks
    std::vector<HookSlot> hooks;
    bool late_notif_hooks_attempted = false;
    std::string target_build;
    uint32_t target_coff_ts = 0u;

    // VISE GameUI bridge (vise_core.dll)
    vise_gameui_api_v1 ui{};
    bool ui_bound = false;
    double ui_retry_accum = 0.0;

    // Phone home-screen tile state
    uint64_t icon_off_key = 0u;
    uint64_t icon_on_key = 0u;
    uint32_t phone_app_id = 0u;
    bool phone_tile_dirty = true;
    bool phone_tile_last_enabled = false;
    bool live_label_registered = false;
    double phone_tile_retry_accum = 0.0;
    double phone_click_cooldown = 0.0;
    bool phone_tile_logged_wait = false;
    double settings_retry_accum = 0.0;

    // Native Settings Page (Pause -> VISE Plugins -> Do Not Disturb)
    uint32_t settings_page_id = 0u;
    uint32_t row_master = 0u;
    uint32_t row_texts = 0u;
    uint32_t row_calls = 0u;
    uint32_t row_snapmatic = 0u;
    uint32_t row_world = 0u;
    uint32_t row_audio = 0u;
    uint32_t row_prompts = 0u;
    uint32_t row_phone_tile = 0u;
    uint32_t row_diag_trace = 0u;
    uint32_t row_diag_dump = 0u;
    bool open_settings_page_pending = false;

    // Quick switch in Pause -> Settings
    uint32_t quick_section_id = 0u;
    uint32_t quick_row_id = 0u;

    // Optional vise-menu.asi integration
    const vise_menu_ext_v1* menu = nullptr;
    vise_menu_ext_handle_t menu_submenu = 0u;
    vise_menu_ext_handle_t menu_toggle_master = 0u;
    vise_menu_ext_handle_t menu_toggle_texts = 0u;
    vise_menu_ext_handle_t menu_toggle_calls = 0u;
    vise_menu_ext_handle_t menu_toggle_snapmatic = 0u;
    vise_menu_ext_handle_t menu_toggle_world = 0u;
    vise_menu_ext_handle_t menu_toggle_audio = 0u;
    vise_menu_ext_handle_t menu_toggle_prompts = 0u;
    vise_menu_ext_handle_t menu_toggle_diag = 0u;
    vise_menu_ext_handle_t menu_info_status = 0u;
    vise_menu_ext_handle_t menu_action_diag = 0u;
    double menu_retry_accum = 0.0;
    double status_refresh_accum = 0.0;
    double trace_flush_accum = 0.0;
    bool diag_dump_pending = false;
    bool pending_toggle_from_key = false;
};

PluginState* g_state = nullptr;

void log_msg(const vise_host_api_v1* host, vise_log_level_t level, std::string_view msg) noexcept
{
    if (!host || !host->log)
        return;
    const vise_str_view_t view{msg.data(), msg.size()};
    host->log(host->ctx, level, view);
}

#ifdef _WIN32
std::filesystem::path resolve_plugin_base_dir()
{
    HMODULE mod = nullptr;
    if (!GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&resolve_plugin_base_dir), &mod) ||
        !mod) {
        return std::filesystem::current_path();
    }
    wchar_t buf[MAX_PATH * 4]{};
    const DWORD len = GetModuleFileNameW(mod, buf, static_cast<DWORD>(std::size(buf)));
    if (len == 0u || len >= std::size(buf))
        return std::filesystem::current_path();
    std::filesystem::path p(buf);
    std::filesystem::path dir = p.parent_path();
    // Packaged layout: <package>/plugins/phone_dnd.asi -> config at <package>/phone_dnd.json
    if (dir.filename() == L"plugins" && dir.has_parent_path())
        return dir.parent_path();
    return dir;
}
#else
std::filesystem::path resolve_plugin_base_dir()
{
    return std::filesystem::current_path();
}
#endif

void publish_atomics_locked(const phone_dnd::Config& cfg) noexcept
{
    g_enabled.store(cfg.enabled, std::memory_order_release);
    g_silence_texts.store(cfg.silence_texts, std::memory_order_release);
    g_silence_calls.store(cfg.silence_calls, std::memory_order_release);
    g_silence_snapmatic.store(cfg.silence_snapmatic_social, std::memory_order_release);
    g_silence_world_feeds.store(cfg.silence_world_feeds, std::memory_order_release);
    g_silence_audio.store(cfg.silence_phone_audio, std::memory_order_release);
    g_suppress_prompts.store(cfg.suppress_phone_prompts, std::memory_order_release);
    g_diag_trace.store(cfg.diagnostic_trace, std::memory_order_release);

    const uint32_t vn = static_cast<uint32_t>(std::min(cfg.hidden_hud_vis_nodes.size(), kMaxExtraIds));
    for (uint32_t i = 0u; i < vn; ++i)
        g_hidden_vis_nodes[i].store(cfg.hidden_hud_vis_nodes[i], std::memory_order_relaxed);
    g_hidden_vis_count.store(vn, std::memory_order_release);

    const uint32_t bn = static_cast<uint32_t>(std::min(cfg.extra_muted_soundbanks.size(), kMaxExtraIds));
    for (uint32_t i = 0u; i < bn; ++i)
        g_extra_banks[i].store(cfg.extra_muted_soundbanks[i], std::memory_order_relaxed);
    g_extra_bank_count.store(bn, std::memory_order_release);

    const uint32_t cn = static_cast<uint32_t>(std::min(cfg.extra_muted_cues.size(), kMaxExtraIds));
    for (uint32_t i = 0u; i < cn; ++i)
        g_extra_cues[i].store(cfg.extra_muted_cues[i], std::memory_order_relaxed);
    g_extra_cue_count.store(cn, std::memory_order_release);
}

std::string build_status_json_locked(const PluginState& st)
{
    std::ostringstream oss;
    oss << "{\"enabled\":" << (st.config.enabled ? "true" : "false")
        << ",\"categories\":" << phone_dnd::compute_active_category_mask(st.config)
        << ",\"hooks\":" << g_hook_count.load(std::memory_order_relaxed)
        << ",\"suppressed\":" << g_suppressed_count.load(std::memory_order_relaxed)
        << "}";
    return oss.str();
}

void emit_changed_event(const vise_host_api_v1* host, const std::string& payload) noexcept
{
    if (!host || !host->emit_event)
        return;
    const vise_str_view_t name{"phone_dnd:changed", 17u};
    const vise_str_view_t json{payload.data(), payload.size()};
    host->emit_event(host->ctx, name, json, VISE_EVENT_EMIT_DEFERRED);
}

void sync_ui_controls_locked(PluginState& st) noexcept
{
    if (st.ui_bound) {
        if (st.ui.settings_page_row_set_int) {
            if (st.row_master)
                st.ui.settings_page_row_set_int(st.ui.ctx, st.row_master, st.config.enabled ? 1 : 0);
            if (st.row_texts)
                st.ui.settings_page_row_set_int(st.ui.ctx, st.row_texts, st.config.silence_texts ? 1 : 0);
            if (st.row_calls)
                st.ui.settings_page_row_set_int(st.ui.ctx, st.row_calls, st.config.silence_calls ? 1 : 0);
            if (st.row_snapmatic)
                st.ui.settings_page_row_set_int(st.ui.ctx, st.row_snapmatic,
                                                st.config.silence_snapmatic_social ? 1 : 0);
            if (st.row_world)
                st.ui.settings_page_row_set_int(st.ui.ctx, st.row_world,
                                                st.config.silence_world_feeds ? 1 : 0);
            if (st.row_audio)
                st.ui.settings_page_row_set_int(st.ui.ctx, st.row_audio,
                                                st.config.silence_phone_audio ? 1 : 0);
            if (st.row_prompts)
                st.ui.settings_page_row_set_int(st.ui.ctx, st.row_prompts,
                                                st.config.suppress_phone_prompts ? 1 : 0);
            if (st.row_phone_tile)
                st.ui.settings_page_row_set_int(st.ui.ctx, st.row_phone_tile,
                                                st.config.show_phone_tile ? 1 : 0);
            if (st.row_diag_trace)
                st.ui.settings_page_row_set_int(st.ui.ctx, st.row_diag_trace,
                                                st.config.diagnostic_trace ? 1 : 0);
        }
        if (st.quick_row_id && st.ui.settings_row_set &&
            st.ui.size >= offsetof(vise_gameui_api_v1, settings_row_set) + sizeof(st.ui.settings_row_set)) {
            st.ui.settings_row_set(st.ui.ctx, st.quick_row_id, st.config.enabled ? 1 : 0);
        }
    }

    if (st.menu && st.menu->set_toggle_state) {
        if (st.menu_toggle_master)
            st.menu->set_toggle_state(st.menu_toggle_master, st.config.enabled ? 1 : 0);
        if (st.menu_toggle_texts)
            st.menu->set_toggle_state(st.menu_toggle_texts, st.config.silence_texts ? 1 : 0);
        if (st.menu_toggle_calls)
            st.menu->set_toggle_state(st.menu_toggle_calls, st.config.silence_calls ? 1 : 0);
        if (st.menu_toggle_snapmatic)
            st.menu->set_toggle_state(st.menu_toggle_snapmatic,
                                      st.config.silence_snapmatic_social ? 1 : 0);
        if (st.menu_toggle_world)
            st.menu->set_toggle_state(st.menu_toggle_world, st.config.silence_world_feeds ? 1 : 0);
        if (st.menu_toggle_audio)
            st.menu->set_toggle_state(st.menu_toggle_audio, st.config.silence_phone_audio ? 1 : 0);
        if (st.menu_toggle_prompts)
            st.menu->set_toggle_state(st.menu_toggle_prompts, st.config.suppress_phone_prompts ? 1 : 0);
        if (st.menu_toggle_diag)
            st.menu->set_toggle_state(st.menu_toggle_diag, st.config.diagnostic_trace ? 1 : 0);
    }

    st.phone_tile_dirty = true;
}

void apply_config_change(PluginState& st, bool save_disk, bool broadcast)
{
    std::string payload;
    bool became_enabled = false;
    {
        std::lock_guard<std::mutex> lock(st.mutex);
        const bool was_enabled = g_enabled.load(std::memory_order_relaxed);
        became_enabled = (!was_enabled && st.config.enabled);
        publish_atomics_locked(st.config);
        sync_ui_controls_locked(st);
        if (save_disk && !st.config_loc.primary_path.empty()) {
            (void)gta6_mods::save_user_config_mirrored(
                st.config_loc, phone_dnd::serialize_config_json(st.config));
        }
        if (broadcast)
            payload = build_status_json_locked(st);
    }
    if (became_enabled)
        g_stop_active_phone_audio_requested.store(true, std::memory_order_release);
    if (broadcast && !payload.empty())
        emit_changed_event(st.raw_host, payload);
}

void set_master_enabled(PluginState& st, bool enabled)
{
    {
        std::lock_guard<std::mutex> lock(st.mutex);
        if (st.config.enabled == enabled)
            return;
        st.config.enabled = enabled;
    }
    apply_config_change(st, true, true);
    log_msg(st.raw_host, VISE_LOG_INFO,
            enabled ? "phone_dnd: Do Not Disturb ENABLED (all selected notifications silenced)"
                    : "phone_dnd: Do Not Disturb DISABLED");
}

// ---------------------------------------------------------------------------
// Diagnostic logging & live dump
// ---------------------------------------------------------------------------
const char* trace_kind_name(TraceKind k) noexcept
{
    switch (k) {
    case TraceKind::HudPost:         return "HUD_POST";
    case TraceKind::FeedGetter:      return "FEED_GETTER";
    case TraceKind::SoundbankCreate: return "SOUNDBANK_CREATE";
    case TraceKind::SoundCreate:     return "SOUND_CREATE";
    case TraceKind::SoundPlay:       return "SOUND_PLAY";
    case TraceKind::NotifListAppend: return "NOTIF_LIST_APPEND";
    case TraceKind::PromptAttr:      return "PROMPT_ATTR";
    case TraceKind::SocialDelivery:  return "SOCIAL_DELIVERY";
    case TraceKind::None:            return "NONE";
    }
    return "UNKNOWN";
}

void flush_trace_ring(PluginState& st)
{
    const uint32_t latest = g_trace_write_seq.load(std::memory_order_acquire);
    if (latest == g_trace_read_seq)
        return;
    if (latest - g_trace_read_seq > static_cast<uint32_t>(kTraceCap))
        g_trace_read_seq = latest - static_cast<uint32_t>(kTraceCap);

    std::filesystem::path diag_path;
    {
        std::lock_guard<std::mutex> lock(st.mutex);
        diag_path = st.diag_path;
    }
    if (diag_path.empty())
        return;

    std::ofstream ofs(diag_path, std::ios::out | std::ios::app);
    if (!ofs)
        return;

    while (g_trace_read_seq < latest) {
        ++g_trace_read_seq;
        const TraceEvent& slot = g_trace_ring[(g_trace_read_seq - 1u) % kTraceCap];
        if (slot.seq.load(std::memory_order_acquire) != g_trace_read_seq)
            continue;
        char line[256]{};
        std::snprintf(line, sizeof(line),
                      "[trace #%u] %s suppressed=%u a=0x%08X b=0x%08X c=0x%08X d=0x%08X\n",
                      g_trace_read_seq, trace_kind_name(slot.kind),
                      static_cast<unsigned>(slot.suppressed), slot.a, slot.b, slot.c, slot.d);
        ofs << line;
    }
}

void write_full_diagnostics(PluginState& st)
{
    flush_trace_ring(st);
    std::filesystem::path diag_path;
    phone_dnd::Config cfg;
    std::vector<HookSlot> hooks_copy;
    std::string build;
    uint32_t coff = 0u;
    bool ui_ok = false;
    uint32_t app_id = 0u;
    uint32_t page_id = 0u;
    {
        std::lock_guard<std::mutex> lock(st.mutex);
        diag_path = st.diag_path;
        cfg = st.config;
        hooks_copy = st.hooks;
        build = st.target_build;
        coff = st.target_coff_ts;
        ui_ok = st.ui_bound;
        app_id = st.phone_app_id;
        page_id = st.settings_page_id;
    }
    if (diag_path.empty())
        return;

    std::ofstream ofs(diag_path, std::ios::out | std::ios::app);
    if (!ofs)
        return;

    const uintptr_t base = g_image_base.load(std::memory_order_acquire);
    ofs << "\n=== Phone Do Not Disturb v" << PHONE_DND_VERSION << " Diagnostics ===\n";
    ofs << "target_build=" << build << " coff_ts=0x" << std::hex << coff
        << " image_base=0x" << base << std::dec << "\n";
    ofs << "enabled=" << (cfg.enabled ? 1 : 0)
        << " texts=" << (cfg.silence_texts ? 1 : 0)
        << " calls=" << (cfg.silence_calls ? 1 : 0)
        << " snapmatic=" << (cfg.silence_snapmatic_social ? 1 : 0)
        << " world=" << (cfg.silence_world_feeds ? 1 : 0)
        << " audio=" << (cfg.silence_phone_audio ? 1 : 0)
        << " prompts=" << (cfg.suppress_phone_prompts ? 1 : 0)
        << " trace=" << (cfg.diagnostic_trace ? 1 : 0) << "\n";
    ofs << "gameui_bound=" << (ui_ok ? 1 : 0)
        << " phone_app_id=0x" << std::hex << app_id
        << " settings_page_id=" << std::dec << page_id
        << " phone_open=" << (g_phone_is_open.load(std::memory_order_relaxed) ? 1 : 0) << "\n";
    ofs << "hooks_active=" << g_hook_count.load(std::memory_order_relaxed)
        << " suppressed_total=" << g_suppressed_count.load(std::memory_order_relaxed)
        << " social_polls_paused=" << g_social_polls_paused.load(std::memory_order_relaxed) << "\n";

    for (const auto& h : hooks_copy) {
        ofs << "  hook " << h.name << " rva=0x" << std::hex << h.rva << std::dec
            << " active=" << (h.active ? 1 : 0) << " status=" << static_cast<int>(h.status);
#ifdef _WIN32
        if (base != 0u) {
            std::array<uint8_t, 16> bytes{};
            if (read_code_prefix_seh(base + static_cast<uintptr_t>(h.rva), bytes)) {
                ofs << " bytes=";
                for (uint8_t b : bytes) {
                    char hb[4]{};
                    std::snprintf(hb, sizeof(hb), "%02X", b);
                    ofs << hb;
                }
            }
        }
#endif
        ofs << "\n";
    }

#ifdef _WIN32
    // Read-only SEH snapshot of active HudVisNode states for live discovery.
    if (base != 0u && build == "1.0.2.1" && coff == phone_dnd::kBuild1021CoffTimestamp) {
        std::array<int32_t, 125> vis_ids{};
        std::array<uint32_t, 125> vis_states{};
        const int32_t vis_count =
            snapshot_active_vis_nodes_seh(base, vis_ids.data(), vis_states.data(), 125);
        if (vis_count >= 0) {
            ofs << "active_hud_vis_nodes (evaluatedState != 2 && != 8):";
            for (int32_t i = 0; i < vis_count; ++i)
                ofs << " " << vis_ids[static_cast<std::size_t>(i)] << "(0x" << std::hex
                    << vis_states[static_cast<std::size_t>(i)] << std::dec << ")";
            ofs << "\n";
        } else if (vis_count == -2) {
            ofs << "active_hud_vis_nodes: <faulted>\n";
        }
    }
#endif
    ofs << "=== End Diagnostics ===\n";
    ofs.flush();

    log_msg(st.raw_host, VISE_LOG_INFO, "phone_dnd: wrote diagnostics to phone_dnd_diag.log");
}

// ---------------------------------------------------------------------------
// Hook installation (GTA VI 1.0.2.1, COFF 0x6AF783D4)
// ---------------------------------------------------------------------------
void install_hooks_1021(PluginState& st)
{
#ifdef _WIN32
    if (!st.raw_host || !st.raw_host->register_hook || !st.raw_host->target_image)
        return;

    int32_t has_hooks = 0;
    if (st.raw_host->query_capability) {
        const vise_str_view_t cap{"hooks", 5u};
        (void)st.raw_host->query_capability(st.raw_host->ctx, cap, &has_hooks);
    }
    if (!has_hooks) {
        log_msg(st.raw_host, VISE_LOG_WARN, "phone_dnd: host reports no 'hooks' capability; standby mode");
        return;
    }

    vise_target_image_info_v1 img{};
    img.size = sizeof(img);
    if (st.raw_host->target_image(st.raw_host->ctx, &img) != VISE_OK) {
        log_msg(st.raw_host, VISE_LOG_WARN, "phone_dnd: target_image unavailable; hooks skipped");
        return;
    }

    const std::string build(img.build.data ? img.build.data : "", img.build.len);
    {
        std::lock_guard<std::mutex> lock(st.mutex);
        st.target_build = build;
        st.target_coff_ts = img.coff_timestamp;
    }
    g_image_base.store(static_cast<uintptr_t>(img.base_address), std::memory_order_release);

    if (build != "1.0.2.1" || img.coff_timestamp != phone_dnd::kBuild1021CoffTimestamp) {
        char buf[160]{};
        std::snprintf(buf, sizeof(buf),
                      "phone_dnd: target build '%s' (coff=0x%08X) != 1.0.2.1 (0x%08X); hooks skipped",
                      build.c_str(), img.coff_timestamp, phone_dnd::kBuild1021CoffTimestamp);
        log_msg(st.raw_host, VISE_LOG_WARN, buf);
        return;
    }

    auto try_hook = [&](const char* name, uint64_t rva, void* detour, void** orig,
                        const uint8_t* expected, uint32_t expected_len) {
        vise_hook_desc_v1 desc{};
        desc.size = sizeof(desc);
        desc.target_rva = rva;
        desc.detour = detour;
        desc.original = orig;
        desc.expected = expected;
        desc.expected_len = expected_len;

        HookSlot slot{};
        slot.name = name;
        slot.rva = rva;
        slot.status = st.raw_host->register_hook(st.raw_host->ctx, &desc, &slot.handle);
        slot.active = (slot.status == VISE_OK && vise_handle_valid(slot.handle));
        if (slot.active) {
            g_hook_count.fetch_add(1u, std::memory_order_relaxed);
        } else {
            char msg[160]{};
            std::snprintf(msg, sizeof(msg),
                          "phone_dnd: hook '%s' (rva=0x%llX) not installed (status=%d)",
                          name, static_cast<unsigned long long>(rva), static_cast<int>(slot.status));
            log_msg(st.raw_host, VISE_LOG_WARN, msg);
        }
        std::lock_guard<std::mutex> lock(st.mutex);
        st.hooks.push_back(slot);
    };

    try_hook("hud.post", phone_dnd::kRvaHudPost1021,
             reinterpret_cast<void*>(&hud_post_detour),
             reinterpret_cast<void**>(&g_orig_hud_post),
             kPrologueHudPost1021.data(), static_cast<uint32_t>(kPrologueHudPost1021.size()));

    try_hook("hud.get_ui_feed_setting", phone_dnd::kRvaHudGetUiFeedSetting1021,
             reinterpret_cast<void*>(&detour_get_ui_feed),
             reinterpret_cast<void**>(&g_orig_get_ui_feed), nullptr, 0u);
    try_hook("hud.get_progress_notifs", phone_dnd::kRvaHudGetProgressNotifs1021,
             reinterpret_cast<void*>(&detour_get_prog_notifs),
             reinterpret_cast<void**>(&g_orig_get_prog_notifs), nullptr, 0u);
    try_hook("hud.get_progress_activity", phone_dnd::kRvaHudGetProgressActivity1021,
             reinterpret_cast<void*>(&detour_get_prog_activity),
             reinterpret_cast<void**>(&g_orig_get_prog_activity), nullptr, 0u);
    try_hook("hud.get_progress_mission", phone_dnd::kRvaHudGetProgressMission1021,
             reinterpret_cast<void*>(&detour_get_prog_mission),
             reinterpret_cast<void**>(&g_orig_get_prog_mission), nullptr, 0u);
    try_hook("hud.get_progress_pickups", phone_dnd::kRvaHudGetProgressPickups1021,
             reinterpret_cast<void*>(&detour_get_prog_pickups),
             reinterpret_cast<void**>(&g_orig_get_prog_pickups), nullptr, 0u);
    try_hook("hud.get_progress_skills", phone_dnd::kRvaHudGetProgressSkills1021,
             reinterpret_cast<void*>(&detour_get_prog_skills),
             reinterpret_cast<void**>(&g_orig_get_prog_skills), nullptr, 0u);

    try_hook("hud.ui_prompt_set_attribute", phone_dnd::kRvaHudUiPromptSetAttribute1021,
             reinterpret_cast<void*>(&detour_ui_prompt_set_attribute),
             reinterpret_cast<void**>(&g_orig_prompt_set_attr), nullptr, 0u);

    try_hook("uievents.notify_array_appended", phone_dnd::kRvaUiEventsNotifyArrayAppended1021,
             reinterpret_cast<void*>(&detour_array_appended),
             reinterpret_cast<void**>(&g_orig_array_appended), nullptr, 0u);
    try_hook("uievents.notify_array_added_at", phone_dnd::kRvaUiEventsNotifyArrayAddedAt1021,
             reinterpret_cast<void*>(&detour_array_added_at),
             reinterpret_cast<void**>(&g_orig_array_added_at), nullptr, 0u);
    try_hook("uievents.notify_array_all_changed", phone_dnd::kRvaUiEventsNotifyArrayAllChg1021,
             reinterpret_cast<void*>(&detour_array_all_changed),
             reinterpret_cast<void**>(&g_orig_array_all_changed), nullptr, 0u);

    try_hook("audio.soundbank_create", phone_dnd::kRvaAudioSoundbankCreate1021,
             reinterpret_cast<void*>(&detour_audio_soundbank_create),
             reinterpret_cast<void**>(&g_orig_soundbank_create), nullptr, 0u);
    try_hook("audio.sound_create", phone_dnd::kRvaAudioSoundCreate1021,
             reinterpret_cast<void*>(&detour_audio_sound_create),
             reinterpret_cast<void**>(&g_orig_sound_create), nullptr, 0u);
    try_hook("audio.sound_play", phone_dnd::kRvaAudioSoundPlay1021,
             reinterpret_cast<void*>(&detour_audio_sound_play),
             reinterpret_cast<void**>(&g_orig_sound_play), nullptr, 0u);

    try_hook("misc.get_next_social_post", phone_dnd::kRvaMiscGetNextSocialPost1021,
             reinterpret_cast<void*>(&detour_next_social_post),
             reinterpret_cast<void**>(&g_orig_next_social_post),
             kPrologueGetNextSocialPost1021.data(),
             static_cast<uint32_t>(kPrologueGetNextSocialPost1021.size()));
    try_hook("misc.get_next_news_item", phone_dnd::kRvaMiscGetNextNewsItem1021,
             reinterpret_cast<void*>(&detour_next_news_item),
             reinterpret_cast<void**>(&g_orig_next_news_item),
             kPrologueGetNextNewsItem1021.data(),
             static_cast<uint32_t>(kPrologueGetNextNewsItem1021.size()));

    try_hook("hud.vis_node_update", phone_dnd::kRvaHudVisNodeUpdate1021,
             reinterpret_cast<void*>(&hud_vis_update_detour),
             reinterpret_cast<void**>(&g_orig_hud_vis_update),
             kPrologueHudVisUpdate1021.data(),
             static_cast<uint32_t>(kPrologueHudVisUpdate1021.size()));

    char summary[128]{};
    std::snprintf(summary, sizeof(summary),
                  "phone_dnd: installed %u/15 suppression hooks for GTA VI 1.0.2.1",
                  g_hook_count.load(std::memory_order_relaxed));
    log_msg(st.raw_host, VISE_LOG_INFO, summary);
#else
    (void)st;
#endif
}

// ---------------------------------------------------------------------------
// VISE GameUI Bridge (Phone Home Tile + Native Pause Settings Page + Quick Switch)
// ---------------------------------------------------------------------------
void sync_phone_tile_on_script_thread(PluginState& st, double dt_seconds)
{
    if (!st.ui_bound || !st.ui.phone_app_add || !st.ui.phone_app_remove)
        return;

    bool want_tile = false;
    bool enabled = false;
    bool dirty = false;
    {
        std::lock_guard<std::mutex> lock(st.mutex);
        want_tile = st.config.show_phone_tile;
        enabled = st.config.enabled;
        dirty = st.phone_tile_dirty;
    }

    if (!want_tile) {
        if (st.phone_app_id != 0u) {
            (void)st.ui.phone_app_remove(st.ui.ctx, st.phone_app_id);
            st.phone_app_id = 0u;
        }
        std::lock_guard<std::mutex> lock(st.mutex);
        st.phone_tile_dirty = false;
        return;
    }

    // Retry every 0.5s if tile or custom icons have not successfully registered yet.
    const bool need_initial_register = (st.phone_app_id == 0u);
    const bool need_custom_icons = (st.icon_off_key == 0u || st.icon_on_key == 0u);
    if (!dirty && !need_initial_register && !need_custom_icons)
        return;

    if (!dirty) {
        st.phone_tile_retry_accum += dt_seconds;
        if (st.phone_tile_retry_accum < 0.5)
            return;
        st.phone_tile_retry_accum = 0.0;
    }

    // Upload procedural 128x128 circular RGBA icons via picture_rgba (keep retrying
    // until picture_ready becomes true; never overwrite with a fallback key).
    if (st.ui.picture_rgba &&
        st.ui.size >= offsetof(vise_gameui_api_v1, picture_rgba) + sizeof(st.ui.picture_rgba)) {
        if (st.icon_off_key == 0u) {
            const auto off_px = phone_dnd::generate_dnd_icon_rgba(false);
            uint64_t k_off = 0u;
            if (st.ui.picture_rgba(st.ui.ctx, "phone_dnd_icon_off",
                                   phone_dnd::kIconSize, phone_dnd::kIconSize,
                                   off_px.data(), off_px.size(), &k_off) == VISE_OK &&
                k_off != 0u) {
                st.icon_off_key = k_off;
            }
        }
        if (st.icon_on_key == 0u) {
            const auto on_px = phone_dnd::generate_dnd_icon_rgba(true);
            uint64_t k_on = 0u;
            if (st.ui.picture_rgba(st.ui.ctx, "phone_dnd_icon_on",
                                   phone_dnd::kIconSize, phone_dnd::kIconSize,
                                   on_px.data(), on_px.size(), &k_on) == VISE_OK &&
                k_on != 0u) {
                st.icon_on_key = k_on;
            }
        }
    }

    // Wait until our custom circular icon is uploaded before calling phone_app_add,
    // so the tile lands with the circular crescent-moon icon from the start.
    const uint64_t use_key = enabled ? st.icon_on_key : st.icon_off_key;
    if (use_key == 0u) {
        if (!st.phone_tile_logged_wait) {
            st.phone_tile_logged_wait = true;
            log_msg(st.raw_host, VISE_LOG_INFO,
                    "phone_dnd: waiting for GameUI picture/phone surfaces to become ready...");
        }
        return;
    }

    const char* label = enabled ? "Do Not Disturb: ON" : "Do Not Disturb";
    uint32_t id = 0u;
    const vise_status_t rc = st.ui.phone_app_add(st.ui.ctx, "phone_dnd_toggle", label, use_key, &id);
    if ((rc == VISE_OK || rc == VISE_ERR_UNAVAILABLE) && id != 0u) {
        const bool first_land = (st.phone_app_id == 0u);
        const bool toggled = (!first_land && st.phone_tile_last_enabled != enabled);
        st.phone_app_id = id;
        st.phone_tile_last_enabled = enabled;
        {
            std::lock_guard<std::mutex> lock(st.mutex);
            st.phone_tile_dirty = false;
        }
        // Keep the red unread-message dot OFF — active state is shown by the glowing
        // purple circular moon icon + "Do Not Disturb: ON" pill.
        if (st.ui.phone_app_dot &&
            st.ui.size >= offsetof(vise_gameui_api_v1, phone_app_dot) + sizeof(st.ui.phone_app_dot)) {
            (void)st.ui.phone_app_dot(st.ui.ctx, st.phone_app_id, 0);
        }
        // Register two distinct text_set hashes for OFF and ON so the uint32_t field
        // value changes on every toggle and updates the live pill immediately when open.
        uint32_t live_label_hash = 0u;
        if (st.ui.text_set &&
            st.ui.size >= offsetof(vise_gameui_api_v1, text_set) + sizeof(st.ui.text_set)) {
            if (!st.live_label_registered) {
                const bool ok_off =
                    (st.ui.text_set(st.ui.ctx, kDndLiveLabelOffHash, "Do Not Disturb") == VISE_OK);
                const bool ok_on =
                    (st.ui.text_set(st.ui.ctx, kDndLiveLabelOnHash, "Do Not Disturb: ON") == VISE_OK);
                if (ok_off && ok_on)
                    st.live_label_registered = true;
            }
            if (st.live_label_registered)
                live_label_hash = enabled ? kDndLiveLabelOnHash : kDndLiveLabelOffHash;
        }
#ifdef _WIN32
        // Swap the live tile's icon texture (and pulse/pill) immediately while the
        // phone is open, so the icon turns glowing purple ON or dark slate OFF the
        // instant you click it! Always attempt when !first_land (safely returns -2
        // if the phone home screen is closed).
        if (!first_land) {
            const uintptr_t base = g_image_base.load(std::memory_order_acquire);
            const int swap_rc = update_live_phone_tile_visual_seh(
                base, st.phone_app_id, use_key, live_label_hash, toggled && enabled);
            if (toggled) {
                char msg[160]{};
                std::snprintf(msg, sizeof(msg),
                              "phone_dnd: live tile visual swap -> %s (rc=%d, icon=0x%llX)",
                              enabled ? "ON" : "OFF", swap_rc,
                              static_cast<unsigned long long>(use_key));
                log_msg(st.raw_host, VISE_LOG_INFO, msg);
            }
        }
#endif
        if (first_land) {
            char msg[160]{};
            std::snprintf(msg, sizeof(msg),
                          "phone_dnd: registered phone home icon id=0x%08X icon=0x%llX (rc=%d)",
                          id, static_cast<unsigned long long>(use_key), static_cast<int>(rc));
            log_msg(st.raw_host, VISE_LOG_INFO, msg);
        }
    } else if (!st.phone_tile_logged_wait) {
        st.phone_tile_logged_wait = true;
        char msg[160]{};
        std::snprintf(msg, sizeof(msg),
                      "phone_dnd: phone_app_add deferred (rc=%d, id=0x%08X); retrying...",
                      static_cast<int>(rc), id);
        log_msg(st.raw_host, VISE_LOG_INFO, msg);
    }
}

void setup_native_settings_page(PluginState& st)
{
    if (!st.ui_bound || !st.ui.settings_page_create || !st.ui.settings_page_tab_add ||
        !st.ui.settings_page_section_add || !st.ui.settings_page_row_add) {
        return;
    }
    if (st.ui.size < offsetof(vise_gameui_api_v1, settings_page_is_open) +
                         sizeof(st.ui.settings_page_is_open)) {
        return;
    }

    if (st.settings_page_id != 0u)
        return;

    uint32_t page_id = 0u;
    if (st.ui.settings_page_create(st.ui.ctx, "Do Not Disturb", &page_id) != VISE_OK || page_id == 0u)
        return;

    uint32_t tab_id = 0u;
    if (st.ui.settings_page_tab_add(st.ui.ctx, page_id, "Do Not Disturb", &tab_id) != VISE_OK) {
        if (st.ui.settings_page_destroy)
            st.ui.settings_page_destroy(st.ui.ctx, page_id);
        return;
    }

    uint32_t sec_main = 0u;
    uint32_t sec_cats = 0u;
    uint32_t sec_util = 0u;
    (void)st.ui.settings_page_section_add(st.ui.ctx, tab_id, "Status", &sec_main);
    (void)st.ui.settings_page_section_add(st.ui.ctx, tab_id, "Silence Categories", &sec_cats);
    (void)st.ui.settings_page_section_add(st.ui.ctx, tab_id, "Phone Tile & Diagnostics", &sec_util);

    auto add_bool = [&](uint32_t sec, const char* label, const char* help,
                        bool current, bool def_val) -> uint32_t {
        if (sec == 0u)
            return 0u;
        vise_gameui_settings_row_desc_v1 d{};
        d.size = sizeof(d);
        d.kind = VISE_SETTINGS_ROW_BOOL;
        d.label = label;
        d.help = help;
        d.int_value = current ? 1 : 0;
        d.int_default = def_val ? 1 : 0;
        uint32_t row_id = 0u;
        if (st.ui.settings_page_row_add(st.ui.ctx, sec, &d, &row_id) == VISE_OK)
            return row_id;
        return 0u;
    };

    auto add_action = [&](uint32_t sec, const char* label, const char* help) -> uint32_t {
        if (sec == 0u)
            return 0u;
        vise_gameui_settings_row_desc_v1 d{};
        d.size = sizeof(d);
        d.kind = VISE_SETTINGS_ROW_ACTION;
        d.label = label;
        d.help = help;
        uint32_t row_id = 0u;
        if (st.ui.settings_page_row_add(st.ui.ctx, sec, &d, &row_id) == VISE_OK)
            return row_id;
        return 0u;
    };

    phone_dnd::Config cfg;
    {
        std::lock_guard<std::mutex> lock(st.mutex);
        cfg = st.config;
    }

    st.settings_page_id = page_id;
    st.row_master = add_bool(sec_main, "Do Not Disturb",
                             "Silence phone popups, incoming calls, Snapmatic alerts, and world notifications until turned off.",
                             cfg.enabled, false);
    st.row_texts = add_bool(sec_cats, "Silence Texts & Phone Popups",
                            "Suppress bottom-right text/WhatUp popups. Messages still arrive silently in your phone inbox.",
                            cfg.silence_texts, true);
    st.row_calls = add_bool(sec_cats, "Silence Incoming Calls",
                            "Suppress incoming call banners, rings, and answer prompts until Do Not Disturb is turned off.",
                            cfg.silence_calls, true);
    st.row_snapmatic = add_bool(sec_cats, "Silence Snapmatic & Social",
                                "Pause Snapmatic/social feed and news delivery alerts while Do Not Disturb is active.",
                                cfg.silence_snapmatic_social, true);
    st.row_world = add_bool(sec_cats, "Silence World & Progress Feeds",
                            "Suppress BuckMe, world, activity, pickup, and progress HUD feed toasts while active.",
                            cfg.silence_world_feeds, true);
    st.row_audio = add_bool(sec_cats, "Silence Phone Audio & Ringtones",
                            "Mute phone ringtones, notification chimes, and pocketed phone app pings while active.",
                            cfg.silence_phone_audio, true);
    st.row_prompts = add_bool(sec_cats, "Suppress Phone Action Prompts",
                              "Hide the bottom-right [Up] phone notification prompt while Do Not Disturb is active.",
                              cfg.suppress_phone_prompts, true);
    st.row_phone_tile = add_bool(sec_util, "Show Phone Home Icon",
                                 "Add a one-tap Do Not Disturb icon to the 3D phone home screen.",
                                 cfg.show_phone_tile, true);
    st.row_diag_trace = add_bool(sec_util, "Diagnostic Trace Logging",
                                 "Log observed HUD messages, audio cues, and notification events to phone_dnd_diag.log.",
                                 cfg.diagnostic_trace, false);
    st.row_diag_dump = add_action(sec_util, "Dump Live Diagnostics",
                                  "Write current hook status, active HUD visibility nodes, and trace buffer to phone_dnd_diag.log.");

    // Also add a quick toggle row in native Pause -> Settings.
    if (st.quick_row_id == 0u && st.ui.settings_section_add &&
        (st.ui.settings_row_add_ex || st.ui.settings_row_add)) {
        uint32_t sec_id = st.quick_section_id;
        if (sec_id == 0u) {
            if (st.ui.settings_section_add(st.ui.ctx, "Do Not Disturb", &sec_id) == VISE_OK)
                st.quick_section_id = sec_id;
        }
        if (sec_id != 0u) {
            uint32_t qrow = 0u;
            const vise_status_t qrc = st.ui.settings_row_add_ex
                ? st.ui.settings_row_add_ex(st.ui.ctx, sec_id, "Do Not Disturb", 0,
                                            cfg.enabled ? 1 : 0, &qrow)
                : st.ui.settings_row_add(st.ui.ctx, sec_id, "Do Not Disturb", &qrow);
            if (qrc == VISE_OK && qrow != 0u)
                st.quick_row_id = qrow;
        }
    }
    log_msg(st.raw_host, VISE_LOG_INFO, "phone_dnd: registered native Pause Menu Settings page");
}

void try_bind_gameui(PluginState& st)
{
#ifdef _WIN32
    if (st.ui_bound)
        return;
    using GetGameUiFn = int(VISE_CALL*)(void*, uint32_t);
    HMODULE core = GetModuleHandleW(L"vise_core.dll");
    if (!core)
        return;
    auto fn = reinterpret_cast<GetGameUiFn>(GetProcAddress(core, "vise_core_get_gameui_api"));
    if (!fn)
        return;

    vise_gameui_api_v1 api{};
    if (!fn(&api, static_cast<uint32_t>(sizeof(api))) || !api.available)
        return;

    st.ui = api;
    st.ui_bound = true;
    log_msg(st.raw_host, VISE_LOG_INFO, "phone_dnd: bound VISE native GameUI bridge");

    // Install internal phone notification engine hooks ONLY AFTER VISE GameUI has
    // finished verifying phone_symbols, so we never interfere with VISE symbol checks.
    if (!st.late_notif_hooks_attempted && st.raw_host && st.raw_host->register_hook &&
        st.target_build == "1.0.2.1" &&
        st.target_coff_ts == phone_dnd::kBuild1021CoffTimestamp) {
        st.late_notif_hooks_attempted = true;
        auto try_late = [&](const char* name, uint64_t rva, void* detour, void** orig,
                            const uint8_t* expected, uint32_t expected_len) {
            vise_hook_desc_v1 desc{};
            desc.size = sizeof(desc);
            desc.target_rva = rva;
            desc.detour = detour;
            desc.original = orig;
            desc.expected = expected;
            desc.expected_len = expected_len;
            HookSlot slot{};
            slot.name = name;
            slot.rva = rva;
            slot.status = st.raw_host->register_hook(st.raw_host->ctx, &desc, &slot.handle);
            slot.active = (slot.status == VISE_OK && vise_handle_valid(slot.handle));
            if (slot.active)
                g_hook_count.fetch_add(1u, std::memory_order_relaxed);
            std::lock_guard<std::mutex> lock(st.mutex);
            st.hooks.push_back(slot);
        };
        try_late("phone.appended_impl", phone_dnd::kRvaPhoneAppendedImpl1021,
                 reinterpret_cast<void*>(&phone_appended_impl_detour),
                 reinterpret_cast<void**>(&g_orig_phone_appended_impl),
                 kProloguePhoneAppendedImpl1021.data(),
                 static_cast<uint32_t>(kProloguePhoneAppendedImpl1021.size()));
        try_late("phone.field_impl", phone_dnd::kRvaPhoneFieldImpl1021,
                 reinterpret_cast<void*>(&phone_field_impl_detour),
                 reinterpret_cast<void**>(&g_orig_phone_field_impl),
                 kProloguePhoneFieldImpl1021.data(),
                 static_cast<uint32_t>(kProloguePhoneFieldImpl1021.size()));
    }

    setup_native_settings_page(st);
    st.phone_tile_dirty = true;
    sync_phone_tile_on_script_thread(st, 0.0);
#else
    (void)st;
#endif
}

void poll_gameui_on_script_thread(PluginState& st, double dt_seconds)
{
    if (!st.ui_bound)
        return;

    // Retry native settings page setup if it wasn't ready yet during early boot.
    if (st.settings_page_id == 0u) {
        st.settings_retry_accum += dt_seconds;
        if (st.settings_retry_accum >= 0.5) {
            st.settings_retry_accum = 0.0;
            setup_native_settings_page(st);
        }
    }

    // 1. Track lock-free phone open state for smart audio muting.
    if (st.ui.phone_is_open) {
        int32_t open = 0;
        if (st.ui.phone_is_open(st.ui.ctx, &open) == VISE_OK)
            g_phone_is_open.store(open != 0, std::memory_order_relaxed);
    }

    // 2. Open dedicated native settings page if user clicked Pause -> VISE Plugins -> Do Not Disturb.
    bool want_open_page = false;
    {
        std::lock_guard<std::mutex> lock(st.mutex);
        if (st.open_settings_page_pending) {
            st.open_settings_page_pending = false;
            want_open_page = true;
        }
    }
    if (want_open_page && st.settings_page_id != 0u && st.ui.settings_page_open) {
        (void)st.ui.settings_page_open(st.ui.ctx, st.settings_page_id);
    }

    // 3. Poll one-tap phone home-screen icon tile (drain & debounce 350ms so
    // duplicate script peeks of the same Accept buffer never double-toggle).
    if (st.phone_click_cooldown > 0.0)
        st.phone_click_cooldown = std::max(0.0, st.phone_click_cooldown - dt_seconds);

    if (st.phone_app_id != 0u && st.ui.phone_app_poll) {
        uint32_t opened = 0u;
        bool any_launch = false;
        while (st.ui.phone_app_poll(st.ui.ctx, st.phone_app_id, &opened) == VISE_OK &&
               opened != 0u) {
            any_launch = true;
            // Release home-pager launch hold immediately (no overlay screen opened).
            if (st.ui.phone_overlay_set &&
                st.ui.size >= offsetof(vise_gameui_api_v1, phone_overlay_set) +
                                  sizeof(st.ui.phone_overlay_set)) {
                (void)st.ui.phone_overlay_set(st.ui.ctx, opened, 0, nullptr);
            }
        }
        if (any_launch && st.phone_click_cooldown <= 0.0) {
            st.phone_click_cooldown = 0.35;
            const bool next = !g_enabled.load(std::memory_order_acquire);
            set_master_enabled(st, next);
        }
    }

    // 4. Poll quick toggle in Pause -> Settings.
    if (st.quick_row_id != 0u && st.ui.settings_row_poll) {
        int32_t val = 0;
        int32_t changed = 0;
        if (st.ui.settings_row_poll(st.ui.ctx, st.quick_row_id, &val, &changed) == VISE_OK &&
            changed != 0) {
            set_master_enabled(st, val != 0);
        }
    }

    // 5. Poll dedicated Native Settings Page rows.
    if (st.settings_page_id != 0u && st.ui.settings_page_row_poll) {
        bool any_cfg_changed = false;
        bool master_changed = false;
        bool master_val = false;
        bool want_diag = false;

        auto poll_bool_row = [&](uint32_t row_id, bool& target) {
            if (row_id == 0u)
                return false;
            int32_t iv = 0;
            float fv = 0.0f;
            int32_t ch = 0;
            if (st.ui.settings_page_row_poll(st.ui.ctx, row_id, &iv, &fv, &ch) == VISE_OK &&
                ch != 0) {
                target = (iv != 0);
                return true;
            }
            return false;
        };

        {
            std::lock_guard<std::mutex> lock(st.mutex);
            if (poll_bool_row(st.row_master, master_val)) {
                master_changed = true;
                st.config.enabled = master_val;
                any_cfg_changed = true;
            }
            any_cfg_changed |= poll_bool_row(st.row_texts, st.config.silence_texts);
            any_cfg_changed |= poll_bool_row(st.row_calls, st.config.silence_calls);
            any_cfg_changed |= poll_bool_row(st.row_snapmatic, st.config.silence_snapmatic_social);
            any_cfg_changed |= poll_bool_row(st.row_world, st.config.silence_world_feeds);
            any_cfg_changed |= poll_bool_row(st.row_audio, st.config.silence_phone_audio);
            any_cfg_changed |= poll_bool_row(st.row_prompts, st.config.suppress_phone_prompts);
            any_cfg_changed |= poll_bool_row(st.row_phone_tile, st.config.show_phone_tile);
            any_cfg_changed |= poll_bool_row(st.row_diag_trace, st.config.diagnostic_trace);
        }

        if (st.row_diag_dump != 0u) {
            int32_t iv = 0;
            float fv = 0.0f;
            int32_t ch = 0;
            if (st.ui.settings_page_row_poll(st.ui.ctx, st.row_diag_dump, &iv, &fv, &ch) == VISE_OK &&
                ch != 0) {
                want_diag = true;
            }
        }

        if (any_cfg_changed) {
            apply_config_change(st, true, true);
            if (master_changed) {
                log_msg(st.raw_host, VISE_LOG_INFO,
                        master_val ? "phone_dnd: Do Not Disturb ENABLED (via Settings)"
                                   : "phone_dnd: Do Not Disturb DISABLED (via Settings)");
            }
        }
        if (want_diag)
            write_full_diagnostics(st);
    }

    // 6. Apply any pending phone home-screen tile updates (dot / icon / label).
    sync_phone_tile_on_script_thread(st, dt_seconds);
}

// ---------------------------------------------------------------------------
// Script-thread cleanup of queued HUD messages, prompts, and active phone audio
// ---------------------------------------------------------------------------
void process_deferred_native_actions(PluginState& st)
{
    if (!st.raw_host || !st.raw_host->invoke_native)
        return;

    vise::Host host(st.raw_host);

    // Clear any HUD message IDs captured by hud_post_detour.
    uint32_t msg_id = 0u;
    int budget = 16;
    while (budget-- > 0 && g_pending_clear_hud_msgs.pop(msg_id)) {
        vise::NativeCall call{};
        if (call.push_u32(msg_id))
            (void)host.invoke_native(vise::natives::HUD::_CLEAR_MESSAGE_REQUEST, call);
    }

    // Hide & disable any notification prompt handles captured by prompt_set_attribute.
    uint32_t prompt_id = 0u;
    budget = 16;
    while (budget-- > 0 && g_pending_hide_prompts.pop(prompt_id)) {
        vise::NativeCall vis{};
        if (vis.push_i32(static_cast<int32_t>(prompt_id)) && vis.push_bool(false))
            (void)host.invoke_native(vise::natives::HUD::_UI_PROMPT_SET_VISIBLE, vis);
        vise::NativeCall ena{};
        if (ena.push_i32(static_cast<int32_t>(prompt_id)) && ena.push_bool(false))
            (void)host.invoke_native(vise::natives::HUD::_UI_PROMPT_SET_ENABLED, ena);
    }

    // When DND transitions OFF -> ON, stop any currently ringing tracked phone sound immediately.
    if (g_stop_active_phone_audio_requested.exchange(false, std::memory_order_acq_rel) &&
        g_silence_audio.load(std::memory_order_relaxed)) {
        for (const auto& entry : g_sound_table) {
            const int32_t sh = entry.handle.load(std::memory_order_acquire);
            if (sh < 0)
                continue;
            const uint32_t bh = entry.bank_hash.load(std::memory_order_relaxed);
            const uint32_t ch = entry.cue_hash.load(std::memory_order_relaxed);
            if (bh == phone_dnd::kSoundbankPhoneDefault ||
                ch == phone_dnd::kCuePhoneRing ||
                ch == phone_dnd::kCuePhoneNotification ||
                (bh != 0u && is_extra_bank_muted(bh)) ||
                (ch != 0u && is_extra_cue_muted(ch))) {
                vise::NativeCall stop{};
                if (stop.push_i32(sh))
                    (void)host.invoke_native(vise::natives::AUDIO::_AUDIO_SOUNDBANK_SOUND_STOP, stop);
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Optional vise-menu.asi Integration
// ---------------------------------------------------------------------------
void VISE_CALL on_menu_toggle_master(void* user, int32_t enabled)
{
    if (auto* st = static_cast<PluginState*>(user))
        set_master_enabled(*st, enabled != 0);
}

void VISE_CALL on_menu_toggle_field(void* user, int32_t enabled, bool phone_dnd::Config::*field)
{
    auto* st = static_cast<PluginState*>(user);
    if (!st)
        return;
    {
        std::lock_guard<std::mutex> lock(st->mutex);
        st->config.*field = (enabled != 0);
    }
    apply_config_change(*st, true, true);
}

void VISE_CALL on_menu_toggle_texts(void* user, int32_t v)
{
    on_menu_toggle_field(user, v, &phone_dnd::Config::silence_texts);
}
void VISE_CALL on_menu_toggle_calls(void* user, int32_t v)
{
    on_menu_toggle_field(user, v, &phone_dnd::Config::silence_calls);
}
void VISE_CALL on_menu_toggle_snapmatic(void* user, int32_t v)
{
    on_menu_toggle_field(user, v, &phone_dnd::Config::silence_snapmatic_social);
}
void VISE_CALL on_menu_toggle_world(void* user, int32_t v)
{
    on_menu_toggle_field(user, v, &phone_dnd::Config::silence_world_feeds);
}
void VISE_CALL on_menu_toggle_audio(void* user, int32_t v)
{
    on_menu_toggle_field(user, v, &phone_dnd::Config::silence_phone_audio);
}
void VISE_CALL on_menu_toggle_prompts(void* user, int32_t v)
{
    on_menu_toggle_field(user, v, &phone_dnd::Config::suppress_phone_prompts);
}
void VISE_CALL on_menu_toggle_diag(void* user, int32_t v)
{
    on_menu_toggle_field(user, v, &phone_dnd::Config::diagnostic_trace);
}
void VISE_CALL on_menu_action_diag(void* user)
{
    if (auto* st = static_cast<PluginState*>(user)) {
        std::lock_guard<std::mutex> lock(st->mutex);
        st->diag_dump_pending = true;
    }
}

void try_attach_vise_menu(PluginState& st)
{
#ifdef _WIN32
    if (st.menu)
        return;
    HMODULE mod = GetModuleHandleW(L"vise-menu.asi");
    if (!mod)
        return;
    auto getter = reinterpret_cast<vise_menu_get_ext_v1_fn>(
        GetProcAddress(mod, "vise_menu_get_ext_v1"));
    if (!getter)
        return;
    const vise_menu_ext_v1* ext = getter();
    if (!ext || ext->abi_major != VISE_MENU_EXT_ABI_MAJOR ||
        ext->size < offsetof(vise_menu_ext_v1, set_toggle_state) + sizeof(ext->set_toggle_state)) {
        return;
    }

    constexpr const char* kPage = "phone_dnd";
    if (ext->register_submenu(kPage, "Phone Do Not Disturb",
                              "Silence phone notifications, calls, Snapmatic, and world feeds.",
                              &st.menu_submenu) != VISE_OK) {
        return;
    }

    phone_dnd::Config cfg;
    {
        std::lock_guard<std::mutex> lock(st.mutex);
        cfg = st.config;
    }

    st.menu = ext;
    (void)ext->register_toggle(kPage, "Do Not Disturb",
                               "Master switch — silence everything until turned off.",
                               cfg.enabled ? 1 : 0, &on_menu_toggle_master, &st,
                               &st.menu_toggle_master);
    (void)ext->register_toggle(kPage, "Silence Texts & Popups",
                               "Suppress bottom-right text popups (messages still arrive in inbox).",
                               cfg.silence_texts ? 1 : 0, &on_menu_toggle_texts, &st,
                               &st.menu_toggle_texts);
    (void)ext->register_toggle(kPage, "Silence Incoming Calls",
                               "Suppress incoming call banners and prompts.",
                               cfg.silence_calls ? 1 : 0, &on_menu_toggle_calls, &st,
                               &st.menu_toggle_calls);
    (void)ext->register_toggle(kPage, "Silence Snapmatic & Social",
                               "Suppress Snapmatic/social and news feed delivery alerts.",
                               cfg.silence_snapmatic_social ? 1 : 0, &on_menu_toggle_snapmatic,
                               &st, &st.menu_toggle_snapmatic);
    (void)ext->register_toggle(kPage, "Silence World & Progress Feeds",
                               "Suppress BuckMe, world, and progress toasts.",
                               cfg.silence_world_feeds ? 1 : 0, &on_menu_toggle_world, &st,
                               &st.menu_toggle_world);
    (void)ext->register_toggle(kPage, "Silence Phone Audio",
                               "Mute phone ringtones, chimes, and pocketed phone pings.",
                               cfg.silence_phone_audio ? 1 : 0, &on_menu_toggle_audio, &st,
                               &st.menu_toggle_audio);
    (void)ext->register_toggle(kPage, "Suppress [Up] Phone Prompts",
                               "Hide bottom-right notification action prompts.",
                               cfg.suppress_phone_prompts ? 1 : 0, &on_menu_toggle_prompts, &st,
                               &st.menu_toggle_prompts);
    (void)ext->register_toggle(kPage, "Diagnostic Trace Logging",
                               "Write live notification/audio trace to phone_dnd_diag.log.",
                               cfg.diagnostic_trace ? 1 : 0, &on_menu_toggle_diag, &st,
                               &st.menu_toggle_diag);
    if (ext->size >= offsetof(vise_menu_ext_v1, set_info_text) + sizeof(ext->set_info_text) &&
        ext->register_info) {
        (void)ext->register_info(kPage, "Status", "Initializing...", &st.menu_info_status);
    }
    (void)ext->register_action(kPage, "Dump Diagnostics Now",
                               "Write hook/node/trace diagnostics to phone_dnd_diag.log.",
                               &on_menu_action_diag, &st, &st.menu_action_diag);
    log_msg(st.raw_host, VISE_LOG_INFO, "phone_dnd: attached to vise-menu Extensions -> Phone Do Not Disturb");
#else
    (void)st;
#endif
}

void refresh_menu_status(PluginState& st)
{
    if (!st.menu || !st.menu->set_info_text || st.menu_info_status == 0u)
        return;
    char buf[128]{};
    std::snprintf(buf, sizeof(buf), "%s | %u hooks | %llu silenced",
                  g_enabled.load(std::memory_order_relaxed) ? "DND ON" : "DND OFF",
                  g_hook_count.load(std::memory_order_relaxed),
                  static_cast<unsigned long long>(g_suppressed_count.load(std::memory_order_relaxed)));
    (void)st.menu->set_info_text(st.menu_info_status, buf);
}

// ---------------------------------------------------------------------------
// Host Callbacks (Tick, Key, Pause Menu Entry, Event Bus)
// ---------------------------------------------------------------------------
int32_t VISE_CALL on_pause_select(void* user, vise_handle_t /*entry*/)
{
    auto* st = static_cast<PluginState*>(user);
    if (!st)
        return 0;
    std::lock_guard<std::mutex> lock(st->mutex);
    if (st->settings_page_id != 0u) {
        st->open_settings_page_pending = true;
        return 1;
    }
    return 0;
}

void VISE_CALL on_key(void* user, uint32_t vk_code, int32_t down, uint32_t modifiers)
{
    auto* st = static_cast<PluginState*>(user);
    if (!st || !down || (modifiers & VISE_KEY_MOD_REPEAT) != 0u)
        return;
    std::lock_guard<std::mutex> lock(st->mutex);
    if (st->toggle_vk != 0u && vk_code == st->toggle_vk)
        st->pending_toggle_from_key = true;
}

void VISE_CALL on_event(void* user, vise_str_view_t name, vise_str_view_t payload)
{
    auto* st = static_cast<PluginState*>(user);
    if (!st || !name.data)
        return;
    const std::string_view ev(name.data, name.len);
    const std::string body(payload.data ? payload.data : "", payload.len);

    if (ev == "phone_dnd:toggle") {
        set_master_enabled(*st, !g_enabled.load(std::memory_order_acquire));
    } else if (ev == "phone_dnd:set") {
        const bool next = phone_dnd::parse_bool_field(body, "enabled",
                                                      g_enabled.load(std::memory_order_acquire));
        set_master_enabled(*st, next);
    } else if (ev == "phone_dnd:query") {
        std::string json;
        {
            std::lock_guard<std::mutex> lock(st->mutex);
            json = build_status_json_locked(*st);
        }
        emit_changed_event(st->raw_host, json);
    } else if (ev == "phone_dnd:diag") {
        write_full_diagnostics(*st);
    }
}

void VISE_CALL on_tick(void* user, double dt_seconds)
{
    auto* st = static_cast<PluginState*>(user);
    if (!st)
        return;

    // 1. Handle hotkey toggle queued from window thread.
    bool do_key_toggle = false;
    bool do_diag = false;
    {
        std::lock_guard<std::mutex> lock(st->mutex);
        if (st->pending_toggle_from_key) {
            st->pending_toggle_from_key = false;
            do_key_toggle = true;
        }
        if (st->diag_dump_pending) {
            st->diag_dump_pending = false;
            do_diag = true;
        }
    }
    if (do_key_toggle)
        set_master_enabled(*st, !g_enabled.load(std::memory_order_acquire));

    // 2. Bind VISE GameUI bridge (retries every 0.5s until ready).
    if (!st->ui_bound) {
        st->ui_retry_accum += dt_seconds;
        if (st->ui_retry_accum >= 0.5) {
            st->ui_retry_accum = 0.0;
            try_bind_gameui(*st);
        }
    } else {
        poll_gameui_on_script_thread(*st, dt_seconds);
    }

    // 3. Process deferred native clears/hides/audio stops on the script thread.
    process_deferred_native_actions(*st);

    // 4. Optional vise-menu attachment & status refresh.
    if (!st->menu) {
        st->menu_retry_accum += dt_seconds;
        if (st->menu_retry_accum >= 1.0) {
            st->menu_retry_accum = 0.0;
            try_attach_vise_menu(*st);
        }
    } else {
        st->status_refresh_accum += dt_seconds;
        if (st->status_refresh_accum >= 0.5) {
            st->status_refresh_accum = 0.0;
            refresh_menu_status(*st);
        }
    }

    // 5. Periodic diagnostic trace flush.
    if (g_diag_trace.load(std::memory_order_relaxed)) {
        st->trace_flush_accum += dt_seconds;
        if (st->trace_flush_accum >= 0.5) {
            st->trace_flush_accum = 0.0;
            flush_trace_ring(*st);
        }
    }
    if (do_diag)
        write_full_diagnostics(*st);
}

// ---------------------------------------------------------------------------
// Exported C11 Interop API (`phone_dnd_get_api_v1`)
// ---------------------------------------------------------------------------
int32_t VISE_CALL api_is_enabled(void)
{
    return g_enabled.load(std::memory_order_acquire) ? 1 : 0;
}

vise_status_t VISE_CALL api_set_enabled(int32_t enabled)
{
    if (!g_state)
        return VISE_ERR_UNAVAILABLE;
    set_master_enabled(*g_state, enabled != 0);
    return VISE_OK;
}

uint32_t VISE_CALL api_get_active_categories(void)
{
    if (!g_state)
        return 0u;
    std::lock_guard<std::mutex> lock(g_state->mutex);
    return phone_dnd::compute_active_category_mask(g_state->config);
}

uint32_t VISE_CALL api_get_hook_count(void)
{
    return g_hook_count.load(std::memory_order_acquire);
}

uint64_t VISE_CALL api_get_suppressed_count(void)
{
    return g_suppressed_count.load(std::memory_order_acquire);
}

const phone_dnd_api_v1 g_public_api = {
    sizeof(phone_dnd_api_v1),
    PHONE_DND_API_MAJOR,
    PHONE_DND_API_MINOR,
    &api_is_enabled,
    &api_set_enabled,
    &api_get_active_categories,
    &api_get_hook_count,
    &api_get_suppressed_count,
};

} // namespace

extern "C" VISE_PLUGIN_EXPORT const phone_dnd_api_v1* VISE_CALL phone_dnd_get_api_v1(void)
{
    return &g_public_api;
}

VISE_PLUGIN_ENTRY(const vise_host_api_v1* host, vise_plugin_info_v1* info)
{
    if (!host || !info)
        return VISE_ERR_INVALID_ARG;
    const size_t min_host_size =
        offsetof(vise_host_api_v1, unregister_tick) + sizeof(host->unregister_tick);
    if (host->abi_major != VISE_ABI_MAJOR || host->size < min_host_size)
        return VISE_ERR_ABI_MISMATCH;

    info->size = sizeof(*info);
    info->abi_major = VISE_ABI_MAJOR;
    info->abi_minor = (host->abi_minor < VISE_ABI_MINOR) ? host->abi_minor : VISE_ABI_MINOR;
    info->name = vise_str_view_t{"Phone Do Not Disturb", 20u};
    info->version = vise_str_view_t{PHONE_DND_VERSION, std::strlen(PHONE_DND_VERSION)};
    info->author = vise_str_view_t{"gta-vi-mods", 11u};

    if (g_state)
        return VISE_ERR_ALREADY_REGISTERED;

    auto* st = new PluginState{};
    st->raw_host = host;

    const std::filesystem::path base_dir = resolve_plugin_base_dir();
    const std::array<std::filesystem::path, 2> legacy_cfgs = {
        base_dir / "phone_dnd.json",
        base_dir / "mods" / "phone_dnd" / "phone_dnd.json",
    };
    st->config_loc =
        gta6_mods::resolve_user_config(base_dir, "phone_dnd", "phone_dnd.json", legacy_cfgs);
    st->diag_path = base_dir / "phone_dnd_diag.log";
    st->config = st->config_loc.load_path.empty()
                     ? phone_dnd::Config{}
                     : phone_dnd::load_config_file(st->config_loc.load_path);
    if (st->config_loc.needs_persist) {
        (void)gta6_mods::save_user_config_mirrored(
            st->config_loc, phone_dnd::serialize_config_json(st->config));
    }
    st->toggle_vk = phone_dnd::parse_hotkey_vk(st->config.toggle_hotkey);

    // Reset runtime tables cleanly on fresh init.
    for (auto& e : g_bank_table) {
        e.handle.store(-1, std::memory_order_relaxed);
        e.bank_hash.store(0u, std::memory_order_relaxed);
    }
    for (auto& e : g_sound_table) {
        e.handle.store(-1, std::memory_order_relaxed);
        e.bank_hash.store(0u, std::memory_order_relaxed);
        e.cue_hash.store(0u, std::memory_order_relaxed);
    }
    g_hook_count.store(0u, std::memory_order_relaxed);
    g_suppressed_count.store(0u, std::memory_order_relaxed);
    g_social_polls_paused.store(0u, std::memory_order_relaxed);
    g_phone_is_open.store(false, std::memory_order_relaxed);
    publish_atomics_locked(st->config);

    g_state = st;

    // Install 1.0.2.1 suppression hooks (verified build/COFF gated).
    install_hooks_1021(*st);

    // Register Pause -> VISE Plugins -> Do Not Disturb entry if pause_menu is present.
    if (host->register_pause_entry && host->abi_minor >= 5u) {
        vise_pause_entry_desc_v1 pdesc{};
        pdesc.size = VISE_PAUSE_ENTRY_DESC_V15_SIZE;
        pdesc.flags = VISE_PAUSE_ENTRY_FLAG_NONE;
        pdesc.label = vise_str_view_t{"Do Not Disturb", 14u};
        pdesc.on_select = &on_pause_select;
        pdesc.user = st;
        (void)host->register_pause_entry(host->ctx, &pdesc, &st->pause_entry_handle);
    }

    // Register event bus commands.
    if (host->subscribe_event && host->abi_minor >= 3u) {
        auto sub = [&](const char* name, vise_handle_t& out) {
            const vise_str_view_t sv{name, std::strlen(name)};
            (void)host->subscribe_event(host->ctx, sv, &on_event, st, &out);
        };
        sub("phone_dnd:toggle", st->ev_toggle);
        sub("phone_dnd:set", st->ev_set);
        sub("phone_dnd:query", st->ev_query);
        sub("phone_dnd:diag", st->ev_diag);
    }

    // Register optional keyboard hotkey listener.
    if (host->register_key && host->abi_minor >= 4u && st->toggle_vk != 0u)
        (void)host->register_key(host->ctx, &on_key, st, &st->key_handle);

    // Register per-tick driver.
    if (host->register_tick)
        (void)host->register_tick(host->ctx, &on_tick, st, &st->tick_handle);

    log_msg(host, VISE_LOG_INFO,
            st->config.enabled
                ? "phone_dnd: initialized (Do Not Disturb is ON)"
                : "phone_dnd: initialized (Do Not Disturb is OFF — tap phone icon or Settings to enable)");
    return VISE_OK;
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* host)
{
    PluginState* st = g_state;
    g_state = nullptr;
    if (!st)
        return;

    // Stop intercepting immediately before unregistering hooks.
    g_enabled.store(false, std::memory_order_release);
    g_diag_trace.store(false, std::memory_order_release);

    if (host) {
        if (host->unregister_tick && vise_handle_valid(st->tick_handle))
            (void)host->unregister_tick(host->ctx, st->tick_handle);
        if (host->unregister_key && vise_handle_valid(st->key_handle))
            (void)host->unregister_key(host->ctx, st->key_handle);
        if (host->unregister_pause_entry && vise_handle_valid(st->pause_entry_handle))
            (void)host->unregister_pause_entry(host->ctx, st->pause_entry_handle);
        if (host->unsubscribe_event) {
            if (vise_handle_valid(st->ev_toggle))
                (void)host->unsubscribe_event(host->ctx, st->ev_toggle);
            if (vise_handle_valid(st->ev_set))
                (void)host->unsubscribe_event(host->ctx, st->ev_set);
            if (vise_handle_valid(st->ev_query))
                (void)host->unsubscribe_event(host->ctx, st->ev_query);
            if (vise_handle_valid(st->ev_diag))
                (void)host->unsubscribe_event(host->ctx, st->ev_diag);
        }
        if (host->unregister_hook) {
            for (const auto& h : st->hooks) {
                if (h.active && vise_handle_valid(h.handle))
                    (void)host->unregister_hook(host->ctx, h.handle);
            }
        }
    }

    if (st->menu) {
        if (st->menu->unregister_item) {
            const vise_menu_ext_handle_t items[] = {
                st->menu_toggle_master, st->menu_toggle_texts, st->menu_toggle_calls,
                st->menu_toggle_snapmatic, st->menu_toggle_world, st->menu_toggle_audio,
                st->menu_toggle_prompts, st->menu_toggle_diag, st->menu_info_status,
                st->menu_action_diag,
            };
            for (auto h : items) {
                if (h != 0u)
                    (void)st->menu->unregister_item(h);
            }
        }
        if (st->menu->unregister_submenu && st->menu_submenu != 0u)
            (void)st->menu->unregister_submenu(st->menu_submenu);
    }

    g_orig_phone_appended_impl = nullptr;
    g_orig_phone_field_impl = nullptr;
    g_hook_count.store(0u, std::memory_order_release);
    delete st;
}

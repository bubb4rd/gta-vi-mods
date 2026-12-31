#include "money_uncap/api.h"
#include "money_uncap/config.hpp"
#include "money_uncap/vise_menu_ext.h"

#include <gta6_mods/user_config_store.hpp>
#include <vise.hpp>
#include <vise_builtins.hpp>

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
#include <memory>
#include <mutex>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

#ifndef MONEY_UNCAP_VERSION
#define MONEY_UNCAP_VERSION "0.6.0"
#endif

// Forward-compatible native VISE built-in hashes if upstream ever adds them.
constexpr uint64_t kViseGetMoneyCapDisabledHash = 0x564953454D435047ull; // "VISEMCPG"
constexpr uint64_t kViseSetMoneyCapDisabledHash = 0x564953454D435053ull; // "VISEMCPS"

// Binary-verified GTA VI 1.0.2.1 (game_scarlett_master.exe, coff_ts=0x6AF783D4)
// prologues for the three inventory currency cap functions.
constexpr std::array<uint8_t, 12> kPrologueGetItemMaxQty1021 = {
    0x41u, 0x57u, 0x41u, 0x56u, 0x56u, 0x57u,
    0x55u, 0x53u, 0x48u, 0x83u, 0xECu, 0x68u,
};
constexpr std::array<uint8_t, 12> kPrologueCalcContainerSlotRoom1021 = {
    0x41u, 0x57u, 0x41u, 0x56u, 0x41u, 0x55u,
    0x41u, 0x54u, 0x56u, 0x57u, 0x55u, 0x53u,
};
constexpr std::array<uint8_t, 12> kPrologueDbGetItemMaxCount1021 = {
    0x56u, 0x48u, 0x83u, 0xECu, 0x20u, 0x44u,
    0x89u, 0xC6u, 0x4Du, 0x85u, 0xC9u, 0x74u,
};

// Verified 1.0.2.1 read-only diagnostic helper RVAs & prologues.
constexpr uintptr_t kRvaLocalInventory1021       = 0x02EDE700u;
constexpr uintptr_t kRvaQuantitySum1021          = 0x00B1EF00u;
constexpr uintptr_t kRvaGetMaxQtyInPathset1021   = 0x0149E500u;
constexpr uintptr_t kRvaItemDefinition1021       = 0x03338D40u;
constexpr uint32_t  kPathsetBankGoal1021         = money_uncap::kPathsetBankGoal;
constexpr std::array<uint8_t, 8> kPrologueLocalInv1021 = {
    0x48u, 0x8Bu, 0x05u, 0x31u, 0x87u, 0xC7u, 0x07u, 0x48u,
};
constexpr std::array<uint8_t, 7> kPrologueQtySum1021 = {
    0x56u, 0x57u, 0x53u, 0x48u, 0x81u, 0xECu, 0xA0u,
};
constexpr std::array<uint8_t, 9> kPrologueGetMaxQtyPathset1021 = {
    0x56u, 0x57u, 0x48u, 0x81u, 0xECu, 0x98u, 0x00u, 0x00u, 0x00u,
};
constexpr std::array<uint8_t, 8> kPrologueItemDef1021 = {
    0x56u, 0x48u, 0x8Bu, 0x05u, 0x58u, 0xE8u, 0x87u, 0x07u,
};
constexpr std::array<uint8_t, 12> kPrologueTextFindEntry1021 = {
    0x41u, 0x57u, 0x41u, 0x56u, 0x41u, 0x55u,
    0x41u, 0x54u, 0x56u, 0x57u, 0x55u, 0x53u,
};

constexpr std::array<uint32_t, 5> kProtagCurrencyPathsets = {
    money_uncap::kPathsetBank,
    money_uncap::kPathsetBankSecondary,
    money_uncap::kPathsetBankAux,
    money_uncap::kPathsetWallet,
    money_uncap::kPathsetStash,
};

constexpr uintptr_t kMinValidPtr = 0x10000u;
constexpr uintptr_t kMaxUserPtr  = 0x00007FFFFFFEFFFFull;
constexpr uint32_t  kMaxCurrencySlots = 64u;
constexpr uint32_t  kMaxCashCapEntries = 64u;

// Verified 1.0.2.1 DB1 CItemInfoManager layout (*0x0ABB75A0):
//   +0x58 item_arr (stride 0x68, key u32 +0x00, CItemInfo at +0x08), +0x60 u16 item_cnt
//   +0x98 path_arr (stride 0x20, key u32 +0x00, PathDef at +0x08: +0x08 nodes[8B], +0x10 u16 depth), +0xA0 u16 path_cnt
//   +0xB0 pathset_arr (stride 0x20, key u32 +0x00, PathsetDef at +0x08: +0x08 u32* paths, +0x10 u16 cnt), +0xB8 u16 ps_cnt
// CItemInfo:
//   +0x40 CapEntry* cap_arr (stride 0x10: +0x00 i64 max_qty, +0x08 u32 slot_hash)
//   +0x48 u16 cap_cnt
struct alignas(8) SlotQuery1021 {
    uint8_t parent_guid[16];
    uint32_t item_hash;
    uint32_t slot_hash;
};
static_assert(offsetof(SlotQuery1021, item_hash) == 0x10u);
static_assert(offsetof(SlotQuery1021, slot_hash) == 0x14u);

// Lock-free detour state read from whichever game thread evaluates currency limits.
std::atomic<bool> g_remove_money_cap{false};
std::atomic<bool> g_cap_table_protected{false};
std::atomic<int64_t> g_uncap_ceiling{money_uncap::kMaxSafeCeiling};
std::atomic<int32_t> g_backend_mode{MONEY_UNCAP_MODE_STANDBY};
std::atomic<uintptr_t> g_image_base{0u};

struct ProtectedCapSlot {
    uint32_t slot_hash = 0u;
    int64_t orig_max_qty = 0;
    int64_t protected_qty = 0;
};
ProtectedCapSlot g_protected_slots[kMaxCashCapEntries]{};
uint32_t g_protected_slot_count = 0u;

// Lock-free resolved protagonist currency leaf slot hashes (from DB1 pathsets,
// excluding BuckMe Offshore Invest / Family Goal slots from kPathsetBankGoal).
// State: 0 = uninitialized, 1 = resolving, 2 = ready.
std::atomic<int> g_slots_state{0};
uint32_t g_currency_slots[kMaxCurrencySlots]{};
uint32_t g_currency_slot_count = 0u;
uint32_t g_excluded_goal_slot_count = 0u;

// Lock-free diagnostic call-trace table for CURRENCY_CASH cap queries (up to 64 unique keys).
constexpr uint32_t kMaxCapTraceEntries = 64u;
struct CapTraceEntry {
    std::atomic<uint64_t> key{0ull}; // (hook_id << 32) | slot_hash; 0 = empty, 1 = claiming
    std::atomic<int64_t> vanilla_val{0};
    std::atomic<int64_t> returned_val{0};
    std::atomic<int64_t> extra_val{0};
    std::atomic<uint32_t> hits{0u};
};
CapTraceEntry g_cap_trace[kMaxCapTraceEntries]{};

void record_cap_trace(uint32_t hook_id, uint32_t slot_hash,
                      int64_t vanilla_val, int64_t returned_val, int64_t extra_val) noexcept
{
    const uint64_t k = (static_cast<uint64_t>(hook_id) << 32u) | static_cast<uint64_t>(slot_hash);
    if (k <= 1ull)
        return;
    for (uint32_t i = 0u; i < kMaxCapTraceEntries; ++i) {
        uint64_t cur = g_cap_trace[i].key.load(std::memory_order_acquire);
        if (cur == k) {
            g_cap_trace[i].vanilla_val.store(vanilla_val, std::memory_order_relaxed);
            g_cap_trace[i].returned_val.store(returned_val, std::memory_order_relaxed);
            g_cap_trace[i].extra_val.store(extra_val, std::memory_order_relaxed);
            g_cap_trace[i].hits.fetch_add(1u, std::memory_order_relaxed);
            return;
        }
        if (cur == 0ull) {
            if (g_cap_trace[i].key.compare_exchange_strong(cur, 1ull, std::memory_order_acq_rel)) {
                g_cap_trace[i].vanilla_val.store(vanilla_val, std::memory_order_relaxed);
                g_cap_trace[i].returned_val.store(returned_val, std::memory_order_relaxed);
                g_cap_trace[i].extra_val.store(extra_val, std::memory_order_relaxed);
                g_cap_trace[i].hits.store(1u, std::memory_order_relaxed);
                g_cap_trace[i].key.store(k, std::memory_order_release);
                return;
            }
            if (cur == k) {
                g_cap_trace[i].hits.fetch_add(1u, std::memory_order_relaxed);
                return;
            }
        }
    }
}

// Verified 1.0.2.1 hook function types & trampolines.
using GetItemMaxQtyFn = int64_t(uint32_t override_group_count,
                                const void* override_groups,
                                uint32_t item_hash,
                                const uint8_t* parent_guid,
                                uint32_t slot_hash);
using CalcContainerSlotRoomFn = int64_t(const SlotQuery1021* query,
                                        void* tx_view,
                                        uint8_t* out_unlimited,
                                        int64_t* out_slot_max_units);
using DbGetItemMaxCountFn = int64_t(void* db_mgr,
                                    uint32_t item_hash,
                                    uint32_t slot_hash,
                                    const void* item_info);

GetItemMaxQtyFn* g_orig_get_item_max_qty = nullptr;
CalcContainerSlotRoomFn* g_orig_calc_container_slot_room = nullptr;
DbGetItemMaxCountFn* g_orig_db_get_item_max_count = nullptr;

bool valid_aligned_ptr(const void* ptr) noexcept
{
    const auto addr = reinterpret_cast<uintptr_t>(ptr);
    return addr >= kMinValidPtr && addr < kMaxUserPtr && (addr & 0x7u) == 0u;
}

bool valid_ptr_4(const void* ptr) noexcept
{
    const auto addr = reinterpret_cast<uintptr_t>(ptr);
    return addr >= kMinValidPtr && addr < kMaxUserPtr && (addr & 0x3u) == 0u;
}

bool valid_ptr_1(const void* ptr) noexcept
{
    const auto addr = reinterpret_cast<uintptr_t>(ptr);
    return addr >= kMinValidPtr && addr < kMaxUserPtr;
}

#ifdef _WIN32
const uint8_t* db1_bsearch_row_unguarded(const uint8_t* arr, uint16_t cnt,
                                         std::size_t stride, uint32_t key) noexcept
{
    if (!valid_aligned_ptr(arr) || cnt == 0u)
        return nullptr;
    uint32_t lo = 0u;
    uint32_t hi = static_cast<uint32_t>(cnt);
    while (lo < hi) {
        const uint32_t mid = lo + ((hi - lo) >> 1u);
        const uint8_t* row = arr + static_cast<std::size_t>(mid) * stride;
        uint32_t cur = 0u;
        std::memcpy(&cur, row, sizeof(cur));
        if (cur == key)
            return row;
        if (cur < key)
            lo = mid + 1u;
        else
            hi = mid;
    }
    return nullptr;
}

bool seh_resolve_currency_slots_1021(uintptr_t image_base,
                                     uint32_t out_slots[kMaxCurrencySlots],
                                     uint32_t* out_count,
                                     uint32_t* out_excluded_count) noexcept
{
    *out_count = 0u;
    if (out_excluded_count)
        *out_excluded_count = 0u;
    if (image_base == 0u)
        return false;
    __try {
        const uint8_t* db1 = nullptr;
        std::memcpy(&db1,
                    reinterpret_cast<const void*>(image_base + money_uncap::kRvaItemDb1RootPtr1021),
                    sizeof(db1));
        if (!valid_aligned_ptr(db1))
            return false;

        const uint8_t* path_arr = nullptr;
        uint16_t path_cnt = 0u;
        const uint8_t* ps_arr = nullptr;
        uint16_t ps_cnt = 0u;
        std::memcpy(&path_arr, db1 + 0x98u, sizeof(path_arr));
        std::memcpy(&path_cnt, db1 + 0xA0u, sizeof(path_cnt));
        std::memcpy(&ps_arr, db1 + 0xB0u, sizeof(ps_arr));
        std::memcpy(&ps_cnt, db1 + 0xB8u, sizeof(ps_cnt));
        if (!valid_aligned_ptr(path_arr) || path_cnt == 0u ||
            !valid_aligned_ptr(ps_arr) || ps_cnt == 0u) {
            return false;
        }

        // First collect all leaf slots belonging to BuckMe Offshore Invest / Family Goal
        // (PATHSET_BANK_GOAL 0x54A4FBDB, including 0x937A1270 shared with BANK[2]) so we
        // never alter the vanilla $2,000,000 Offshore Invest goal.
        uint32_t excluded[32]{};
        uint32_t excluded_cnt = 0u;
        if (const uint8_t* goal_row =
                db1_bsearch_row_unguarded(ps_arr, ps_cnt, 0x20u, money_uncap::kPathsetBankGoal)) {
            const uint8_t* gdef = goal_row + 0x08u;
            const uint32_t* gpaths = nullptr;
            uint16_t gp_cnt = 0u;
            std::memcpy(&gpaths, gdef + 0x08u, sizeof(gpaths));
            std::memcpy(&gp_cnt, gdef + 0x10u, sizeof(gp_cnt));
            if (valid_ptr_4(gpaths) && gp_cnt > 0u && gp_cnt <= 32u) {
                for (uint16_t pi = 0u; pi < gp_cnt; ++pi) {
                    uint32_t ph = 0u;
                    std::memcpy(&ph, gpaths + pi, sizeof(ph));
                    const uint8_t* p_row = db1_bsearch_row_unguarded(path_arr, path_cnt, 0x20u, ph);
                    if (!p_row)
                        continue;
                    const uint8_t* pdef = p_row + 0x08u;
                    const uint8_t* nodes = nullptr;
                    uint16_t depth = 0u;
                    std::memcpy(&nodes, pdef + 0x08u, sizeof(nodes));
                    std::memcpy(&depth, pdef + 0x10u, sizeof(depth));
                    if (!valid_ptr_4(nodes) || depth == 0u || depth > 32u)
                        continue;
                    uint32_t leaf_slot = 0u;
                    std::memcpy(&leaf_slot, nodes + static_cast<std::size_t>(depth - 1u) * 8u + 4u,
                                sizeof(leaf_slot));
                    if (leaf_slot != 0u && excluded_cnt < 32u)
                        excluded[excluded_cnt++] = leaf_slot;
                }
            }
        }
        if (out_excluded_count)
            *out_excluded_count = excluded_cnt;

        uint32_t count = 0u;
        for (uint32_t psi = 0u; psi < kProtagCurrencyPathsets.size(); ++psi) {
            const uint8_t* ps_row =
                db1_bsearch_row_unguarded(ps_arr, ps_cnt, 0x20u, kProtagCurrencyPathsets[psi]);
            if (!ps_row)
                continue;
            const uint8_t* def = ps_row + 0x08u;
            const uint32_t* path_hashes = nullptr;
            uint16_t ph_cnt = 0u;
            std::memcpy(&path_hashes, def + 0x08u, sizeof(path_hashes));
            std::memcpy(&ph_cnt, def + 0x10u, sizeof(ph_cnt));
            if (!valid_ptr_4(path_hashes) || ph_cnt == 0u || ph_cnt > 64u)
                continue;

            for (uint16_t pi = 0u; pi < ph_cnt; ++pi) {
                uint32_t path_hash = 0u;
                std::memcpy(&path_hash, path_hashes + pi, sizeof(path_hash));
                const uint8_t* p_row =
                    db1_bsearch_row_unguarded(path_arr, path_cnt, 0x20u, path_hash);
                if (!p_row)
                    continue;
                const uint8_t* pdef = p_row + 0x08u;
                const uint8_t* nodes = nullptr;
                uint16_t depth = 0u;
                std::memcpy(&nodes, pdef + 0x08u, sizeof(nodes));
                std::memcpy(&depth, pdef + 0x10u, sizeof(depth));
                if (!valid_ptr_4(nodes) || depth == 0u || depth > 32u)
                    continue;

                // Leaf PathNode[depth - 1]: +0x00 item/step hash, +0x04 slot_hash
                uint32_t leaf_slot = 0u;
                std::memcpy(&leaf_slot, nodes + static_cast<std::size_t>(depth - 1u) * 8u + 4u,
                            sizeof(leaf_slot));
                if (leaf_slot == 0u)
                    continue;

                bool is_goal_slot = false;
                for (uint32_t e = 0u; e < excluded_cnt; ++e) {
                    if (excluded[e] == leaf_slot) {
                        is_goal_slot = true;
                        break;
                    }
                }
                if (is_goal_slot)
                    continue;

                bool seen = false;
                for (uint32_t k = 0u; k < count; ++k) {
                    if (out_slots[k] == leaf_slot) {
                        seen = true;
                        break;
                    }
                }
                if (!seen && count < kMaxCurrencySlots)
                    out_slots[count++] = leaf_slot;
            }
        }
        *out_count = count;
        return count > 0u;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *out_count = 0u;
        return false;
    }
}

struct CashCapRowSnapshot {
    uint32_t slot_hash = 0u;
    int64_t max_qty = 0;
};

struct CashCapTableProbe {
    uintptr_t item_info_ptr = 0u;
    uintptr_t cap_arr_ptr = 0u;
    uint32_t count = 0u;
    bool writable = false;
    CashCapRowSnapshot rows[kMaxCashCapEntries]{};
};

bool is_writable_mem(const void* addr, std::size_t size) noexcept
{
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(addr, &mbi, sizeof(mbi)) == 0)
        return false;
    const uintptr_t start = reinterpret_cast<uintptr_t>(addr);
    const uintptr_t end = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    constexpr DWORD rw = PAGE_READWRITE | PAGE_EXECUTE_READWRITE;
    return mbi.State == MEM_COMMIT && (mbi.Protect & rw) != 0 &&
           (mbi.Protect & PAGE_GUARD) == 0 && start + size <= end;
}

bool seh_read_cash_cap_table_1021(uintptr_t image_base, CashCapTableProbe* out) noexcept
{
    std::memset(out, 0, sizeof(*out));
    if (image_base == 0u)
        return false;
    __try {
        const uint8_t* db1 = nullptr;
        std::memcpy(&db1,
                    reinterpret_cast<const void*>(image_base + money_uncap::kRvaItemDb1RootPtr1021),
                    sizeof(db1));
        if (!valid_aligned_ptr(db1))
            return false;

        const uint8_t* item_arr = nullptr;
        uint16_t item_cnt = 0u;
        std::memcpy(&item_arr, db1 + 0x58u, sizeof(item_arr));
        std::memcpy(&item_cnt, db1 + 0x60u, sizeof(item_cnt));
        const uint8_t* row = db1_bsearch_row_unguarded(item_arr, item_cnt, 0x68u,
                                                       money_uncap::kCurrencyCashHash);
        if (!row)
            return false;

        const uint8_t* p_info = row + 0x08u;
        const uint8_t* cap_arr = nullptr;
        uint16_t cap_cnt = 0u;
        std::memcpy(&cap_arr, p_info + 0x40u, sizeof(cap_arr));
        std::memcpy(&cap_cnt, p_info + 0x48u, sizeof(cap_cnt));
        if (!valid_aligned_ptr(cap_arr) || cap_cnt == 0u)
            return false;

        const uint32_t n = std::min<uint32_t>(cap_cnt, kMaxCashCapEntries);
        out->item_info_ptr = reinterpret_cast<uintptr_t>(p_info);
        out->cap_arr_ptr = reinterpret_cast<uintptr_t>(cap_arr);
        out->count = n;
        out->writable = is_writable_mem(cap_arr, static_cast<std::size_t>(n) * 16u);
        for (uint32_t i = 0u; i < n; ++i) {
            const uint8_t* ent = cap_arr + static_cast<std::size_t>(i) * 16u;
            std::memcpy(&out->rows[i].max_qty, ent + 0x00u, sizeof(int64_t));
            std::memcpy(&out->rows[i].slot_hash, ent + 0x08u, sizeof(uint32_t));
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        std::memset(out, 0, sizeof(*out));
        return false;
    }
}

bool seh_write_cap_entry_qty(uintptr_t cap_arr_ptr, uint32_t index, int64_t new_qty) noexcept
{
    if (cap_arr_ptr < kMinValidPtr || index >= kMaxCashCapEntries)
        return false;
    __try {
        uint8_t* ent = reinterpret_cast<uint8_t*>(cap_arr_ptr) + static_cast<std::size_t>(index) * 16u;
        if (!is_writable_mem(ent, sizeof(int64_t)))
            return false;
        std::memcpy(ent, &new_qty, sizeof(int64_t));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

struct PathsetDiagRow {
    uint32_t path_hash = 0u;
    uint16_t depth = 0u;
    uint32_t leaf_slot = 0u;
};

struct PathsetDiagResult {
    bool found = false;
    uintptr_t def_ptr = 0u;
    uint32_t count = 0u;
    PathsetDiagRow rows[32]{};
};

void seh_probe_pathset_diag_1021(uintptr_t image_base, uint32_t pathset_hash,
                                 PathsetDiagResult* out) noexcept
{
    std::memset(out, 0, sizeof(*out));
    if (image_base == 0u)
        return;
    __try {
        const uint8_t* db1 = nullptr;
        std::memcpy(&db1,
                    reinterpret_cast<const void*>(image_base + money_uncap::kRvaItemDb1RootPtr1021),
                    sizeof(db1));
        if (!valid_aligned_ptr(db1))
            return;

        const uint8_t* path_arr = nullptr;
        uint16_t path_cnt = 0u;
        const uint8_t* ps_arr = nullptr;
        uint16_t ps_cnt = 0u;
        std::memcpy(&path_arr, db1 + 0x98u, sizeof(path_arr));
        std::memcpy(&path_cnt, db1 + 0xA0u, sizeof(path_cnt));
        std::memcpy(&ps_arr, db1 + 0xB0u, sizeof(ps_arr));
        std::memcpy(&ps_cnt, db1 + 0xB8u, sizeof(ps_cnt));

        const uint8_t* ps_row = db1_bsearch_row_unguarded(ps_arr, ps_cnt, 0x20u, pathset_hash);
        if (!ps_row)
            return;
        const uint8_t* def = ps_row + 0x08u;
        out->found = true;
        out->def_ptr = reinterpret_cast<uintptr_t>(def);

        const uint32_t* path_hashes = nullptr;
        uint16_t ph_cnt = 0u;
        std::memcpy(&path_hashes, def + 0x08u, sizeof(path_hashes));
        std::memcpy(&ph_cnt, def + 0x10u, sizeof(ph_cnt));
        if (!valid_ptr_4(path_hashes) || ph_cnt == 0u)
            return;

        const uint32_t n = std::min<uint32_t>(ph_cnt, 32u);
        for (uint32_t i = 0u; i < n; ++i) {
            uint32_t ph = 0u;
            std::memcpy(&ph, path_hashes + i, sizeof(ph));
            out->rows[i].path_hash = ph;
            const uint8_t* p_row = db1_bsearch_row_unguarded(path_arr, path_cnt, 0x20u, ph);
            if (p_row) {
                const uint8_t* pdef = p_row + 0x08u;
                const uint8_t* nodes = nullptr;
                uint16_t depth = 0u;
                std::memcpy(&nodes, pdef + 0x08u, sizeof(nodes));
                std::memcpy(&depth, pdef + 0x10u, sizeof(depth));
                out->rows[i].depth = depth;
                if (valid_ptr_4(nodes) && depth > 0u && depth <= 32u) {
                    std::memcpy(&out->rows[i].leaf_slot,
                                nodes + static_cast<std::size_t>(depth - 1u) * 8u + 4u,
                                sizeof(uint32_t));
                }
            }
        }
        out->count = n;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        std::memset(out, 0, sizeof(*out));
    }
}

struct LiveCashStackDiag {
    int32_t root_idx = -1;
    uint32_t depth = 0u;
    uint32_t slot_hash = 0u;
    uint32_t parent_item_hash = 0u;
    int64_t quantity = 0;
    int32_t parent_slot_max_units = -2; // -2 = no SlotDef found
    int16_t parent_slot_max_stacks = -2;
    int64_t orig_max_qty = -2;
};

struct LivePathsetSumDiag {
    uint32_t pathset = 0u;
    int64_t qty_sum = -1;
    int64_t max_qty_sum = -1;
};

struct LiveInventoryDiagResult {
    bool inv_ok = false;
    uint32_t override_group_cnt = 0u;
    uint32_t stack_count = 0u;
    LiveCashStackDiag stacks[32]{};
    uint32_t pathset_count = 0u;
    LivePathsetSumDiag pathsets[8]{};
};

void walk_cash_stacks_unguarded(const uint8_t* item, int32_t root_idx, uint32_t depth,
                                uint32_t ovr_cnt, const void* ovr_ptr,
                                uintptr_t visited[512], uint32_t* visited_cnt,
                                LiveInventoryDiagResult* out) noexcept
{
    if (!valid_aligned_ptr(item) || depth > 6u || *visited_cnt >= 512u)
        return;
    const auto addr = reinterpret_cast<uintptr_t>(item);
    for (uint32_t i = 0u; i < *visited_cnt; ++i) {
        if (visited[i] == addr)
            return;
    }
    visited[(*visited_cnt)++] = addr;

    const uint8_t* p_info = nullptr;
    std::memcpy(&p_info, item + 0x38u, sizeof(p_info));
    uint32_t item_hash = 0u;
    if (valid_aligned_ptr(p_info)) {
        std::memcpy(&item_hash, p_info + 0x08u, sizeof(item_hash));
    }
    // Skip massive wardrobe (0x350BCC77) & weapon loadout (0x7A2BBA25) trees.
    if (item_hash == 0x350BCC77u || item_hash == 0x7A2BBA25u)
        return;

    if (item_hash == money_uncap::kCurrencyCashHash && out->stack_count < 32u) {
        auto& s = out->stacks[out->stack_count++];
        s.root_idx = root_idx;
        s.depth = depth;
        std::memcpy(&s.quantity, item + 0x18u, sizeof(s.quantity));
        std::memcpy(&s.slot_hash, item + 0x40u, sizeof(s.slot_hash));
        s.parent_slot_max_units = -2;
        s.parent_slot_max_stacks = -2;
        s.orig_max_qty = -2;

        const uint8_t* parent = nullptr;
        std::memcpy(&parent, item + 0x30u, sizeof(parent));
        if (valid_aligned_ptr(parent)) {
            const uint8_t* pp_info = nullptr;
            std::memcpy(&pp_info, parent + 0x38u, sizeof(pp_info));
            if (valid_aligned_ptr(pp_info)) {
                std::memcpy(&s.parent_item_hash, pp_info + 0x08u, sizeof(s.parent_item_hash));
                const uint8_t* slot_tbl = nullptr;
                std::memcpy(&slot_tbl, pp_info + 0x00u, sizeof(slot_tbl));
                if (valid_aligned_ptr(slot_tbl)) {
                    uint16_t scnt = 0u;
                    const uint8_t* sarr = nullptr;
                    std::memcpy(&scnt, slot_tbl + 0x20u, sizeof(scnt));
                    std::memcpy(&sarr, slot_tbl + 0x18u, sizeof(sarr));
                    if (scnt > 0u && scnt <= 256u && valid_ptr_4(sarr)) {
                        for (uint16_t si = 0u; si < scnt; ++si) {
                            const uint8_t* ent = sarr + static_cast<std::size_t>(si) * 12u;
                            uint32_t sh = 0u;
                            std::memcpy(&sh, ent + 0x00u, sizeof(sh));
                            if (sh == s.slot_hash) {
                                std::memcpy(&s.parent_slot_max_stacks, ent + 0x04u, sizeof(int16_t));
                                std::memcpy(&s.parent_slot_max_units, ent + 0x08u, sizeof(int32_t));
                                break;
                            }
                        }
                    }
                }
            }
            if (g_orig_get_item_max_qty) {
                uint8_t pguid[16]{};
                std::memcpy(pguid, parent + 0x20u, sizeof(pguid));
                s.orig_max_qty = g_orig_get_item_max_qty(
                    ovr_cnt, ovr_ptr, money_uncap::kCurrencyCashHash, pguid, s.slot_hash);
            }
        }
    }

    uint16_t ch_cnt = 0u;
    const uint8_t* const* ch_arr = nullptr;
    std::memcpy(&ch_arr, item + 0x08u, sizeof(ch_arr));
    std::memcpy(&ch_cnt, item + 0x10u, sizeof(ch_cnt));
    if (ch_cnt > 0u && ch_cnt <= 256u && valid_aligned_ptr(ch_arr)) {
        for (uint16_t i = 0u; i < ch_cnt; ++i) {
            const uint8_t* child = nullptr;
            std::memcpy(&child, ch_arr + i, sizeof(child));
            walk_cash_stacks_unguarded(child, root_idx, depth + 1u, ovr_cnt, ovr_ptr,
                                       visited, visited_cnt, out);
        }
    }
}

void seh_probe_live_inventory_diag_1021(uintptr_t image_base,
                                        LiveInventoryDiagResult* out) noexcept
{
    std::memset(out, 0, sizeof(*out));
    if (image_base == 0u)
        return;
    __try {
        if (std::memcmp(reinterpret_cast<const void*>(image_base + kRvaLocalInventory1021),
                        kPrologueLocalInv1021.data(), kPrologueLocalInv1021.size()) != 0) {
            return;
        }
        using LocalInvFn = void* (*)();
        void* const inv = reinterpret_cast<LocalInvFn>(image_base + kRvaLocalInventory1021)();
        if (!valid_aligned_ptr(inv))
            return;
        out->inv_ok = true;

        const auto* inv_b = static_cast<const uint8_t*>(inv);
        uint32_t ovr_cnt = 0u;
        const void* ovr_ptr = nullptr;
        std::memcpy(&ovr_cnt, inv_b + 0x178u, sizeof(ovr_cnt));
        std::memcpy(&ovr_ptr, inv_b + 0x180u, sizeof(ovr_ptr));
        out->override_group_cnt = ovr_cnt;

        uintptr_t visited[512]{};
        uint32_t visited_cnt = 0u;
        for (int32_t r = 0; r < 13; ++r) {
            const uint8_t* root = nullptr;
            std::memcpy(&root, inv_b + 0x70u + static_cast<std::size_t>(r) * 8u, sizeof(root));
            if (valid_aligned_ptr(root)) {
                walk_cash_stacks_unguarded(root, r, 0u, ovr_cnt, ovr_ptr,
                                           visited, &visited_cnt, out);
            }
        }

        const bool has_qsum =
            std::memcmp(reinterpret_cast<const void*>(image_base + kRvaQuantitySum1021),
                        kPrologueQtySum1021.data(), kPrologueQtySum1021.size()) == 0;
        const bool has_maxps =
            std::memcmp(reinterpret_cast<const void*>(image_base + kRvaGetMaxQtyInPathset1021),
                        kPrologueGetMaxQtyPathset1021.data(), kPrologueGetMaxQtyPathset1021.size()) == 0;
        const bool has_idef =
            std::memcmp(reinterpret_cast<const void*>(image_base + kRvaItemDefinition1021),
                        kPrologueItemDef1021.data(), kPrologueItemDef1021.size()) == 0;

        using QtySumFn = int64_t (*)(void*, uint32_t, uint32_t);
        using MaxPsFn = int64_t (*)(void*, uint32_t, const void*);
        using ItemDefFn = const void* (*)(uint32_t);
        auto qty_sum = reinterpret_cast<QtySumFn>(image_base + kRvaQuantitySum1021);
        auto max_ps = reinterpret_cast<MaxPsFn>(image_base + kRvaGetMaxQtyInPathset1021);
        auto item_def = reinterpret_cast<ItemDefFn>(image_base + kRvaItemDefinition1021);

        const uint32_t ps_list[6] = {
            money_uncap::kPathsetBank,
            kPathsetBankGoal1021,
            money_uncap::kPathsetBankSecondary,
            money_uncap::kPathsetBankAux,
            money_uncap::kPathsetWallet,
            money_uncap::kPathsetStash,
        };
        out->pathset_count = 6u;
        for (uint32_t i = 0u; i < 6u; ++i) {
            out->pathsets[i].pathset = ps_list[i];
            out->pathsets[i].qty_sum =
                has_qsum ? qty_sum(inv, money_uncap::kCurrencyCashHash, ps_list[i]) : -1;
            if (has_maxps && has_idef) {
                const void* def = item_def(ps_list[i]);
                out->pathsets[i].max_qty_sum =
                    def ? max_ps(inv, money_uncap::kCurrencyCashHash, def) : -1;
            } else {
                out->pathsets[i].max_qty_sum = -1;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // Keep whatever was safely collected before any fault.
    }
}

struct BuckMeTextSample {
    uint32_t hash = 0u;
    uint32_t pool_slot = 0u;
    bool in_buckme_block = false;
    bool is_limit_label = false;
    char text[96]{};
};

struct BuckMeTextScanResult {
    bool pool_ok = false;
    uint32_t tables_scanned = 0u;
    uint32_t buckme_tables_found = 0u;
    uint32_t limit_hash_count = 0u;
    uint32_t limit_hashes[16]{};
    uint32_t sample_count = 0u;
    BuckMeTextSample samples[40]{};
};

size_t bounded_cstr_len_unguarded(const char* s, size_t max_len) noexcept
{
    if (!valid_ptr_1(s))
        return 0u;
    size_t n = 0u;
    while (n < max_len && s[n] != '\0')
        ++n;
    return n;
}

void seh_scan_buckme_text_labels_1021(uintptr_t image_base,
                                      bool collect_diag_samples,
                                      BuckMeTextScanResult* out) noexcept
{
    std::memset(out, 0, sizeof(*out));
    if (image_base == 0u)
        return;
    __try {
        if (std::memcmp(
                reinterpret_cast<const void*>(image_base + money_uncap::kRvaTextFindEntry1021),
                kPrologueTextFindEntry1021.data(),
                kPrologueTextFindEntry1021.size()) != 0) {
            return;
        }
        const uint8_t* pool =
            reinterpret_cast<const uint8_t*>(image_base + money_uncap::kRvaTextTablePool1021);
        const uint8_t* base_data = nullptr;
        uint32_t stride = 0u;
        uint32_t capacity = 0u;
        const uint8_t* bitmap = nullptr;
        std::memcpy(&base_data, pool + 0x38u, sizeof(base_data));
        std::memcpy(&stride, pool + 0x40u, sizeof(stride));
        std::memcpy(&capacity, pool + 0x44u, sizeof(capacity));
        std::memcpy(&bitmap, pool + 0x60u, sizeof(bitmap));
        if (!valid_aligned_ptr(base_data) || !valid_ptr_1(bitmap) ||
            stride < 8u || stride > 256u || capacity == 0u || capacity > 65536u) {
            return;
        }
        out->pool_ok = true;

        auto push_limit_hash = [&](uint32_t h) {
            for (uint32_t i = 0u; i < out->limit_hash_count; ++i) {
                if (out->limit_hashes[i] == h)
                    return;
            }
            if (out->limit_hash_count < 16u)
                out->limit_hashes[out->limit_hash_count++] = h;
        };

        auto push_sample = [&](uint32_t h, uint32_t slot, bool in_bm, bool is_lim,
                               std::string_view sv) {
            if (!collect_diag_samples || out->sample_count >= 40u)
                return;
            for (uint32_t i = 0u; i < out->sample_count; ++i) {
                if (out->samples[i].hash == h && out->samples[i].pool_slot == slot)
                    return;
            }
            auto& dst = out->samples[out->sample_count++];
            dst.hash = h;
            dst.pool_slot = slot;
            dst.in_buckme_block = in_bm;
            dst.is_limit_label = is_lim;
            const size_t copy_n = std::min<size_t>(sv.size(), sizeof(dst.text) - 1u);
            std::memcpy(dst.text, sv.data(), copy_n);
            dst.text[copy_n] = '\0';
        };

        for (uint32_t idx = 0u; idx < capacity; ++idx) {
            if ((bitmap[idx >> 3u] & static_cast<uint8_t>(1u << (idx & 7u))) == 0u)
                continue;
            const uint8_t* p1 = nullptr;
            std::memcpy(&p1, base_data + static_cast<size_t>(idx) * stride, sizeof(p1));
            if (!valid_aligned_ptr(p1))
                continue;
            const uint8_t* st = nullptr;
            std::memcpy(&st, p1, sizeof(st));
            if (!valid_aligned_ptr(st))
                continue;

            uint32_t group_cnt = 0u;
            const uint8_t* groups = nullptr;
            std::memcpy(&group_cnt, st + 0x00u, sizeof(group_cnt));
            std::memcpy(&groups, st + 0x08u, sizeof(groups));
            if (group_cnt == 0u || group_cnt > 65536u || (group_cnt & (group_cnt - 1u)) != 0u ||
                !valid_aligned_ptr(groups)) {
                continue;
            }
            ++out->tables_scanned;

            // Pass 1: Check whether this GXT2 SwissTable contains a BuckMe anchor string.
            bool is_buckme_table = false;
            for (uint32_t g = 0u; g < group_cnt && !is_buckme_table; ++g) {
                const uint8_t* grp = groups + static_cast<size_t>(g) * 0x110u;
                for (uint32_t k = 0u; k < 16u; ++k) {
                    const int8_t ctrl = static_cast<int8_t>(grp[k]);
                    if (ctrl < 0)
                        continue;
                    uint32_t h = 0u;
                    const uint8_t* entry = nullptr;
                    std::memcpy(&h, grp + 0x10u + static_cast<size_t>(k) * 0x10u, sizeof(h));
                    if ((h & 0x7Fu) != static_cast<uint32_t>(ctrl))
                        continue;
                    std::memcpy(&entry, grp + 0x18u + static_cast<size_t>(k) * 0x10u, sizeof(entry));
                    if (!valid_aligned_ptr(entry))
                        continue;
                    const char* words = nullptr;
                    std::memcpy(&words, entry + 0x08u, sizeof(words));
                    const size_t len = bounded_cstr_len_unguarded(words, 95u);
                    if (len == 0u)
                        continue;
                    const std::string_view sv(words, len);
                    if (money_uncap::is_buckme_anchor_text(sv)) {
                        is_buckme_table = true;
                        break;
                    }
                }
            }

            if (is_buckme_table) {
                ++out->buckme_tables_found;
                // Pass 2: Extract BuckMe limit pill template label(s) from this BuckMe table.
                for (uint32_t g = 0u; g < group_cnt; ++g) {
                    const uint8_t* grp = groups + static_cast<size_t>(g) * 0x110u;
                    for (uint32_t k = 0u; k < 16u; ++k) {
                        const int8_t ctrl = static_cast<int8_t>(grp[k]);
                        if (ctrl < 0)
                            continue;
                        uint32_t h = 0u;
                        const uint8_t* entry = nullptr;
                        std::memcpy(&h, grp + 0x10u + static_cast<size_t>(k) * 0x10u, sizeof(h));
                        if ((h & 0x7Fu) != static_cast<uint32_t>(ctrl))
                            continue;
                        std::memcpy(&entry, grp + 0x18u + static_cast<size_t>(k) * 0x10u, sizeof(entry));
                        if (!valid_aligned_ptr(entry))
                            continue;
                        const char* words = nullptr;
                        std::memcpy(&words, entry + 0x08u, sizeof(words));
                        const size_t len = bounded_cstr_len_unguarded(words, 95u);
                        if (len == 0u)
                            continue;
                        const std::string_view sv(words, len);
                        const bool is_lim = money_uncap::is_buckme_limit_label_text(sv);
                        if (is_lim)
                            push_limit_hash(h);
                        if (collect_diag_samples &&
                            (is_lim ||
                             sv.find("Limit") != std::string_view::npos ||
                             sv.find("Max") != std::string_view::npos ||
                             sv.find("Goal") != std::string_view::npos ||
                             sv.find("Buck") != std::string_view::npos ||
                             sv.find("Checking") != std::string_view::npos ||
                             sv.find("Offshore") != std::string_view::npos)) {
                            push_sample(h, idx, true, is_lim, sv);
                        }
                    }
                }
            } else if (collect_diag_samples && out->sample_count < 32u) {
                // Diagnostics-only scan for any "Limit ~..." label outside BuckMe blocks.
                for (uint32_t g = 0u; g < group_cnt && out->sample_count < 32u; ++g) {
                    const uint8_t* grp = groups + static_cast<size_t>(g) * 0x110u;
                    for (uint32_t k = 0u; k < 16u && out->sample_count < 32u; ++k) {
                        const int8_t ctrl = static_cast<int8_t>(grp[k]);
                        if (ctrl < 0)
                            continue;
                        uint32_t h = 0u;
                        const uint8_t* entry = nullptr;
                        std::memcpy(&h, grp + 0x10u + static_cast<size_t>(k) * 0x10u, sizeof(h));
                        if ((h & 0x7Fu) != static_cast<uint32_t>(ctrl))
                            continue;
                        std::memcpy(&entry, grp + 0x18u + static_cast<size_t>(k) * 0x10u, sizeof(entry));
                        if (!valid_aligned_ptr(entry))
                            continue;
                        const char* words = nullptr;
                        std::memcpy(&words, entry + 0x08u, sizeof(words));
                        const size_t len = bounded_cstr_len_unguarded(words, 95u);
                        if (len == 0u)
                            continue;
                        const std::string_view sv(words, len);
                        if (money_uncap::is_buckme_limit_label_text(sv)) {
                            push_sample(h, idx, false, true, sv);
                        }
                    }
                }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // Keep whatever was safely collected before any fault.
    }
}
#endif

void ensure_currency_slots_resolved() noexcept
{
#ifdef _WIN32
    if (g_slots_state.load(std::memory_order_acquire) == 2)
        return;
    const uintptr_t base = g_image_base.load(std::memory_order_acquire);
    if (base == 0u)
        return;
    int expected = 0;
    if (!g_slots_state.compare_exchange_strong(expected, 1, std::memory_order_acq_rel))
        return;

    uint32_t tmp[kMaxCurrencySlots]{};
    uint32_t cnt = 0u;
    uint32_t excl_cnt = 0u;
    if (seh_resolve_currency_slots_1021(base, tmp, &cnt, &excl_cnt) && cnt > 0u) {
        for (uint32_t i = 0u; i < cnt; ++i)
            g_currency_slots[i] = tmp[i];
        g_currency_slot_count = cnt;
        g_excluded_goal_slot_count = excl_cnt;
        g_slots_state.store(2, std::memory_order_release);
    } else {
        g_slots_state.store(0, std::memory_order_release);
    }
#endif
}

std::span<const uint32_t> resolved_currency_slots() noexcept
{
    if (g_slots_state.load(std::memory_order_acquire) != 2)
        return {};
    return std::span<const uint32_t>(g_currency_slots, g_currency_slot_count);
}

// When protect_saved_balances keeps CItemInfo::cap_arr raised during story save loads
// while remove_money_cap is OFF, detours return the exact vanilla cap so gameplay & BuckMe
// stay 100% vanilla without truncating previously saved balances > $2M.
int64_t restore_vanilla_cap_if_protected(uint32_t slot_hash, int64_t observed_cap) noexcept
{
    if (!g_cap_table_protected.load(std::memory_order_acquire))
        return observed_cap;
    for (uint32_t i = 0u; i < g_protected_slot_count; ++i) {
        if (g_protected_slots[i].slot_hash == slot_hash &&
            observed_cap == g_protected_slots[i].protected_qty) {
            return g_protected_slots[i].orig_max_qty;
        }
    }
    return observed_cap;
}

// ---------- Verified 1.0.2.1 Detour Callbacks ----------

int64_t detour_get_item_max_qty(uint32_t override_group_count,
                                const void* override_groups,
                                uint32_t item_hash,
                                const uint8_t* parent_guid,
                                uint32_t slot_hash)
{
    const int64_t vanilla_cap =
        g_orig_get_item_max_qty
            ? g_orig_get_item_max_qty(override_group_count, override_groups, item_hash,
                                      parent_guid, slot_hash)
            : 0;
    if (item_hash != money_uncap::kCurrencyCashHash)
        return vanilla_cap;
    if (!g_remove_money_cap.load(std::memory_order_acquire)) {
        const int64_t restored = restore_vanilla_cap_if_protected(slot_hash, vanilla_cap);
        record_cap_trace(1u, slot_hash, vanilla_cap, restored,
                         static_cast<int64_t>(override_group_count));
        return restored;
    }
    if (vanilla_cap <= 0) {
        record_cap_trace(1u, slot_hash, vanilla_cap, vanilla_cap,
                         static_cast<int64_t>(override_group_count));
        return vanilla_cap;
    }
    ensure_currency_slots_resolved();
    const int64_t per_slot =
        money_uncap::compute_per_slot_cap(g_uncap_ceiling.load(std::memory_order_acquire));
    const int64_t result = money_uncap::evaluate_slot_cap_override(
        item_hash,
        slot_hash,
        vanilla_cap,
        true,
        per_slot,
        resolved_currency_slots(),
        true,
        false);
    record_cap_trace(1u, slot_hash, vanilla_cap, result,
                     static_cast<int64_t>(override_group_count));
    return result;
}

int64_t detour_calc_container_slot_room(const SlotQuery1021* query,
                                        void* tx_view,
                                        uint8_t* out_unlimited,
                                        int64_t* out_slot_max_units)
{
    const int64_t vanilla_room =
        g_orig_calc_container_slot_room
            ? g_orig_calc_container_slot_room(query, tx_view, out_unlimited, out_slot_max_units)
            : 0;
    if (!query || query->item_hash != money_uncap::kCurrencyCashHash)
        return vanilla_room;
    const bool unlimited = (out_unlimited != nullptr && *out_unlimited != 0u);
    const int64_t vanilla_slot_max = (out_slot_max_units != nullptr) ? *out_slot_max_units : -1;
    if (!g_remove_money_cap.load(std::memory_order_acquire) || unlimited || vanilla_slot_max <= 0) {
        record_cap_trace(2u, query->slot_hash, vanilla_room, vanilla_room, vanilla_slot_max);
        return vanilla_room;
    }

    ensure_currency_slots_resolved();
    const int64_t per_slot =
        money_uncap::compute_per_slot_cap(g_uncap_ceiling.load(std::memory_order_acquire));
    int64_t new_slot_max = vanilla_slot_max;
    const int64_t adjusted = money_uncap::evaluate_container_room_override(
        query->item_hash,
        query->slot_hash,
        vanilla_room,
        vanilla_slot_max,
        unlimited,
        true,
        per_slot,
        resolved_currency_slots(),
        &new_slot_max);
    if (out_slot_max_units != nullptr)
        *out_slot_max_units = new_slot_max;
    record_cap_trace(2u, query->slot_hash, vanilla_room, adjusted, vanilla_slot_max);
    return adjusted;
}

int64_t detour_db_get_item_max_count(void* db_mgr,
                                     uint32_t item_hash,
                                     uint32_t slot_hash,
                                     const void* item_info)
{
    const int64_t vanilla_cap =
        g_orig_db_get_item_max_count
            ? g_orig_db_get_item_max_count(db_mgr, item_hash, slot_hash, item_info)
            : 0;
    if (item_hash != money_uncap::kCurrencyCashHash)
        return vanilla_cap;
    if (!g_remove_money_cap.load(std::memory_order_acquire)) {
        const int64_t restored = restore_vanilla_cap_if_protected(slot_hash, vanilla_cap);
        record_cap_trace(3u, slot_hash, vanilla_cap, restored, 0);
        return restored;
    }
    if (vanilla_cap <= 0) {
        record_cap_trace(3u, slot_hash, vanilla_cap, vanilla_cap, 0);
        return vanilla_cap;
    }
    ensure_currency_slots_resolved();
    const int64_t per_slot =
        money_uncap::compute_per_slot_cap(g_uncap_ceiling.load(std::memory_order_acquire));
    const int64_t result = money_uncap::evaluate_slot_cap_override(
        item_hash,
        slot_hash,
        vanilla_cap,
        true,
        per_slot,
        resolved_currency_slots(),
        true,
        false);
    record_cap_trace(3u, slot_hash, vanilla_cap, result, 0);
    return result;
}

std::filesystem::path resolve_plugin_root()
{
#ifdef _WIN32
    HMODULE mod = nullptr;
    if (GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&resolve_plugin_root), &mod) &&
        mod) {
        wchar_t buf[MAX_PATH]{};
        const DWORD n = GetModuleFileNameW(mod, buf, MAX_PATH);
        if (n > 0 && n < MAX_PATH) {
            const std::filesystem::path dll_path(buf);
            const auto parent = dll_path.parent_path();
            if (parent.filename() == "plugins")
                return parent.parent_path();
            return parent;
        }
    }
#endif
    return std::filesystem::current_path();
}

gta6_mods::UserConfigLocation resolve_money_uncap_config(const std::filesystem::path& root_dir)
{
    const std::array<std::filesystem::path, 2> legacy = {
        root_dir / "money_uncap.json",
        root_dir / "mods" / "money_uncap" / "money_uncap.json",
    };
    return gta6_mods::resolve_user_config(root_dir, "money_uncap", "money_uncap.json", legacy);
}

const vise_menu_ext_v1* query_vise_menu_ext() noexcept
{
#ifdef _WIN32
    HMODULE mod = GetModuleHandleW(L"vise-menu.asi");
    if (!mod)
        return nullptr;
    auto fn = reinterpret_cast<vise_menu_get_ext_v1_fn>(
        GetProcAddress(mod, "vise_menu_get_ext_v1"));
    if (!fn)
        return nullptr;
    const vise_menu_ext_v1* ext = fn();
    if (!ext || ext->abi_major != VISE_MENU_EXT_ABI_MAJOR)
        return nullptr;
    const size_t min_v10 =
        offsetof(vise_menu_ext_v1, set_toggle_state) + sizeof(ext->set_toggle_state);
    if (ext->size < min_v10)
        return nullptr;
    return ext;
#else
    return nullptr;
#endif
}

struct SavedCapBackup {
    uint32_t index = 0u;
    uint32_t slot_hash = 0u;
    int64_t orig_max_qty = 0;
};

struct PluginRuntime {
    vise::Host host{nullptr};
    std::filesystem::path root_dir;
    gta6_mods::UserConfigLocation config_loc{};
    std::filesystem::path diag_path;

    std::mutex mtx;
    money_uncap::Config cfg{};
    uint32_t toggle_vk = 0u;

    vise_handle_t tick_handle{0u, 0u};
    vise_handle_t key_handle{0u, 0u};
    vise_handle_t hook_max_qty_handle{0u, 0u};
    vise_handle_t hook_slot_room_handle{0u, 0u};
    vise_handle_t hook_db_max_handle{0u, 0u};
    vise_handle_t evt_set_handle{0u, 0u};
    vise_handle_t evt_toggle_handle{0u, 0u};
    vise_handle_t evt_query_handle{0u, 0u};
    vise_handle_t evt_diag_handle{0u, 0u};

    bool native_vise_cap_api = false;
    bool hook_max_qty_installed = false;
    bool hook_slot_room_installed = false;
    bool hook_db_max_installed = false;
    bool target_1021_verified = false;
    uint64_t target_base = 0ull;

    // Reversible backup of DB1 CItemInfo(CURRENCY_CASH)->cap_arr for story-save load protection.
    uintptr_t cash_cap_arr_ptr = 0u;
    std::vector<SavedCapBackup> cash_cap_backups;
    bool cash_cap_table_patched = false;

    // Reversible VISE text-label overrides for BuckMe's "Limit $..." pill ("No Limit" when uncapped).
    std::vector<uint32_t> buckme_limit_label_hashes;
    bool buckme_limit_labels_applied = false;
    double buckme_label_scan_accum = 0.0;

    // Optional vise-menu.asi integration handles (zero hard dependency).
    const vise_menu_ext_v1* menu_ext = nullptr;
    vise_menu_ext_handle_t menu_submenu = 0u;
    vise_menu_ext_handle_t menu_toggle = 0u;
    vise_menu_ext_handle_t menu_toggle_protect = 0u;
    vise_menu_ext_handle_t menu_info_status = 0u;
    vise_menu_ext_handle_t menu_info_bank = 0u;
    vise_menu_ext_handle_t menu_info_wallet = 0u;
    vise_menu_ext_handle_t menu_action_diag = 0u;
    bool menu_attached = false;

    double ui_refresh_accum = 0.0;
    std::atomic<bool> pending_toggle_hotkey{false};
    std::atomic<int32_t> pending_set_from_api{-1}; // -1 = none, 0 = off, 1 = on
    std::atomic<int32_t> pending_set_protect{-1};  // -1 = none, 0 = off, 1 = on
    std::atomic<bool> pending_diag{false};
    std::atomic<bool> active{false};
};

std::mutex g_rt_mtx;
PluginRuntime* g_rt = nullptr;

bool try_probe_native_vise_cap_api(vise::Host host) noexcept
{
    if (!host || !host.has_natives())
        return false;
    vise::NativeCall call{};
    if (host.invoke_native(kViseGetMoneyCapDisabledHash, call) != VISE_OK ||
        call.ctx.return_count < 1u) {
        return false;
    }
    return call.return_i32() >= 0;
}

void sync_cash_cap_table_for_save_load(PluginRuntime& rt) noexcept
{
#ifdef _WIN32
    if (!rt.target_1021_verified || rt.target_base == 0ull)
        return;

    ensure_currency_slots_resolved();
    const auto allowed = resolved_currency_slots();
    if (allowed.empty())
        return;

    // Capture exact original vanilla entries once when DB1 becomes available.
    if (rt.cash_cap_backups.empty()) {
        CashCapTableProbe probe{};
        if (!seh_read_cash_cap_table_1021(static_cast<uintptr_t>(rt.target_base), &probe) ||
            !probe.writable || probe.count == 0u) {
            return;
        }
        rt.cash_cap_arr_ptr = probe.cap_arr_ptr;
        for (uint32_t i = 0u; i < probe.count; ++i) {
            const uint32_t sh = probe.rows[i].slot_hash;
            const int64_t mq = probe.rows[i].max_qty;
            if (mq <= 0)
                continue;
            const bool match =
                money_uncap::evaluate_slot_cap_override(
                    money_uncap::kCurrencyCashHash, sh, mq, true,
                    money_uncap::kMaxSafeCeiling, allowed, true, false) != mq;
            if (match) {
                rt.cash_cap_backups.push_back({i, sh, mq});
            }
        }
    }

    if (rt.cash_cap_arr_ptr == 0u || rt.cash_cap_backups.empty())
        return;

    const bool want_cap_arr_raised = rt.cfg.remove_money_cap || rt.cfg.protect_saved_balances;
    if (want_cap_arr_raised) {
        const int64_t per_slot = money_uncap::compute_per_slot_cap(rt.cfg.uncap_ceiling);
        // Unpublish before updating g_protected_slots, then publish after cap_arr writes.
        g_cap_table_protected.store(false, std::memory_order_release);
        uint32_t written_cnt = 0u;
        for (const auto& b : rt.cash_cap_backups) {
            const int64_t target_val = std::max(b.orig_max_qty, per_slot);
            if (seh_write_cap_entry_qty(rt.cash_cap_arr_ptr, b.index, target_val)) {
                if (written_cnt < kMaxCashCapEntries) {
                    g_protected_slots[written_cnt++] = {b.slot_hash, b.orig_max_qty, target_val};
                }
            }
        }
        g_protected_slot_count = written_cnt;
        const bool ok = (written_cnt > 0u);
        g_cap_table_protected.store(ok, std::memory_order_release);
        rt.cash_cap_table_patched = ok;
    } else {
        g_cap_table_protected.store(false, std::memory_order_release);
        g_protected_slot_count = 0u;
        for (const auto& b : rt.cash_cap_backups) {
            (void)seh_write_cap_entry_qty(rt.cash_cap_arr_ptr, b.index, b.orig_max_qty);
        }
        rt.cash_cap_table_patched = false;
    }
#else
    (void)rt;
#endif
}

void sync_buckme_limit_labels(PluginRuntime& rt) noexcept
{
#ifdef _WIN32
    if (!rt.host || !rt.host.has_natives())
        return;

    const bool want_override =
        rt.cfg.remove_money_cap &&
        money_uncap::should_override_buckme_limit_text(rt.cfg.buckme_limit_text);

    if (want_override) {
        if (rt.buckme_limit_label_hashes.empty() &&
            rt.target_1021_verified && rt.target_base != 0ull) {
            BuckMeTextScanResult scan{};
            seh_scan_buckme_text_labels_1021(static_cast<uintptr_t>(rt.target_base), false, &scan);
            for (uint32_t i = 0u; i < scan.limit_hash_count; ++i) {
                rt.buckme_limit_label_hashes.push_back(scan.limit_hashes[i]);
            }
        }
        bool any_ok = false;
        for (uint32_t h : rt.buckme_limit_label_hashes) {
            const auto ok = vise::text::set_label(rt.host, h, rt.cfg.buckme_limit_text.c_str());
            if (ok.value_or(false))
                any_ok = true;
        }
        if (any_ok && !rt.buckme_limit_labels_applied) {
            char msg[160]{};
            std::snprintf(msg, sizeof(msg),
                          "[MoneyUncap] Overrode %zu BuckMe limit text label(s) to '%s'.",
                          rt.buckme_limit_label_hashes.size(),
                          rt.cfg.buckme_limit_text.c_str());
            rt.host.log(VISE_LOG_INFO, msg);
        }
        rt.buckme_limit_labels_applied = any_ok;
    } else if (rt.buckme_limit_labels_applied) {
        for (uint32_t h : rt.buckme_limit_label_hashes) {
            (void)vise::text::clear_label(rt.host, h);
        }
        rt.buckme_limit_labels_applied = false;
    }
#else
    (void)rt;
#endif
}

std::string build_status_text(const PluginRuntime& rt)
{
    const int32_t mode = g_backend_mode.load(std::memory_order_acquire);
    if (mode == MONEY_UNCAP_MODE_STANDBY)
        return rt.cfg.remove_money_cap ? "Armed (Standby: no hook)" : "Standby (no hook)";
    if (!rt.cfg.remove_money_cap) {
        return rt.cfg.protect_saved_balances
                   ? "Vanilla Caps (Save Protected)"
                   : "Vanilla Story Caps";
    }
    const int64_t per_slot = money_uncap::compute_per_slot_cap(rt.cfg.uncap_ceiling);
    return "Uncapped (" + money_uncap::format_money_usd(per_slot) + "/slot)";
}

void broadcast_state(PluginRuntime& rt) noexcept
{
    if (!rt.host || !rt.host.has_events())
        return;
    const int32_t mode = g_backend_mode.load(std::memory_order_acquire);
    char payload[192]{};
    std::snprintf(payload, sizeof(payload),
                  "{\"uncapped\":%s,\"ceiling\":%lld,\"active\":%s,\"mode\":%d}",
                  rt.cfg.remove_money_cap ? "true" : "false",
                  static_cast<long long>(rt.cfg.uncap_ceiling),
                  (mode != MONEY_UNCAP_MODE_STANDBY) ? "true" : "false",
                  mode);
    (void)rt.host.emit_event("money_uncap:changed", payload, VISE_EVENT_EMIT_EXCLUDE_SELF);
    (void)rt.host.emit_event("vise.economy.money_cap_changed", payload, VISE_EVENT_EMIT_EXCLUDE_SELF);
}

void sync_menu_rows(PluginRuntime& rt, bool refresh_balances) noexcept
{
    if (!rt.menu_attached || !rt.menu_ext)
        return;
    if (rt.menu_toggle != 0u && rt.menu_ext->set_toggle_state) {
        (void)rt.menu_ext->set_toggle_state(rt.menu_toggle, rt.cfg.remove_money_cap ? 1 : 0);
    }
    if (rt.menu_toggle_protect != 0u && rt.menu_ext->set_toggle_state) {
        (void)rt.menu_ext->set_toggle_state(rt.menu_toggle_protect,
                                            rt.cfg.protect_saved_balances ? 1 : 0);
    }
    const size_t need_info =
        offsetof(vise_menu_ext_v1, set_info_text) + sizeof(rt.menu_ext->set_info_text);
    if (rt.menu_ext->size < need_info || !rt.menu_ext->set_info_text)
        return;

    if (rt.menu_info_status != 0u) {
        const std::string st = build_status_text(rt);
        (void)rt.menu_ext->set_info_text(rt.menu_info_status, st.c_str());
    }
    if (!refresh_balances || !rt.host || !rt.host.has_natives())
        return;

    if (rt.menu_info_bank != 0u) {
        const auto bal = vise::economy::get_bank_balance(rt.host, false);
        const auto room = vise::economy::bank_room(rt.host);
        std::string text = bal.has_value() && *bal >= 0
                               ? money_uncap::format_money_usd(*bal)
                               : "N/A";
        if (room.has_value() && *room >= 0) {
            text += " (Room: " + money_uncap::format_money_usd(*room) + ")";
        }
        (void)rt.menu_ext->set_info_text(rt.menu_info_bank, text.c_str());
    }
    if (rt.menu_info_wallet != 0u) {
        const auto wal = vise::economy::add_cash(rt.host, vise::economy::pathset_wallet, 0);
        const std::string text = wal.has_value() && *wal >= 0
                                     ? money_uncap::format_money_usd(*wal)
                                     : "N/A";
        (void)rt.menu_ext->set_info_text(rt.menu_info_wallet, text.c_str());
    }
}

void apply_state_on_tick(PluginRuntime& rt, bool persist) noexcept
{
    g_uncap_ceiling.store(rt.cfg.uncap_ceiling, std::memory_order_release);
    g_remove_money_cap.store(rt.cfg.remove_money_cap, std::memory_order_release);

    sync_cash_cap_table_for_save_load(rt);
    sync_buckme_limit_labels(rt);

    if (rt.native_vise_cap_api && rt.host && rt.host.has_natives()) {
        vise::NativeCall call{};
        if (call.push_u32(rt.cfg.remove_money_cap ? 1u : 0u)) {
            (void)rt.host.invoke_native(kViseSetMoneyCapDisabledHash, call);
        }
    }

    if (persist) {
        (void)gta6_mods::save_user_config_mirrored(
            rt.config_loc, money_uncap::serialize_config_json(rt.cfg));
    }
    sync_menu_rows(rt, true);
    broadcast_state(rt);
}

void dump_cap_diagnostics(PluginRuntime& rt) noexcept
{
    ensure_currency_slots_resolved();

    std::ostringstream ss;
    const int64_t per_slot = money_uncap::compute_per_slot_cap(rt.cfg.uncap_ceiling);
    ss << "Money Uncap v" << MONEY_UNCAP_VERSION << " — 1.0.2.1 Currency Cap Diagnostics\n";
    ss << "mode=" << g_backend_mode.load(std::memory_order_acquire)
       << " uncapped=" << (rt.cfg.remove_money_cap ? "true" : "false")
       << " protect_saved_balances=" << (rt.cfg.protect_saved_balances ? "true" : "false")
       << " ceiling=" << rt.cfg.uncap_ceiling
       << " per_slot_cap=" << per_slot << "\n";
    ss << "config_primary=" << rt.config_loc.primary_path.string()
       << " config_source=" << gta6_mods::config_source_name(rt.config_loc.source) << "\n";
    ss << "hooks: GetItemMaxQty(0x02EB6BB0)=" << (rt.hook_max_qty_installed ? "ok" : "off")
       << " CalcContainerSlotRoom(0x008F8140)=" << (rt.hook_slot_room_installed ? "ok" : "off")
       << " DbGetItemMaxCount(0x01729740)=" << (rt.hook_db_max_installed ? "ok" : "off")
       << " save_load_cap_sync=" << (rt.cash_cap_table_patched ? "active(per_slot)" : "vanilla")
       << " resolved_slots=" << resolved_currency_slots().size()
       << " excluded_goal_slots=" << g_excluded_goal_slot_count << "\n";

    if (rt.host && rt.host.has_natives()) {
        const auto bank = vise::economy::get_bank_balance(rt.host, false);
        const auto room = vise::economy::bank_room(rt.host);
        const auto wal = vise::economy::add_cash(rt.host, vise::economy::pathset_wallet, 0);
        const auto st = vise::economy::add_cash(rt.host, vise::economy::pathset_stash, 0);
        ss << "bank_balance=" << (bank ? std::to_string(*bank) : "unavailable")
           << " bank_room=" << (room ? std::to_string(*room) : "unavailable")
           << " wallet=" << (wal ? std::to_string(*wal) : "unavailable")
           << " stash=" << (st ? std::to_string(*st) : "unavailable") << "\n";
    }

#ifdef _WIN32
    if (rt.target_base != 0ull) {
        const auto dump_ps = [&](const char* name, uint32_t ps_hash) {
            PathsetDiagResult res{};
            seh_probe_pathset_diag_1021(static_cast<uintptr_t>(rt.target_base), ps_hash, &res);
            char hdr[128]{};
            if (!res.found) {
                std::snprintf(hdr, sizeof(hdr), "%s (0x%08X): not found in DB1\n", name, ps_hash);
                ss << hdr;
                return;
            }
            std::snprintf(hdr, sizeof(hdr), "%s (0x%08X): def=0x%llX paths=%u\n",
                          name, ps_hash, static_cast<unsigned long long>(res.def_ptr), res.count);
            ss << hdr;
            for (uint32_t i = 0u; i < res.count; ++i) {
                char row[128]{};
                std::snprintf(row, sizeof(row),
                              "  [%u] path=0x%08X depth=%u leaf_slot=0x%08X\n",
                              i, res.rows[i].path_hash,
                              static_cast<unsigned>(res.rows[i].depth),
                              res.rows[i].leaf_slot);
                ss << row;
            }
        };
        dump_ps("PATHSET_PLAYER_CURRENCY_BANK", money_uncap::kPathsetBank);
        dump_ps("PATHSET_BANK_GOAL_54A4FBDB", kPathsetBankGoal1021);
        dump_ps("PATHSET_BANK_SECONDARY", money_uncap::kPathsetBankSecondary);
        dump_ps("PATHSET_BANK_AUX", money_uncap::kPathsetBankAux);
        dump_ps("PATHSET_PLAYER_CURRENCY", money_uncap::kPathsetWallet);
        dump_ps("PATHSET_PLAYER_CURRENCY_STASH", money_uncap::kPathsetStash);

        CashCapTableProbe cap{};
        if (seh_read_cash_cap_table_1021(static_cast<uintptr_t>(rt.target_base), &cap)) {
            char hdr[160]{};
            std::snprintf(hdr, sizeof(hdr),
                          "CURRENCY_CASH (0x%08X) CItemInfo=0x%llX cap_arr=0x%llX count=%u writable=%s\n",
                          money_uncap::kCurrencyCashHash,
                          static_cast<unsigned long long>(cap.item_info_ptr),
                          static_cast<unsigned long long>(cap.cap_arr_ptr),
                          cap.count,
                          cap.writable ? "yes" : "no");
            ss << hdr;
            for (uint32_t i = 0u; i < cap.count; ++i) {
                char row[128]{};
                std::snprintf(row, sizeof(row), "  cap[%u]: slot=0x%08X max_qty=%lld\n",
                              i, cap.rows[i].slot_hash,
                              static_cast<long long>(cap.rows[i].max_qty));
                ss << row;
            }
        } else {
            ss << "CURRENCY_CASH CItemInfo cap_arr: unavailable\n";
        }

        LiveInventoryDiagResult inv_diag{};
        seh_probe_live_inventory_diag_1021(static_cast<uintptr_t>(rt.target_base), &inv_diag);
        if (inv_diag.inv_ok) {
            ss << "LIVE_INVENTORY: override_groups=" << inv_diag.override_group_cnt
               << " cash_stacks=" << inv_diag.stack_count << "\n";
            for (uint32_t i = 0u; i < inv_diag.stack_count; ++i) {
                const auto& st = inv_diag.stacks[i];
                char row[224]{};
                std::snprintf(
                    row, sizeof(row),
                    "  stack[%u]: root=%d depth=%u qty=%lld slot=0x%08X parent=0x%08X "
                    "sdef_max_units=%d sdef_max_stacks=%d orig_max_qty=%lld\n",
                    i, st.root_idx, st.depth,
                    static_cast<long long>(st.quantity),
                    st.slot_hash, st.parent_item_hash,
                    st.parent_slot_max_units,
                    static_cast<int>(st.parent_slot_max_stacks),
                    static_cast<long long>(st.orig_max_qty));
                ss << row;
            }
            ss << "LIVE_PATHSET_SUMS:\n";
            for (uint32_t i = 0u; i < inv_diag.pathset_count; ++i) {
                const auto& ps = inv_diag.pathsets[i];
                char row[160]{};
                std::snprintf(row, sizeof(row),
                              "  pathset=0x%08X qty_sum=%lld max_qty_sum=%lld\n",
                              ps.pathset,
                              static_cast<long long>(ps.qty_sum),
                              static_cast<long long>(ps.max_qty_sum));
                ss << row;
            }
        } else {
            ss << "LIVE_INVENTORY: unavailable\n";
        }

        BuckMeTextScanResult txt_scan{};
        seh_scan_buckme_text_labels_1021(static_cast<uintptr_t>(rt.target_base), true, &txt_scan);
        ss << "BUCKME_TEXT_LABELS: pool_ok=" << (txt_scan.pool_ok ? "yes" : "no")
           << " tables_scanned=" << txt_scan.tables_scanned
           << " buckme_tables=" << txt_scan.buckme_tables_found
           << " limit_hashes=" << txt_scan.limit_hash_count
           << " applied=" << (rt.buckme_limit_labels_applied ? "yes" : "no")
           << " override_text=\"" << rt.cfg.buckme_limit_text << "\"\n";
        for (uint32_t i = 0u; i < txt_scan.sample_count; ++i) {
            const auto& smp = txt_scan.samples[i];
            char row[224]{};
            std::snprintf(row, sizeof(row),
                          "  slot=%u hash=0x%08X buckme=%s limit=%s text=\"%s\"\n",
                          smp.pool_slot, smp.hash,
                          smp.in_buckme_block ? "yes" : "no",
                          smp.is_limit_label ? "yes" : "no",
                          smp.text);
            ss << row;
        }
    }
#endif

    ss << "CAP_QUERY_TRACE (CURRENCY_CASH):\n";
    for (uint32_t i = 0u; i < kMaxCapTraceEntries; ++i) {
        const uint64_t k = g_cap_trace[i].key.load(std::memory_order_acquire);
        if (k <= 1ull)
            continue;
        const uint32_t hook_id = static_cast<uint32_t>(k >> 32u);
        const uint32_t sh = static_cast<uint32_t>(k & 0xFFFFFFFFull);
        const char* hname = (hook_id == 1u) ? "GetItemMaxQty"
                          : (hook_id == 2u) ? "CalcContainerSlotRoom"
                                            : "DbGetItemMaxCount";
        char row[200]{};
        std::snprintf(row, sizeof(row),
                      "  %s slot=0x%08X vanilla=%lld returned=%lld extra=%lld hits=%u\n",
                      hname, sh,
                      static_cast<long long>(g_cap_trace[i].vanilla_val.load(std::memory_order_relaxed)),
                      static_cast<long long>(g_cap_trace[i].returned_val.load(std::memory_order_relaxed)),
                      static_cast<long long>(g_cap_trace[i].extra_val.load(std::memory_order_relaxed)),
                      g_cap_trace[i].hits.load(std::memory_order_relaxed));
        ss << row;
    }

    std::ofstream ofs(rt.diag_path, std::ios::trunc);
    if (ofs.is_open()) {
        ofs << ss.str();
        ofs.flush();
    }
    if (rt.host) {
        rt.host.log(VISE_LOG_INFO,
                    "[MoneyUncap] Wrote cap diagnostics to " + rt.diag_path.string());
    }
}

void VISE_CALL on_menu_toggle(void* user, int32_t enabled)
{
    auto* rt = static_cast<PluginRuntime*>(user);
    if (!rt)
        return;
    rt->pending_set_from_api.store(enabled != 0 ? 1 : 0, std::memory_order_release);
}

void VISE_CALL on_menu_toggle_protect(void* user, int32_t enabled)
{
    auto* rt = static_cast<PluginRuntime*>(user);
    if (!rt)
        return;
    rt->pending_set_protect.store(enabled != 0 ? 1 : 0, std::memory_order_release);
}

void VISE_CALL on_menu_diag(void* user)
{
    auto* rt = static_cast<PluginRuntime*>(user);
    if (!rt)
        return;
    rt->pending_diag.store(true, std::memory_order_release);
}

void try_attach_vise_menu(PluginRuntime& rt) noexcept
{
    if (rt.menu_attached)
        return;
    const vise_menu_ext_v1* ext = query_vise_menu_ext();
    if (!ext || !ext->register_submenu || !ext->register_toggle)
        return;

    vise_menu_ext_handle_t sub = 0u;
    if (ext->register_submenu(
            "money_uncap",
            "Money Uncap",
            "Opt-in currency cap override for BuckMe, Wallet, and Stash (works with Hoodwink & all mods).",
            &sub) != VISE_OK) {
        return;
    }

    rt.menu_ext = ext;
    rt.menu_submenu = sub;

    (void)ext->register_toggle(
        "money_uncap",
        "Remove Money Cap",
        "Raises protagonist Bank, Wallet, and Stash caps ($250M/slot, $1B+ bank total) while keeping Offshore Invest Goal & bag/trunk limits vanilla.",
        rt.cfg.remove_money_cap ? 1 : 0,
        &on_menu_toggle,
        &rt,
        &rt.menu_toggle);

    (void)ext->register_toggle(
        "money_uncap",
        "Protect Saved Balances",
        "Prevents story save loads from clamping saved balances above $2M even if Remove Money Cap is Off.",
        rt.cfg.protect_saved_balances ? 1 : 0,
        &on_menu_toggle_protect,
        &rt,
        &rt.menu_toggle_protect);

    const size_t need_info =
        offsetof(vise_menu_ext_v1, register_info) + sizeof(ext->register_info);
    if (ext->size >= need_info && ext->register_info) {
        const std::string status = build_status_text(rt);
        (void)ext->register_info("money_uncap", "Status", status.c_str(), &rt.menu_info_status);
        (void)ext->register_info("money_uncap", "BuckMe Bank", "N/A", &rt.menu_info_bank);
        (void)ext->register_info("money_uncap", "Wallet Cash", "N/A", &rt.menu_info_wallet);
    }

    if (ext->register_action) {
        (void)ext->register_action(
            "money_uncap",
            "Dump 1.0.2.1 Cap Diagnostics",
            "Writes read-only BuckMe/Wallet balance, room, pathset slots, and CItemInfo cap table to money_uncap_diag.log.",
            &on_menu_diag,
            &rt,
            &rt.menu_action_diag);
    }

    rt.menu_attached = true;
    rt.host.log(VISE_LOG_INFO, "[MoneyUncap] Attached to VISE Mod Menu (Extensions -> Money Uncap).");
}

void detach_vise_menu(PluginRuntime& rt) noexcept
{
    if (!rt.menu_attached || !rt.menu_ext)
        return;
    auto unreg_item = [&](vise_menu_ext_handle_t& h) {
        if (h != 0u && rt.menu_ext->unregister_item) {
            (void)rt.menu_ext->unregister_item(h);
        }
        h = 0u;
    };
    unreg_item(rt.menu_action_diag);
    unreg_item(rt.menu_info_wallet);
    unreg_item(rt.menu_info_bank);
    unreg_item(rt.menu_info_status);
    unreg_item(rt.menu_toggle_protect);
    unreg_item(rt.menu_toggle);
    if (rt.menu_submenu != 0u && rt.menu_ext->unregister_submenu) {
        (void)rt.menu_ext->unregister_submenu(rt.menu_submenu);
        rt.menu_submenu = 0u;
    }
    rt.menu_attached = false;
    rt.menu_ext = nullptr;
}

void try_install_backend(PluginRuntime& rt) noexcept
{
    rt.native_vise_cap_api = try_probe_native_vise_cap_api(rt.host);
    if (rt.native_vise_cap_api) {
        g_backend_mode.store(MONEY_UNCAP_MODE_NATIVE_API, std::memory_order_release);
        rt.host.log(VISE_LOG_INFO,
                    "[MoneyUncap] Native VISE money cap API detected; delegating without extra hook.");
        return;
    }

    vise_target_image_info_v1 img{};
    img.size = sizeof(img);
    const bool have_img = (rt.host.target_image(&img) == VISE_OK);
    if (have_img) {
        rt.target_base = img.base_address;
        g_image_base.store(static_cast<uintptr_t>(img.base_address), std::memory_order_release);
        const std::string_view build_sv(img.build.data ? img.build.data : "", img.build.len);
        char info_buf[256]{};
        std::snprintf(info_buf, sizeof(info_buf),
                      "[MoneyUncap] Target image: build='%.*s' coff_ts=0x%08X size=0x%llX",
                      static_cast<int>(build_sv.size()), build_sv.data(),
                      img.coff_timestamp,
                      static_cast<unsigned long long>(img.image_size));
        rt.host.log(VISE_LOG_INFO, info_buf);

        if (!rt.cfg.target_build.empty() && !build_sv.empty() && build_sv != rt.cfg.target_build) {
            rt.host.log(VISE_LOG_WARN,
                        "[MoneyUncap] Game build mismatch with money_uncap.json; hooks skipped.");
            return;
        }
        if (rt.cfg.target_coff_timestamp != 0u && img.coff_timestamp != rt.cfg.target_coff_timestamp) {
            rt.host.log(VISE_LOG_WARN,
                        "[MoneyUncap] COFF timestamp mismatch with money_uncap.json; hooks skipped.");
            return;
        }
        rt.target_1021_verified =
            (build_sv == "1.0.2.1" || build_sv.empty()) &&
            (img.coff_timestamp == money_uncap::kBuild1021CoffTimestamp);
    }

    // Resolve effective primary RVA & expected bytes (auto-falls back to verified 1.0.2.1
    // defaults if an older money_uncap.json left cap_query_rva at 0x0 on a verified 1.0.2.1 image).
    uint64_t primary_rva = rt.cfg.cap_query_rva;
    std::vector<uint8_t> primary_bytes = rt.cfg.expected_bytes;
    if (primary_rva == 0ull && rt.target_1021_verified) {
        primary_rva = money_uncap::kRvaGetItemMaxQty1021;
        primary_bytes.assign(kPrologueGetItemMaxQty1021.begin(), kPrologueGetItemMaxQty1021.end());
    } else if (primary_rva == money_uncap::kRvaGetItemMaxQty1021 && primary_bytes.empty()) {
        primary_bytes.assign(kPrologueGetItemMaxQty1021.begin(), kPrologueGetItemMaxQty1021.end());
    }

    if (primary_rva == 0ull) {
        rt.host.log(VISE_LOG_INFO,
                    "[MoneyUncap] cap_query_rva is 0x0 on unrecognized build; running in standby + diagnostics mode.");
        return;
    }

    if (!have_img) {
        rt.host.log(VISE_LOG_INFO,
                    "[MoneyUncap] Target image info unavailable; running in standby mode.");
        return;
    }

    if (!rt.host.has_hooks()) {
        rt.host.log(VISE_LOG_WARN,
                    "[MoneyUncap] VISE host lacks ABI 1.6 'hooks' capability; hooks skipped.");
        return;
    }

    if (primary_bytes.size() > VISE_HOOK_MAX_EXPECTED_BYTES) {
        rt.host.log(VISE_LOG_ERROR,
                    "[MoneyUncap] expected_bytes_hex exceeds 32-byte VISE limit; hooks skipped.");
        return;
    }

    // 1. Primary hook: GetItemMaxQty (0x02EB6BB0) — covers CalcItemStackRoom, bank_find_slots,
    //    VISE::_BANK_ROOM/_BANK_CREDIT, pay_credit, transaction validation & quantity clamps.
    const vise_status_t st1 = rt.host.register_hook<GetItemMaxQtyFn>(
        primary_rva,
        &detour_get_item_max_qty,
        &g_orig_get_item_max_qty,
        &rt.hook_max_qty_handle,
        std::span<const uint8_t>(primary_bytes));
    if (st1 == VISE_OK) {
        rt.hook_max_qty_installed = true;
        g_backend_mode.store(MONEY_UNCAP_MODE_HOOK, std::memory_order_release);
    } else {
        char err_buf[180]{};
        std::snprintf(err_buf, sizeof(err_buf),
                      "[MoneyUncap] register_hook GetItemMaxQty(0x%llX) failed (status=%d).",
                      static_cast<unsigned long long>(primary_rva),
                      static_cast<int>(st1));
        rt.host.log(VISE_LOG_WARN, err_buf);
    }

    // 2. Companion 1.0.2.1 hooks when target is verified 1.0.2.1:
    //    - CalcContainerSlotRoom (0x008F8140): overrides SlotDef::max_total_units caps on currency containers
    //    - DbGetItemMaxCount (0x01729740): overrides ITEMDATABASE::_ITEMDATABASE_GET_ITEM_MAX_COUNT_IN_SLOT
    if (rt.target_1021_verified && rt.hook_max_qty_installed) {
        const vise_status_t st2 = rt.host.register_hook<CalcContainerSlotRoomFn>(
            money_uncap::kRvaCalcContainerSlotRoom1021,
            &detour_calc_container_slot_room,
            &g_orig_calc_container_slot_room,
            &rt.hook_slot_room_handle,
            std::span<const uint8_t>(kPrologueCalcContainerSlotRoom1021));
        rt.hook_slot_room_installed = (st2 == VISE_OK);
        if (!rt.hook_slot_room_installed) {
            char warn_buf[180]{};
            std::snprintf(warn_buf, sizeof(warn_buf),
                          "[MoneyUncap] Optional CalcContainerSlotRoom(0x%llX) hook failed (status=%d).",
                          static_cast<unsigned long long>(money_uncap::kRvaCalcContainerSlotRoom1021),
                          static_cast<int>(st2));
            rt.host.log(VISE_LOG_WARN, warn_buf);
        }

        const vise_status_t st3 = rt.host.register_hook<DbGetItemMaxCountFn>(
            money_uncap::kRvaDbGetItemMaxCount1021,
            &detour_db_get_item_max_count,
            &g_orig_db_get_item_max_count,
            &rt.hook_db_max_handle,
            std::span<const uint8_t>(kPrologueDbGetItemMaxCount1021));
        rt.hook_db_max_installed = (st3 == VISE_OK);
        if (!rt.hook_db_max_installed) {
            char warn_buf[180]{};
            std::snprintf(warn_buf, sizeof(warn_buf),
                          "[MoneyUncap] Optional DbGetItemMaxCount(0x%llX) hook failed (status=%d).",
                          static_cast<unsigned long long>(money_uncap::kRvaDbGetItemMaxCount1021),
                          static_cast<int>(st3));
            rt.host.log(VISE_LOG_WARN, warn_buf);
        }
    }

    if (rt.hook_max_qty_installed) {
        ensure_currency_slots_resolved();
        char ok_buf[224]{};
        std::snprintf(ok_buf, sizeof(ok_buf),
                      "[MoneyUncap] 1.0.2.1 backend active: GetItemMaxQty=ok, CalcContainerSlotRoom=%s, DbGetItemMaxCount=%s (slots=%zu).",
                      rt.hook_slot_room_installed ? "ok" : "off",
                      rt.hook_db_max_installed ? "ok" : "off",
                      resolved_currency_slots().size());
        rt.host.log(VISE_LOG_INFO, ok_buf);
    }
}

void VISE_CALL on_set_event(void* user, vise_str_view_t /*name*/, vise_str_view_t payload)
{
    auto* rt = static_cast<PluginRuntime*>(user);
    if (!rt || !payload.data || payload.len == 0u)
        return;
    const std::string body(payload.data, payload.len);
    const bool cur = rt->cfg.remove_money_cap;
    const bool next = money_uncap::parse_bool_field(
        body, "uncapped",
        money_uncap::parse_bool_field(body, "remove_money_cap", cur));
    if (next != cur) {
        rt->cfg.remove_money_cap = next;
        apply_state_on_tick(*rt, true);
    }
}

void VISE_CALL on_toggle_event(void* user, vise_str_view_t /*name*/, vise_str_view_t /*payload*/)
{
    auto* rt = static_cast<PluginRuntime*>(user);
    if (!rt)
        return;
    rt->cfg.remove_money_cap = !rt->cfg.remove_money_cap;
    apply_state_on_tick(*rt, true);
}

void VISE_CALL on_query_event(void* user, vise_str_view_t /*name*/, vise_str_view_t /*payload*/)
{
    auto* rt = static_cast<PluginRuntime*>(user);
    if (!rt)
        return;
    broadcast_state(*rt);
}

void VISE_CALL on_diag_event(void* user, vise_str_view_t /*name*/, vise_str_view_t /*payload*/)
{
    auto* rt = static_cast<PluginRuntime*>(user);
    if (!rt)
        return;
    dump_cap_diagnostics(*rt);
}

void VISE_CALL on_key(void* user, uint32_t vk_code, int32_t down, uint32_t modifiers)
{
    auto* rt = static_cast<PluginRuntime*>(user);
    if (!rt || !down || modifiers != VISE_KEY_MOD_NONE)
        return;
    if (rt->toggle_vk != 0u && vk_code == rt->toggle_vk) {
        rt->pending_toggle_hotkey.store(true, std::memory_order_release);
    }
}

void VISE_CALL on_tick(void* user, double dt_seconds)
{
    auto* rt = static_cast<PluginRuntime*>(user);
    if (!rt || !rt->active.load(std::memory_order_acquire))
        return;

    // Lazily resolve DB1 currency slot hashes & sync save-load cap table as soon as DB1 loads.
    const bool want_cap_arr_raised = rt->cfg.remove_money_cap || rt->cfg.protect_saved_balances;
    if (rt->target_1021_verified && g_slots_state.load(std::memory_order_acquire) != 2) {
        ensure_currency_slots_resolved();
        if (g_slots_state.load(std::memory_order_acquire) == 2 && want_cap_arr_raised) {
            sync_cash_cap_table_for_save_load(*rt);
        }
    } else if (rt->target_1021_verified && want_cap_arr_raised && !rt->cash_cap_table_patched) {
        sync_cash_cap_table_for_save_load(*rt);
    }

    if (!rt->menu_attached) {
        try_attach_vise_menu(*rt);
    }

    const int32_t api_req = rt->pending_set_from_api.exchange(-1, std::memory_order_acq_rel);
    if (api_req >= 0) {
        const bool next = (api_req != 0);
        if (next != rt->cfg.remove_money_cap) {
            rt->cfg.remove_money_cap = next;
            apply_state_on_tick(*rt, true);
        }
    }

    const int32_t prot_req = rt->pending_set_protect.exchange(-1, std::memory_order_acq_rel);
    if (prot_req >= 0) {
        const bool next = (prot_req != 0);
        if (next != rt->cfg.protect_saved_balances) {
            rt->cfg.protect_saved_balances = next;
            apply_state_on_tick(*rt, true);
        }
    }

    if (rt->pending_toggle_hotkey.exchange(false, std::memory_order_acq_rel)) {
        rt->cfg.remove_money_cap = !rt->cfg.remove_money_cap;
        apply_state_on_tick(*rt, true);
    }

    if (rt->pending_diag.exchange(false, std::memory_order_acq_rel)) {
        dump_cap_diagnostics(*rt);
    }

    const double dt = (dt_seconds > 0.0 && dt_seconds < 2.0) ? dt_seconds : 0.016;

    // Lazily discover & override BuckMe's "Limit $..." GXT2 text label once BuckMe's text block loads.
    if (rt->target_1021_verified && rt->cfg.remove_money_cap &&
        !rt->buckme_limit_labels_applied &&
        money_uncap::should_override_buckme_limit_text(rt->cfg.buckme_limit_text)) {
        rt->buckme_label_scan_accum += dt;
        if (rt->buckme_label_scan_accum >= 1.0) {
            rt->buckme_label_scan_accum = 0.0;
            sync_buckme_limit_labels(*rt);
        }
    }

    rt->ui_refresh_accum += dt;
    if (rt->ui_refresh_accum >= 1.0) {
        rt->ui_refresh_accum = 0.0;
        bool menu_open = true;
        if (rt->menu_ext) {
            const size_t need_open =
                offsetof(vise_menu_ext_v1, is_menu_open) + sizeof(rt->menu_ext->is_menu_open);
            if (rt->menu_ext->size >= need_open && rt->menu_ext->is_menu_open) {
                menu_open = (rt->menu_ext->is_menu_open() != 0);
            }
        }
        if (menu_open) {
            sync_menu_rows(*rt, true);
        }
    }
}

// ---------- Public C11 interop API (`money_uncap_get_api_v1`) ----------

int32_t VISE_CALL api_is_uncapped()
{
    return g_remove_money_cap.load(std::memory_order_acquire) ? 1 : 0;
}

vise_status_t VISE_CALL api_set_uncapped(int32_t enabled)
{
    std::lock_guard<std::mutex> lk(g_rt_mtx);
    if (!g_rt || !g_rt->active.load(std::memory_order_acquire))
        return VISE_ERR_UNAVAILABLE;
    g_remove_money_cap.store(enabled != 0, std::memory_order_release);
    g_rt->pending_set_from_api.store(enabled != 0 ? 1 : 0, std::memory_order_release);
    return VISE_OK;
}

int64_t VISE_CALL api_get_ceiling()
{
    return g_uncap_ceiling.load(std::memory_order_acquire);
}

int32_t VISE_CALL api_is_backend_active()
{
    return g_backend_mode.load(std::memory_order_acquire) != MONEY_UNCAP_MODE_STANDBY ? 1 : 0;
}

int32_t VISE_CALL api_get_mode()
{
    return g_backend_mode.load(std::memory_order_acquire);
}

const money_uncap_api_v1 kPublicApi = {
    sizeof(money_uncap_api_v1),
    MONEY_UNCAP_API_MAJOR,
    MONEY_UNCAP_API_MINOR,
    &api_is_uncapped,
    &api_set_uncapped,
    &api_get_ceiling,
    &api_is_backend_active,
    &api_get_mode,
};

} // namespace

extern "C" {

#ifdef _WIN32
__declspec(dllexport)
#endif
const money_uncap_api_v1* VISE_CALL money_uncap_get_api_v1(void)
{
    return &kPublicApi;
}

} // extern "C"

VISE_PLUGIN_ENTRY(const vise_host_api_v1* host_api, vise_plugin_info_v1* info)
{
    if (!host_api || !info)
        return VISE_ERR_INVALID_ARG;
    const size_t min_size =
        offsetof(vise_host_api_v1, unregister_tick) + sizeof(host_api->unregister_tick);
    if (host_api->abi_major != VISE_ABI_MAJOR || host_api->size < min_size)
        return VISE_ERR_ABI_MISMATCH;

    info->size = sizeof(*info);
    info->abi_major = VISE_ABI_MAJOR;
    info->abi_minor = (host_api->abi_minor < VISE_ABI_MINOR) ? host_api->abi_minor : VISE_ABI_MINOR;
    info->name = vise::view("Money Uncap");
    info->version = vise::view(MONEY_UNCAP_VERSION);
    info->author = vise::view("GTA VI Mods");

    auto rt = std::make_unique<PluginRuntime>();
    rt->host = vise::Host(host_api);
    rt->root_dir = resolve_plugin_root();
    rt->config_loc = resolve_money_uncap_config(rt->root_dir);
    rt->diag_path = rt->root_dir / "money_uncap_diag.log";
    rt->cfg = rt->config_loc.load_path.empty()
                  ? money_uncap::Config{}
                  : money_uncap::load_config_file(rt->config_loc.load_path);
    if (rt->config_loc.needs_persist) {
        (void)gta6_mods::save_user_config_mirrored(
            rt->config_loc, money_uncap::serialize_config_json(rt->cfg));
    }
    rt->host.log(VISE_LOG_INFO,
                 "[MoneyUncap] User config (" +
                     std::string(gta6_mods::config_source_name(rt->config_loc.source)) +
                     "): " + rt->config_loc.primary_path.string());
    rt->toggle_vk = money_uncap::parse_hotkey_vk(rt->cfg.toggle_hotkey);

    g_image_base.store(0u, std::memory_order_release);
    g_slots_state.store(0, std::memory_order_release);
    g_currency_slot_count = 0u;
    g_excluded_goal_slot_count = 0u;
    g_cap_table_protected.store(false, std::memory_order_release);
    g_protected_slot_count = 0u;
    g_backend_mode.store(MONEY_UNCAP_MODE_STANDBY, std::memory_order_release);

    try_install_backend(*rt);
    g_uncap_ceiling.store(rt->cfg.uncap_ceiling, std::memory_order_release);
    g_remove_money_cap.store(rt->cfg.remove_money_cap, std::memory_order_release);
    rt->active.store(true, std::memory_order_release);

    if (rt->host.has_events()) {
        (void)rt->host.subscribe_event("money_uncap:set", &on_set_event, rt.get(), &rt->evt_set_handle);
        (void)rt->host.subscribe_event("money_uncap:toggle", &on_toggle_event, rt.get(), &rt->evt_toggle_handle);
        (void)rt->host.subscribe_event("money_uncap:query", &on_query_event, rt.get(), &rt->evt_query_handle);
        (void)rt->host.subscribe_event("money_uncap:diag", &on_diag_event, rt.get(), &rt->evt_diag_handle);
    }
    if (rt->host.has_keyboard()) {
        (void)rt->host.register_key(&on_key, rt.get(), &rt->key_handle);
    }
    if (rt->host.register_tick(&on_tick, rt.get(), &rt->tick_handle) != VISE_OK) {
        if (rt->hook_db_max_installed && rt->hook_db_max_handle.id != 0u)
            (void)rt->host.unregister_hook(rt->hook_db_max_handle);
        if (rt->hook_slot_room_installed && rt->hook_slot_room_handle.id != 0u)
            (void)rt->host.unregister_hook(rt->hook_slot_room_handle);
        if (rt->hook_max_qty_installed && rt->hook_max_qty_handle.id != 0u)
            (void)rt->host.unregister_hook(rt->hook_max_qty_handle);
        return VISE_ERR_UNAVAILABLE;
    }

    {
        std::lock_guard<std::mutex> lk(g_rt_mtx);
        g_rt = rt.release();
    }
    apply_state_on_tick(*g_rt, false);
    return VISE_OK;
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* /*host_api*/)
{
    PluginRuntime* rt = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_rt_mtx);
        rt = g_rt;
        g_rt = nullptr;
    }
    if (!rt)
        return;

    rt->active.store(false, std::memory_order_release);
    rt->cfg.remove_money_cap = false;
    rt->cfg.protect_saved_balances = false;
    g_remove_money_cap.store(false, std::memory_order_release);
    sync_cash_cap_table_for_save_load(*rt); // Unpublishes guard & restores vanilla DB1 cap_arr rows
    sync_buckme_limit_labels(*rt);          // Clears any VISE text-label overrides on BuckMe
    g_cap_table_protected.store(false, std::memory_order_release);
    g_protected_slot_count = 0u;
    g_backend_mode.store(MONEY_UNCAP_MODE_STANDBY, std::memory_order_release);
    g_image_base.store(0u, std::memory_order_release);
    g_slots_state.store(0, std::memory_order_release);

    detach_vise_menu(*rt);

    if (rt->key_handle.id != 0u)
        (void)rt->host.unregister_key(rt->key_handle);
    if (rt->evt_set_handle.id != 0u)
        (void)rt->host.unsubscribe_event(rt->evt_set_handle);
    if (rt->evt_toggle_handle.id != 0u)
        (void)rt->host.unsubscribe_event(rt->evt_toggle_handle);
    if (rt->evt_query_handle.id != 0u)
        (void)rt->host.unsubscribe_event(rt->evt_query_handle);
    if (rt->evt_diag_handle.id != 0u)
        (void)rt->host.unsubscribe_event(rt->evt_diag_handle);
    if (rt->tick_handle.id != 0u)
        (void)rt->host.unregister_tick(rt->tick_handle);
    if (rt->hook_db_max_installed && rt->hook_db_max_handle.id != 0u)
        (void)rt->host.unregister_hook(rt->hook_db_max_handle);
    if (rt->hook_slot_room_installed && rt->hook_slot_room_handle.id != 0u)
        (void)rt->host.unregister_hook(rt->hook_slot_room_handle);
    if (rt->hook_max_qty_installed && rt->hook_max_qty_handle.id != 0u)
        (void)rt->host.unregister_hook(rt->hook_max_qty_handle);

    delete rt;
}

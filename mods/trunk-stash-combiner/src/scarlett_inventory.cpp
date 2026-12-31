#include "trunk_combiner/scarlett_inventory.hpp"

#include <vise_game.hpp>
#include <vise_natives.hpp>

#include <array>
#include <cstddef>
#include <cstring>

#if defined(_WIN32) && defined(_MSC_VER)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#  define TRUNK_COMBINER_HAS_SEH 1
#else
#  define TRUNK_COMBINER_HAS_SEH 0
#endif

namespace trunk_combiner {
namespace {

constexpr uintptr_t kMinValidPtr = 0x10000u;
constexpr uintptr_t kMaxUserPtr  = 0x00007FFFFFFEFFFFull;

struct CodeCheck {
    uintptr_t rva;
    std::size_t len;
    uint8_t bytes[16];
};

// Byte-for-byte verified GTA VI 1.0.2.1 prologues from letilav0/VISE:
// core/src/cash.cpp, core/include/vise/clothing_inventory.hpp, core/src/native_items.cpp,
// docs/re-notes-wardrobe-sections.md.
constexpr CodeCheck kCheckInvById = {
    Scarlett1021Rvas::kInventoryById, 16u,
    {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48,
     0x8D, 0xB1, 0x00, 0x78, 0x00, 0x00, 0x48, 0x89}};

constexpr CodeCheck kCheckInvReady = {
    Scarlett1021Rvas::kInventoryReady, 12u,
    {0x48, 0x89, 0xD0, 0x48, 0x85, 0xD2, 0x74, 0x0A,
     0x89, 0xCA, 0x48, 0x89}};

constexpr CodeCheck kCheckGuidFind = {
    Scarlett1021Rvas::kGuidFind, 16u,
    {0x48, 0x83, 0x3A, 0x00, 0x74, 0x18, 0x48, 0x83,
     0x7A, 0x08, 0x00, 0x49, 0x89, 0xD0, 0x74, 0x0E}};

constexpr CodeCheck kCheckSetQty = {
    Scarlett1021Rvas::kItemSetQuantity, 16u,
    {0x48, 0x85, 0xD2, 0x78, 0x08, 0x48, 0x89, 0xD0,
     0x48, 0x89, 0x51, 0x18, 0xC3, 0x48, 0x8B, 0x41}};

// Verified 16-byte prologues disassembled directly from game_scarlett_master.exe 1.0.2.1:
constexpr CodeCheck kCheckGetVehFromHandle = {
    Scarlett1021Rvas::kGetVehicleFromHandle, 16u,
    {0x56, 0x48, 0x83, 0xEC, 0x20, 0xE8, 0x76, 0x22,
     0x70, 0xFF, 0x48, 0x85, 0xC0, 0x74, 0x1E, 0x48}};

constexpr CodeCheck kCheckGlobalEcsG21 = {
    Scarlett1021Rvas::kGlobalEcsG21, 16u,
    {0xB8, 0x11, 0x05, 0x00, 0x00, 0x48, 0x8D, 0x15,
     0x14, 0x4F, 0xAE, 0x05, 0xC4, 0xE2, 0x78, 0xF7}};

constexpr CodeCheck kCheckGlobalEcsG22 = {
    Scarlett1021Rvas::kGlobalEcsG22, 16u,
    {0xB8, 0x11, 0x05, 0x00, 0x00, 0x48, 0x8D, 0x15,
     0x44, 0x49, 0x1B, 0x0A, 0xC4, 0xE2, 0x78, 0xF7}};

constexpr CodeCheck kCheckGlobalEcsG23 = {
    Scarlett1021Rvas::kGlobalEcsG23, 16u,
    {0xB8, 0x11, 0x05, 0x00, 0x00, 0x48, 0x8D, 0x15,
     0x54, 0xAD, 0x51, 0x09, 0xC4, 0xE2, 0x78, 0xF7}};

constexpr CodeCheck kCheckGlobalEcsG24 = {
    Scarlett1021Rvas::kGlobalEcsG24, 16u,
    {0xB8, 0x11, 0x05, 0x00, 0x00, 0x48, 0x8D, 0x15,
     0xA4, 0x6F, 0x67, 0x0A, 0xC4, 0xE2, 0x78, 0xF7}};

constexpr CodeCheck kCheckGlobalEcsG33 = {
    Scarlett1021Rvas::kGlobalEcsG33, 16u,
    {0xB8, 0x11, 0x05, 0x00, 0x00, 0x48, 0x8D, 0x15,
     0x44, 0xBF, 0xE9, 0x09, 0xC4, 0xE2, 0x78, 0xF7}};

constexpr CodeCheck kTxChecks[] = {
    {Scarlett1021Rvas::kNewTransaction, 12u,
     {0x48, 0x83, 0xEC, 0x28, 0x89, 0xD0, 0x48, 0x8D, 0x54, 0x24, 0x27, 0x44}},
    {Scarlett1021Rvas::kMakeChange, 12u,
     {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81, 0xEC, 0x48}},
    {Scarlett1021Rvas::kAddChange, 12u,
     {0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x81, 0xEC, 0x18, 0x02, 0x00, 0x00}},
    {Scarlett1021Rvas::kFreeChange, 12u,
     {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48}},
    {Scarlett1021Rvas::kAddRemoval, 12u,
     {0xE9, 0x8B, 0xBC, 0x21, 0xFC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC}},
    {Scarlett1021Rvas::kCommitTransaction, 12u,
     {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x89, 0xD6, 0x49, 0x8B}},
};

// Matches BankRemoval layout verified in letilav0/VISE core/include/vise/cash.hpp.
struct InvRemovalRecord {
    const void* vtable = nullptr;
    uint64_t zero = 0u;
    uint32_t reason = 0u;
    uint8_t flag = 0u;
    uint8_t pad[3]{};
    uint8_t instance[16]{};
    int64_t amount = 0;
    uint32_t item = 0u;
    uint32_t pad2 = 0u;
};
static_assert(offsetof(InvRemovalRecord, reason) == 0x10u);
static_assert(offsetof(InvRemovalRecord, instance) == 0x18u);
static_assert(offsetof(InvRemovalRecord, amount) == 0x28u);
static_assert(offsetof(InvRemovalRecord, item) == 0x30u);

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

void read_item_info_stash_weight_unguarded(const uint8_t* p_info,
                                           uint32_t& out_size_tag,
                                           int64_t& out_weight) noexcept
{
    out_size_tag = 0u;
    out_weight = 0;
    if (!valid_aligned_ptr(p_info))
        return;

    uint16_t tag_cnt = 0u;
    const uint8_t* tag_arr = nullptr;
    std::memcpy(&tag_cnt, p_info + Scarlett1021Rvas::kItemInfoTagCntOff, sizeof(tag_cnt));
    std::memcpy(&tag_arr, p_info + Scarlett1021Rvas::kItemInfoTagArrOff, sizeof(tag_arr));
    if (tag_cnt == 0u || tag_cnt > 64u || !valid_aligned_ptr(tag_arr))
        return;

    for (uint16_t ti = 0u; ti < tag_cnt; ++ti) {
        const uint8_t* ent =
            tag_arr + static_cast<std::size_t>(ti) * Scarlett1021Rvas::kTagEntryStride;
        uint32_t tag_hash = 0u;
        uint32_t tag_type = 0u;
        std::memcpy(&tag_hash, ent + 0x00u, sizeof(tag_hash));
        std::memcpy(&tag_type, ent + 0x04u, sizeof(tag_type));
        if (tag_type != kItemPropertyTagTypeHash)
            continue;
        const int64_t w = vanilla_stash_weight_for_size_tag(tag_hash);
        if (w > 0) {
            out_size_tag = tag_hash;
            out_weight = w;
            return;
        }
    }
}

struct ItemWeightLookupCall {
    uintptr_t db1_root_ptr_addr = 0u;
    uint32_t item_hash = 0u;
    uint32_t size_tag_hash = 0u;
    int64_t weight = 0;
    bool faulted = false;
};

void seh_lookup_item_stash_weight(ItemWeightLookupCall* c) noexcept
{
#if TRUNK_COMBINER_HAS_SEH
    __try {
#endif
        if (c->db1_root_ptr_addr < kMinValidPtr || c->item_hash == 0u)
            return;
        const uint8_t* db1 = nullptr;
        std::memcpy(&db1, reinterpret_cast<const void*>(c->db1_root_ptr_addr), sizeof(db1));
        if (!valid_aligned_ptr(db1))
            return;

        const uint8_t* item_arr = nullptr;
        uint16_t item_cnt = 0u;
        std::memcpy(&item_arr, db1 + 0x58u, sizeof(item_arr));
        std::memcpy(&item_cnt, db1 + 0x60u, sizeof(item_cnt));
        if (!valid_aligned_ptr(item_arr) || item_cnt == 0u)
            return;

        uint32_t lo = 0u;
        uint32_t hi = static_cast<uint32_t>(item_cnt);
        while (lo < hi) {
            const uint32_t mid = lo + ((hi - lo) >> 1u);
            const uint8_t* row = item_arr + static_cast<std::size_t>(mid) * 0x68u;
            uint32_t cur = 0u;
            std::memcpy(&cur, row, sizeof(cur));
            if (cur == c->item_hash) {
                read_item_info_stash_weight_unguarded(row + 0x08u, c->size_tag_hash, c->weight);
                return;
            }
            if (cur < c->item_hash)
                lo = mid + 1u;
            else
                hi = mid;
        }
#if TRUNK_COMBINER_HAS_SEH
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        c->size_tag_hash = 0u;
        c->weight = 0;
        c->faulted = true;
    }
#endif
}

bool in_image(uintptr_t rva, std::size_t size, uint64_t image_size) noexcept
{
    if (rva == 0u || image_size == 0u || size > image_size)
        return false;
    return static_cast<uint64_t>(rva) <= image_size - size;
}

bool match_code_raw(uintptr_t base, uint64_t image_size, const CodeCheck& check) noexcept
{
    if (!in_image(check.rva, check.len, image_size))
        return false;
    return std::memcmp(reinterpret_cast<const void*>(base + check.rva), check.bytes, check.len) == 0;
}

struct ResolveProbe {
    uintptr_t base = 0u;
    uint64_t image_size = 0u;
    bool inv_by_id_ok = false;
    bool inv_ready_ok = false;
    bool guid_find_ok = false;
    bool set_qty_ok = false;
    bool tx_ok = false;
    bool ecs_ok = false;
    bool faulted = false;
};

void seh_probe_1021(ResolveProbe* p) noexcept
{
#if TRUNK_COMBINER_HAS_SEH
    __try {
#endif
        p->inv_by_id_ok =
            in_image(Scarlett1021Rvas::kInventoryManager, sizeof(void*), p->image_size) &&
            match_code_raw(p->base, p->image_size, kCheckInvById);
        p->inv_ready_ok = match_code_raw(p->base, p->image_size, kCheckInvReady);
        p->guid_find_ok = match_code_raw(p->base, p->image_size, kCheckGuidFind);
        p->set_qty_ok = match_code_raw(p->base, p->image_size, kCheckSetQty);
        p->ecs_ok =
            match_code_raw(p->base, p->image_size, kCheckGetVehFromHandle) &&
            match_code_raw(p->base, p->image_size, kCheckGlobalEcsG21) &&
            match_code_raw(p->base, p->image_size, kCheckGlobalEcsG22) &&
            match_code_raw(p->base, p->image_size, kCheckGlobalEcsG23) &&
            match_code_raw(p->base, p->image_size, kCheckGlobalEcsG24) &&
            match_code_raw(p->base, p->image_size, kCheckGlobalEcsG33);

        bool tx_all = in_image(Scarlett1021Rvas::kNoTransactionId, sizeof(uint32_t), p->image_size) &&
                      in_image(Scarlett1021Rvas::kNoItemId, 16u, p->image_size);
        for (const auto& c : kTxChecks) {
            if (!match_code_raw(p->base, p->image_size, c)) {
                tx_all = false;
                break;
            }
        }
        p->tx_ok = tx_all;
#if TRUNK_COMBINER_HAS_SEH
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        p->faulted = true;
    }
#endif
}

void discard_tx_raw(uint64_t tx) noexcept
{
    if (tx < kMinValidPtr)
        return;
    using AbortFn = void (*)(uint64_t);
    using DeleteFn = void (*)(uint64_t, uint32_t);
    const void* const* vtable = nullptr;
    std::memcpy(&vtable, reinterpret_cast<const void*>(static_cast<uintptr_t>(tx)), sizeof(vtable));
    if (!valid_ptr(vtable))
        return;
    if (valid_ptr(vtable[9]))
        reinterpret_cast<AbortFn>(const_cast<void*>(vtable[9]))(tx);
    if (valid_ptr(vtable[3]))
        reinterpret_cast<DeleteFn>(const_cast<void*>(vtable[3]))(tx, 1u);
}

struct TreeReadCall {
    void* const* inv_mgr = nullptr;
    void* (*inv_by_id)(void*, uint32_t) = nullptr;
    uint32_t (*inv_ready)(uint32_t, uint64_t) = nullptr;
    void* (*guid_find)(void*, const void*) = nullptr;
    int32_t inv_id = -1;
    uint8_t target_guid[16]{};
    bool by_guid = false;
    bool skip_wardrobe_and_weapons = false;
    RawInventoryNode* out_nodes = nullptr;
    uintptr_t* visited_addrs = nullptr;
    uint32_t max_nodes = 0u;
    uint32_t max_depth = 6u;
    uint32_t count = 0u;
    bool ok = false;
    bool faulted = false;
};

void walk_item_unguarded(TreeReadCall* c,
                         const uint8_t* item,
                         int32_t root_slot,
                         uint32_t depth,
                         int32_t parent_idx) noexcept
{
    if (!valid_aligned_ptr(item) || c->count >= c->max_nodes || depth > c->max_depth)
        return;

    const auto addr = reinterpret_cast<uintptr_t>(item);
    for (uint32_t i = 0u; i < c->count; ++i) {
        if (c->visited_addrs[i] == addr)
            return;
    }

    const uint32_t my_idx = c->count++;
    c->visited_addrs[my_idx] = addr;

    RawInventoryNode node{};
    node.root_slot = root_slot;
    node.depth = depth;
    node.parent_node_index = parent_idx;

    std::memcpy(node.guid.bytes.data(), item + Scarlett1021Rvas::kItemGuidOffset, 16u);
    std::memcpy(&node.quantity, item + Scarlett1021Rvas::kItemQtyOffset, sizeof(node.quantity));
    std::memcpy(&node.slot_hash, item + Scarlett1021Rvas::kItemSlotHashOff, sizeof(node.slot_hash));

    uint32_t raw_flags = 0u;
    std::memcpy(&raw_flags, item + Scarlett1021Rvas::kItemFlagsOff, sizeof(raw_flags));
    node.flags = static_cast<uint8_t>(raw_flags & 0xFFu);

    const uint8_t* p_info = nullptr;
    std::memcpy(&p_info, item + Scarlett1021Rvas::kItemInfoPtrOff, sizeof(p_info));
    if (valid_aligned_ptr(p_info)) {
        std::memcpy(&node.item_hash, p_info + Scarlett1021Rvas::kItemInfoHashOff,
                    sizeof(node.item_hash));
        std::memcpy(&node.category_hash, p_info + Scarlett1021Rvas::kItemInfoCatOff,
                    sizeof(node.category_hash));

        // Read container SlotDef[12B] table directly from p_info->+0x00 (verified 0x02EE3BE0 / 0x0333A3B0).
        const uint8_t* slot_table = nullptr;
        std::memcpy(&slot_table, p_info + Scarlett1021Rvas::kItemInfoSlotTblOff, sizeof(slot_table));
        if (valid_aligned_ptr(slot_table)) {
            uint16_t scnt = 0u;
            const uint8_t* sarr = nullptr;
            std::memcpy(&scnt, slot_table + Scarlett1021Rvas::kSlotTableCntOff, sizeof(scnt));
            std::memcpy(&sarr, slot_table + Scarlett1021Rvas::kSlotTableArrOff, sizeof(sarr));
            if (scnt > 0u && scnt <= 256u && valid_aligned_ptr(sarr)) {
                node.total_slot_defs = scnt;
                for (uint16_t si = 0u; si < scnt; ++si) {
                    const uint8_t* ent = sarr + static_cast<std::size_t>(si) * Scarlett1021Rvas::kSlotDefStride;
                    RawSlotDef sd{};
                    std::memcpy(&sd.slot_hash, ent + 0x00u, sizeof(sd.slot_hash));
                    std::memcpy(&sd.max_distinct_stacks, ent + 0x04u, sizeof(sd.max_distinct_stacks));
                    std::memcpy(&sd.max_total_units, ent + 0x08u, sizeof(sd.max_total_units));
                    if (node.slot_def_count < node.slot_defs.size()) {
                        node.slot_defs[node.slot_def_count++] = sd;
                    } else if (sd.slot_hash == Scarlett1021Rvas::kStashBagLootSlotHash) {
                        node.slot_defs[node.slot_defs.size() - 1u] = sd;
                    }
                }
            }
        }

        // Read TAG_ITEM_PROPERTY (0x42D03BDE) size-tag stash weight from p_info->+0x30/+0x38
        // (verified GTA VI 1.0.2.1 DB1 CItemInfo layout & prog_08D17348 0x0E4D49).
        read_item_info_stash_weight_unguarded(p_info, node.size_tag_hash, node.stash_unit_weight);

        // Read per-item CapEntry[16B] table directly from p_info->+0x40 (verified 0x02EB6C56 / 0x02EBE5C0).
        uint16_t cap_cnt = 0u;
        const uint8_t* cap_arr = nullptr;
        std::memcpy(&cap_cnt, p_info + Scarlett1021Rvas::kItemInfoCapCntOff, sizeof(cap_cnt));
        std::memcpy(&cap_arr, p_info + Scarlett1021Rvas::kItemInfoCapArrOff, sizeof(cap_arr));
        if (cap_cnt > 0u && cap_cnt <= 64u && valid_aligned_ptr(cap_arr)) {
            int64_t default_max = 0;
            bool has_default = false;
            bool found_exact = false;
            for (uint16_t ci = 0u; ci < cap_cnt; ++ci) {
                const uint8_t* ent = cap_arr + static_cast<std::size_t>(ci) * Scarlett1021Rvas::kCapEntryStride;
                int64_t mq = 0;
                uint32_t sh = 0u;
                std::memcpy(&mq, ent + 0x00u, sizeof(mq));
                std::memcpy(&sh, ent + 0x08u, sizeof(sh));
                if (mq == -1 || mq >= 2)
                    node.is_stackable = true;
                if (sh == Scarlett1021Rvas::kDefaultCapSlotHash) {
                    default_max = mq;
                    has_default = true;
                }
                if (sh == node.slot_hash && !found_exact) {
                    node.item_max_qty = mq;
                    node.has_item_max_qty = true;
                    found_exact = true;
                }
            }
            if (!found_exact && has_default) {
                node.item_max_qty = default_max;
                node.has_item_max_qty = true;
            }
        }
    }

    if (parent_idx >= 0 && static_cast<uint32_t>(parent_idx) < my_idx) {
        node.parent_guid = c->out_nodes[parent_idx].guid;
    } else {
        const uint8_t* p_parent = nullptr;
        std::memcpy(&p_parent, item + Scarlett1021Rvas::kItemParentPtrOff, sizeof(p_parent));
        if (valid_aligned_ptr(p_parent))
            std::memcpy(node.parent_guid.bytes.data(), p_parent + Scarlett1021Rvas::kItemGuidOffset, 16u);
    }

    uint16_t raw_child_count = 0u;
    std::memcpy(&raw_child_count, item + Scarlett1021Rvas::kItemChildCountOff, sizeof(raw_child_count));
    const void* const* child_arr = nullptr;
    std::memcpy(&child_arr, item + Scarlett1021Rvas::kItemChildrenPtrOff, sizeof(child_arr));

    const uint32_t safe_children =
        (raw_child_count > 0u && raw_child_count <= 256u && valid_aligned_ptr(child_arr))
            ? static_cast<uint32_t>(raw_child_count)
            : 0u;
    // A corrupt or truncated child array must never look like an empty donor.
    // Only the validated count below is safe to traverse.
    node.child_count = raw_child_count;
    c->out_nodes[my_idx] = node;

    const bool skip_children =
        c->skip_wardrobe_and_weapons &&
        (node.item_hash == Scarlett1021Rvas::kWardrobeItemHash ||
         node.item_hash == Scarlett1021Rvas::kWeaponLoadoutItemHash);

    if (safe_children > 0u && !skip_children && depth < c->max_depth) {
        for (uint32_t ci = 0u; ci < safe_children && c->count < c->max_nodes; ++ci) {
            const uint8_t* child = nullptr;
            std::memcpy(&child, child_arr + ci, sizeof(child));
            if (valid_aligned_ptr(child))
                walk_item_unguarded(c, child, root_slot, depth + 1u, static_cast<int32_t>(my_idx));
        }
    }
}

void seh_read_inventory_tree(TreeReadCall* c) noexcept
{
#if TRUNK_COMBINER_HAS_SEH
    __try {
#endif
        if (!c->inv_mgr || !c->inv_by_id || !c->out_nodes || !c->visited_addrs || c->max_nodes == 0u)
            return;
        void* const mgr = *c->inv_mgr;
        if (!valid_aligned_ptr(mgr))
            return;
        void* const inv = c->inv_by_id(mgr, static_cast<uint32_t>(c->inv_id));
        if (!valid_aligned_ptr(inv))
            return;

        uint32_t id_field = 0u;
        uint64_t storage = 0u;
        std::memcpy(&id_field, static_cast<const uint8_t*>(inv) + Scarlett1021Rvas::kInvIdOffset,
                    sizeof(id_field));
        std::memcpy(&storage, static_cast<const uint8_t*>(inv) + Scarlett1021Rvas::kInvStorageOffset,
                    sizeof(storage));
        if (c->inv_ready && storage >= kMinValidPtr && c->inv_ready(id_field, storage) == 0u)
            return;

        if (c->by_guid) {
            if (!c->guid_find || storage < kMinValidPtr)
                return;
            alignas(16) uint8_t aligned_guid[16]{};
            std::memcpy(aligned_guid, c->target_guid, sizeof(aligned_guid));
            const auto* target = static_cast<const uint8_t*>(
                c->guid_find(reinterpret_cast<void*>(static_cast<uintptr_t>(storage)), aligned_guid));
            // Only a completed lookup in the requested, ready inventory proves absence.
            // Invalid pointers, unavailable storage and SEH faults remain failed reads.
            if (!target) {
                // FindByGuid also returns null for an invalid key with either half zero.
                uint64_t halves[2]{};
                std::memcpy(halves, aligned_guid, sizeof(halves));
                c->ok = c->inv_ready != nullptr && id_field == static_cast<uint32_t>(c->inv_id) &&
                        halves[0] != 0u && halves[1] != 0u;
                return;
            }
            if (!valid_aligned_ptr(target))
                return;
            walk_item_unguarded(c, target, -1, 0u, -1);
            c->ok = true;
            return;
        }

        const auto* roots_base =
            static_cast<const uint8_t*>(inv) + Scarlett1021Rvas::kInvRootsOffset;
        for (uint32_t slot = 0u; slot < Scarlett1021Rvas::kInvRootCount && c->count < c->max_nodes;
             ++slot) {
            const uint8_t* root = nullptr;
            std::memcpy(&root, roots_base + static_cast<std::size_t>(slot) * sizeof(void*),
                        sizeof(root));
            if (valid_aligned_ptr(root))
                walk_item_unguarded(c, root, static_cast<int32_t>(slot), 0u, -1);
        }
        c->ok = true;
#if TRUNK_COMBINER_HAS_SEH
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        c->ok = false;
        c->faulted = true;
    }
#endif
}

struct ObjectInvScanCall {
    void* const* inv_mgr = nullptr;
    void* (*inv_by_id)(void*, uint32_t) = nullptr;
    int32_t* out_ids = nullptr;
    uint32_t max_probe = 0u;
    uint32_t max_results = 0u;
    uint32_t count = 0u;
    bool faulted = false;
};

void add_unique_obj_inv_id(ObjectInvScanCall* c, uint32_t id) noexcept
{
    if (id == 0u || id == 0xFFFFFFFFu)
        return;
    const auto sid = static_cast<int32_t>(id);
    for (uint32_t i = 0u; i < c->count; ++i) {
        if (c->out_ids[i] == sid)
            return;
    }
    if (c->count < c->max_results)
        c->out_ids[c->count++] = sid;
}

void seh_find_active_object_invs(ObjectInvScanCall* c) noexcept
{
#if TRUNK_COMBINER_HAS_SEH
    __try {
#endif
        if (!c->inv_mgr || !c->out_ids || c->max_results == 0u)
            return;
        const auto* mgr = static_cast<const uint8_t*>(*c->inv_mgr);
        if (!valid_aligned_ptr(mgr))
            return;

        constexpr uint32_t kObjectInvDomainMask = 0xFF000000u;
        constexpr uint32_t kObjectInvPrefix     = 0xA3000000u;

        // Verified 1.0.2.1 CInventoryManager::GetById (0x00B44D50) Swiss table walk:
        // finds all active 0xA3xxxxxx world-object inventories in O(groups) regardless of
        // how high sequential IDs have climbed over a long session.
        uint32_t group_count = 0u;
        uintptr_t groups_ptr = 0u;
        std::memcpy(&group_count, mgr + Scarlett1021Rvas::kInvMgrGroupsCountOff, sizeof(group_count));
        std::memcpy(&groups_ptr, mgr + Scarlett1021Rvas::kInvMgrGroupsPtrOff, sizeof(groups_ptr));

        if (group_count > 0u && group_count <= 4096u &&
            valid_aligned_ptr(reinterpret_cast<const void*>(groups_ptr))) {
            for (uint32_t g = 0u; g < group_count && c->count < c->max_results; ++g) {
                const auto* grp = reinterpret_cast<const uint8_t*>(
                    groups_ptr + static_cast<uintptr_t>(g) * Scarlett1021Rvas::kInvMgrGroupStride);
                for (uint32_t j = 0u; j < 16u && c->count < c->max_results; ++j) {
                    const uint8_t ctrl = grp[j];
                    if ((ctrl & 0x80u) != 0u)
                        continue; // empty (0x80) or deleted (0xFE)
                    const uint8_t* entry = grp + 0x10u + static_cast<std::size_t>(j) * 0x10u;
                    uint32_t inv_id = 0u;
                    const void* inv_ptr = nullptr;
                    std::memcpy(&inv_id, entry + 0x00u, sizeof(inv_id));
                    std::memcpy(&inv_ptr, entry + 0x08u, sizeof(inv_ptr));
                    if ((inv_id & kObjectInvDomainMask) == kObjectInvPrefix &&
                        valid_aligned_ptr(inv_ptr)) {
                        add_unique_obj_inv_id(c, inv_id);
                    }
                }
            }
            return;
        }

        // Fallback if Swiss table pointers aren't populated yet.
        if (!c->inv_by_id)
            return;
        for (uint32_t i = 1u; i <= c->max_probe && c->count < c->max_results; ++i) {
            const uint32_t candidate = kObjectInvPrefix | i;
            void* const inv = c->inv_by_id(const_cast<uint8_t*>(mgr), candidate);
            if (valid_aligned_ptr(inv))
                add_unique_obj_inv_id(c, candidate);
        }
#if TRUNK_COMBINER_HAS_SEH
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        c->faulted = true;
    }
#endif
}

struct YscArrayReadCall {
    uint64_t arr_ptr = 0u;
    vise::NativeHandle* out_handles = nullptr;
    uint32_t max_handles = 0u;
    uint32_t header_count = 0u;
    uint32_t header_cap = 0u;
    uint32_t header_elem_size = 0u;
    uint32_t copied = 0u;
    bool ok = false;
    bool faulted = false;
};

void seh_read_ysc_entity_array(YscArrayReadCall* c) noexcept
{
#if TRUNK_COMBINER_HAS_SEH
    __try {
#endif
        const auto* base = reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(c->arr_ptr));
        if (!valid_aligned_ptr(base) || !c->out_handles || c->max_handles == 0u)
            return;

        // Verified 1.0.2.1 RAGE9 YscArray layout (entity-lifecycle-1.0.2.1.md Â§5 & phone.md):
        //   +0x08 u32 count, +0x0C u32 capacity, +0x10 u32 elem_size, +0x28 data[]
        std::memcpy(&c->header_count, base + 0x08u, sizeof(c->header_count));
        std::memcpy(&c->header_cap, base + 0x0Cu, sizeof(c->header_cap));
        std::memcpy(&c->header_elem_size, base + 0x10u, sizeof(c->header_elem_size));

        if (c->header_elem_size != 16u || c->header_count > 512u)
            return;
        if (c->header_cap != 0u && c->header_count > c->header_cap)
            return;

        const uint32_t to_copy =
            (c->header_count < c->max_handles) ? c->header_count : c->max_handles;
        const uint8_t* elems = base + 0x28u;
        for (uint32_t i = 0u; i < to_copy; ++i) {
            vise::NativeHandle h{};
            std::memcpy(&h.lo, elems + static_cast<std::size_t>(i) * 16u, sizeof(h.lo));
            std::memcpy(&h.hi, elems + static_cast<std::size_t>(i) * 16u + 8u, sizeof(h.hi));
            c->out_handles[c->copied++] = h;
        }
        c->ok = true;
#if TRUNK_COMBINER_HAS_SEH
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        c->ok = false;
        c->faulted = true;
    }
#endif
}

void read_entity_ecs_unguarded(const uint8_t* ent,
                               void* (*ecs_g21)(uint32_t),
                               void* (*ecs_g22)(uint32_t),
                               void* (*ecs_g23)(uint32_t),
                               EntityEcsStorageInfo& out) noexcept
{
    out = {};
    if (!valid_aligned_ptr(ent))
        return;

    out.entity_type = ent[0x30u];
    std::memcpy(&out.ecs_id, ent + 0x9Cu, sizeof(out.ecs_id));
    const uint8_t* archetype = nullptr;
    std::memcpy(&archetype, ent + 0x20u, sizeof(archetype));
    if (valid_aligned_ptr(archetype))
        std::memcpy(&out.model_hash64, archetype + 0x60u, sizeof(out.model_hash64));

    if (out.ecs_id == 0u)
        return;

    if (ecs_g21) {
        const auto* g21 = static_cast<const uint8_t*>(ecs_g21(out.ecs_id));
        if (valid_aligned_ptr(g21)) {
            out.has_g21 = true;
            std::memcpy(&out.g21_inv_id, g21 + 0x1030u, sizeof(out.g21_inv_id));
            std::memcpy(out.g21_guid.bytes.data(), g21 + 0x1038u, 16u);
        }
    }

    if (ecs_g22) {
        const auto* g22 = static_cast<const uint8_t*>(ecs_g22(out.ecs_id));
        if (valid_aligned_ptr(g22)) {
            out.has_g22 = true;
            std::memcpy(&out.g22_loot_cash, g22 + 0x1F0u, sizeof(out.g22_loot_cash));
        }
    }

    if (ecs_g23) {
        const auto* g23 = static_cast<const uint8_t*>(ecs_g23(out.ecs_id));
        if (valid_aligned_ptr(g23)) {
            out.has_g23 = true;
            const uint8_t* inv = nullptr;
            std::memcpy(&inv, g23 + 0x10u, sizeof(inv));
            if (valid_aligned_ptr(inv)) {
                int32_t iid = -1;
                std::memcpy(&iid, inv + Scarlett1021Rvas::kInvIdOffset, sizeof(iid));
                out.g23_inv_id = iid;
            }
        }
    }
}

struct VehStorageEcsCall {
    void* (*get_veh_from_handle)(const void*) = nullptr;
    void* (*ecs_g21)(uint32_t) = nullptr;
    void* (*ecs_g22)(uint32_t) = nullptr;
    void* (*ecs_g23)(uint32_t) = nullptr;
    void* (*ecs_g24)(uint32_t) = nullptr;
    void* (*ecs_g33)(uint32_t) = nullptr;
    uint64_t veh_lo = 0u;
    uint64_t veh_hi = 0u;
    EntityEcsStorageInfo veh_info{};
    bool has_g24 = false;
    uint32_t g24_count = 0u;
    bool has_g33 = false;
    uint32_t g33_count = 0u;
    EntityEcsStorageInfo* out_g33_slots = nullptr;
    uint32_t max_g33_slots = 0u;
    uint32_t g33_copied = 0u;
    bool resolved = false;
    bool faulted = false;
};

void seh_inspect_vehicle_storage_ecs(VehStorageEcsCall* c) noexcept
{
#if TRUNK_COMBINER_HAS_SEH
    __try {
#endif
        if (!c->get_veh_from_handle)
            return;
        alignas(16) uint64_t handle16[2] = {c->veh_lo, c->veh_hi};
        const auto* veh = static_cast<const uint8_t*>(c->get_veh_from_handle(handle16));
        if (!valid_aligned_ptr(veh))
            return;

        c->resolved = true;
        read_entity_ecs_unguarded(veh, c->ecs_g21, c->ecs_g22, c->ecs_g23, c->veh_info);
        const uint32_t ecs_id = c->veh_info.ecs_id;
        if (ecs_id == 0u)
            return;

        if (c->ecs_g24) {
            const auto* g24 = static_cast<const uint8_t*>(c->ecs_g24(ecs_id));
            if (valid_aligned_ptr(g24)) {
                c->has_g24 = true;
                std::memcpy(&c->g24_count, g24 + 0x14u, sizeof(c->g24_count));
            }
        }

        if (c->ecs_g33) {
            const auto* g33 = static_cast<const uint8_t*>(c->ecs_g33(ecs_id));
            if (valid_aligned_ptr(g33)) {
                c->has_g33 = true;
                std::memcpy(&c->g33_count, g33 + 0xC4u, sizeof(c->g33_count));
                const void* const* slot_arr = nullptr;
                std::memcpy(&slot_arr, g33 + 0xC8u, sizeof(slot_arr));
                if (c->g33_count > 0u && c->g33_count <= 64u && valid_aligned_ptr(slot_arr) &&
                    c->out_g33_slots && c->max_g33_slots > 0u) {
                    const uint32_t lim =
                        (c->g33_count < c->max_g33_slots) ? c->g33_count : c->max_g33_slots;
                    for (uint32_t i = 0u; i < lim; ++i) {
                        const uint8_t* slot_ptr = nullptr;
                        std::memcpy(&slot_ptr, slot_arr + i, sizeof(slot_ptr));
                        if (!valid_aligned_ptr(slot_ptr))
                            continue;
                        const uint8_t* ent = nullptr;
                        std::memcpy(&ent, slot_ptr + 0xF8u, sizeof(ent));
                        if (!valid_aligned_ptr(ent))
                            continue;
                        EntityEcsStorageInfo sinfo{};
                        read_entity_ecs_unguarded(ent, c->ecs_g21, c->ecs_g22, c->ecs_g23, sinfo);
                        c->out_g33_slots[c->g33_copied++] = sinfo;
                    }
                }
            }
        }
#if TRUNK_COMBINER_HAS_SEH
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        c->faulted = true;
    }
#endif
}

struct DirectQtyCall {
    void* const* inv_mgr = nullptr;
    void* (*inv_by_id)(void*, uint32_t) = nullptr;
    uint32_t (*inv_ready)(uint32_t, uint64_t) = nullptr;
    void* (*guid_find)(void*, const void*) = nullptr;
    void (*set_qty)(void*, int64_t) = nullptr;
    int32_t inv_id = -1;
    uint8_t guid[16]{};
    int64_t new_qty = 0;
    bool ok = false;
    bool faulted = false;
};

void seh_set_qty_direct(DirectQtyCall* c) noexcept
{
#if TRUNK_COMBINER_HAS_SEH
    __try {
#endif
        if (!c->inv_mgr || !c->inv_by_id || !c->guid_find || !c->set_qty)
            return;
        void* const mgr = *c->inv_mgr;
        if (!valid_ptr(mgr))
            return;
        void* const inv = c->inv_by_id(mgr, static_cast<uint32_t>(c->inv_id));
        if (!valid_ptr(inv))
            return;
        uint32_t id_field = 0u;
        uint64_t storage = 0u;
        std::memcpy(&id_field, static_cast<const uint8_t*>(inv) + Scarlett1021Rvas::kInvIdOffset,
                    sizeof(id_field));
        std::memcpy(&storage, static_cast<const uint8_t*>(inv) + Scarlett1021Rvas::kInvStorageOffset,
                    sizeof(storage));
        if (storage < kMinValidPtr)
            return;
        if (c->inv_ready && c->inv_ready(id_field, storage) == 0u)
            return;

        alignas(16) uint8_t aligned_guid[16]{};
        std::memcpy(aligned_guid, c->guid, sizeof(aligned_guid));
        void* const item = c->guid_find(reinterpret_cast<void*>(static_cast<uintptr_t>(storage)),
                                        aligned_guid);
        if (!valid_ptr(item))
            return;
        c->set_qty(item, c->new_qty);
        int64_t verify = -1;
        std::memcpy(&verify, static_cast<const uint8_t*>(item) + Scarlett1021Rvas::kItemQtyOffset,
                    sizeof(verify));
        c->ok = (verify == c->new_qty);
#if TRUNK_COMBINER_HAS_SEH
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        c->ok = false;
        c->faulted = true;
    }
#endif
}

struct AddTxCall {
    void* const* inv_mgr = nullptr;
    void* (*inv_by_id)(void*, uint32_t) = nullptr;
    uint32_t (*inv_ready)(uint32_t, uint64_t) = nullptr;
    const uint32_t* no_tx_id = nullptr;
    const uint8_t* no_item_id = nullptr;
    uint64_t (*new_tx)(uint64_t, uint32_t, uint8_t, uint32_t) = nullptr;
    void (*make_change)(void*, uint32_t, int64_t, const uint8_t*, uint32_t, uint8_t, uint32_t,
                        const uint8_t*, uint64_t, uint8_t) = nullptr;
    void (*add_change)(uint64_t, void*, uint8_t) = nullptr;
    void (*free_change)(void*) = nullptr;
    void (*commit_tx)(uint64_t, uint32_t*, uint64_t*) = nullptr;
    int32_t dst_inv_id = -1;
    uint32_t item_hash = 0u;
    int64_t amount = 0;
    uint8_t parent_guid[16]{};
    uint32_t slot_hash = 0u;
    bool ok = false;
    bool faulted = false;
};

void seh_submit_add_tx(AddTxCall* c) noexcept
{
#if TRUNK_COMBINER_HAS_SEH
    __try {
#endif
        void* const mgr = c->inv_mgr ? *c->inv_mgr : nullptr;
        if (!valid_ptr(mgr))
            return;
        void* const inv = c->inv_by_id(mgr, static_cast<uint32_t>(c->dst_inv_id));
        if (!valid_ptr(inv))
            return;

        uint32_t id_field = 0u;
        uint64_t storage = 0u;
        uint64_t query = 0u;
        std::memcpy(&id_field, static_cast<const uint8_t*>(inv) + Scarlett1021Rvas::kInvIdOffset,
                    sizeof(id_field));
        std::memcpy(&storage, static_cast<const uint8_t*>(inv) + Scarlett1021Rvas::kInvStorageOffset,
                    sizeof(storage));
        std::memcpy(&query, static_cast<const uint8_t*>(inv) + Scarlett1021Rvas::kInvQueryOffset,
                    sizeof(query));
        if (query < kMinValidPtr || (c->inv_ready && c->inv_ready(id_field, storage) == 0u))
            return;

        const uint32_t none_tx = *c->no_tx_id;
        uint32_t tx_id = none_tx;
        uint64_t tx = c->new_tx(query, Scarlett1021Rvas::kDefaultAddReason, 0u, 0u);
        if (tx < kMinValidPtr)
            return;

        alignas(16) uint8_t change[0x200]{};
        alignas(16) uint8_t inst_id[16]{};
        alignas(16) uint8_t parent[16]{};
        std::memcpy(inst_id, c->no_item_id, sizeof(inst_id));
        std::memcpy(parent, c->parent_guid, sizeof(parent));
        const uint32_t slot = (c->slot_hash != 0u) ? c->slot_hash : Scarlett1021Rvas::kSlotIdNone;

        c->make_change(change, c->item_hash, c->amount, parent, slot, 0u,
                       Scarlett1021Rvas::kDefaultAddReason, inst_id, 0u, 1u);
        c->add_change(tx, change, 0u);
        c->free_change(change);

        uint32_t change_count = 0u;
        std::memcpy(&change_count,
                    reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(tx)) +
                        Scarlett1021Rvas::kTxChangeCountOff,
                    sizeof(change_count));
        if (change_count != 0u) {
            c->commit_tx(query, &tx_id, &tx);
            c->ok = (tx_id != none_tx);
        } else {
            discard_tx_raw(tx);
        }
#if TRUNK_COMBINER_HAS_SEH
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        c->ok = false;
        c->faulted = true;
    }
#endif
}

struct RemoveTxCall {
    void* const* inv_mgr = nullptr;
    void* (*inv_by_id)(void*, uint32_t) = nullptr;
    uint32_t (*inv_ready)(uint32_t, uint64_t) = nullptr;
    const uint32_t* no_tx_id = nullptr;
    uint64_t (*new_tx)(uint64_t, uint32_t, uint8_t, uint32_t) = nullptr;
    uint8_t (*add_removal)(uint64_t, void*, uint8_t) = nullptr;
    void (*commit_tx)(uint64_t, uint32_t*, uint64_t*) = nullptr;
    int32_t src_inv_id = -1;
    uint32_t item_hash = 0u;
    uint8_t item_guid[16]{};
    int64_t amount = 0;
    bool ok = false;
    bool faulted = false;
};

void seh_submit_remove_tx(RemoveTxCall* c) noexcept
{
#if TRUNK_COMBINER_HAS_SEH
    __try {
#endif
        void* const mgr = c->inv_mgr ? *c->inv_mgr : nullptr;
        if (!valid_ptr(mgr))
            return;
        void* const inv = c->inv_by_id(mgr, static_cast<uint32_t>(c->src_inv_id));
        if (!valid_ptr(inv))
            return;

        uint32_t id_field = 0u;
        uint64_t storage = 0u;
        uint64_t query = 0u;
        std::memcpy(&id_field, static_cast<const uint8_t*>(inv) + Scarlett1021Rvas::kInvIdOffset,
                    sizeof(id_field));
        std::memcpy(&storage, static_cast<const uint8_t*>(inv) + Scarlett1021Rvas::kInvStorageOffset,
                    sizeof(storage));
        std::memcpy(&query, static_cast<const uint8_t*>(inv) + Scarlett1021Rvas::kInvQueryOffset,
                    sizeof(query));
        if (query < kMinValidPtr || (c->inv_ready && c->inv_ready(id_field, storage) == 0u))
            return;

        const uint32_t none_tx = *c->no_tx_id;
        uint32_t tx_id = none_tx;
        uint64_t tx = c->new_tx(query, Scarlett1021Rvas::kDefaultRemoveReason, 0u, 0u);
        if (tx < kMinValidPtr)
            return;

        InvRemovalRecord rem{};
        rem.reason = Scarlett1021Rvas::kDefaultRemoveReason;
        rem.item = c->item_hash;
        rem.amount = c->amount;
        std::memcpy(rem.instance, c->item_guid, sizeof(rem.instance));

        if (c->add_removal(tx, &rem, 0u) != 0u) {
            c->commit_tx(query, &tx_id, &tx);
            c->ok = (tx_id != none_tx);
        } else {
            discard_tx_raw(tx);
        }
#if TRUNK_COMBINER_HAS_SEH
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        c->ok = false;
        c->faulted = true;
    }
#endif
}

struct SameInvTransferTxCall {
    void* const* inv_mgr = nullptr;
    void* (*inv_by_id)(void*, uint32_t) = nullptr;
    uint32_t (*inv_ready)(uint32_t, uint64_t) = nullptr;
    const uint32_t* no_tx_id = nullptr;
    const uint8_t* no_item_id = nullptr;
    uint64_t (*new_tx)(uint64_t, uint32_t, uint8_t, uint32_t) = nullptr;
    void (*make_change)(void*, uint32_t, int64_t, const uint8_t*, uint32_t, uint8_t, uint32_t,
                        const uint8_t*, uint64_t, uint8_t) = nullptr;
    void (*add_change)(uint64_t, void*, uint8_t) = nullptr;
    void (*free_change)(void*) = nullptr;
    uint8_t (*add_removal)(uint64_t, void*, uint8_t) = nullptr;
    void (*commit_tx)(uint64_t, uint32_t*, uint64_t*) = nullptr;
    int32_t inv_id = -1;
    uint32_t item_hash = 0u;
    uint8_t src_guid[16]{};
    uint8_t dst_parent_guid[16]{};
    uint32_t slot_hash = 0u;
    int64_t amount = 0;
    bool ok = false;
    bool faulted = false;
};

void seh_submit_transfer_same_inv_tx(SameInvTransferTxCall* c) noexcept
{
#if TRUNK_COMBINER_HAS_SEH
    __try {
#endif
        void* const mgr = c->inv_mgr ? *c->inv_mgr : nullptr;
        if (!valid_ptr(mgr))
            return;
        void* const inv = c->inv_by_id(mgr, static_cast<uint32_t>(c->inv_id));
        if (!valid_ptr(inv))
            return;

        uint32_t id_field = 0u;
        uint64_t storage = 0u;
        uint64_t query = 0u;
        std::memcpy(&id_field, static_cast<const uint8_t*>(inv) + Scarlett1021Rvas::kInvIdOffset,
                    sizeof(id_field));
        std::memcpy(&storage, static_cast<const uint8_t*>(inv) + Scarlett1021Rvas::kInvStorageOffset,
                    sizeof(storage));
        std::memcpy(&query, static_cast<const uint8_t*>(inv) + Scarlett1021Rvas::kInvQueryOffset,
                    sizeof(query));
        if (query < kMinValidPtr || (c->inv_ready && c->inv_ready(id_field, storage) == 0u))
            return;

        const uint32_t none_tx = *c->no_tx_id;
        uint32_t tx_id = none_tx;
        uint64_t tx = c->new_tx(query, Scarlett1021Rvas::kDefaultAddReason, 0u, 0u);
        if (tx < kMinValidPtr)
            return;

        alignas(16) uint8_t change[0x200]{};
        alignas(16) uint8_t inst_id[16]{};
        alignas(16) uint8_t parent[16]{};
        std::memcpy(inst_id, c->no_item_id, sizeof(inst_id));
        std::memcpy(parent, c->dst_parent_guid, sizeof(parent));
        const uint32_t slot = (c->slot_hash != 0u) ? c->slot_hash : Scarlett1021Rvas::kSlotIdNone;

        c->make_change(change, c->item_hash, c->amount, parent, slot, 0u,
                       Scarlett1021Rvas::kDefaultAddReason, inst_id, 0u, 1u);
        c->add_change(tx, change, 0u);
        c->free_change(change);

        uint32_t change_count = 0u;
        std::memcpy(&change_count,
                    reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(tx)) +
                        Scarlett1021Rvas::kTxChangeCountOff,
                    sizeof(change_count));
        if (change_count == 0u) {
            discard_tx_raw(tx);
            return;
        }

        InvRemovalRecord rem{};
        rem.reason = Scarlett1021Rvas::kDefaultRemoveReason;
        rem.item = c->item_hash;
        rem.amount = c->amount;
        std::memcpy(rem.instance, c->src_guid, sizeof(rem.instance));

        if (c->add_removal(tx, &rem, 0u) != 0u) {
            c->commit_tx(query, &tx_id, &tx);
            c->ok = (tx_id != none_tx);
        } else {
            discard_tx_raw(tx);
        }
#if TRUNK_COMBINER_HAS_SEH
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        c->ok = false;
        c->faulted = true;
    }
#endif
}

} // namespace

Guid16 InvItemRecord128::guid() const noexcept
{
    Guid16 script_guid{};
    std::memcpy(script_guid.bytes.data(), raw.data() + 0x00u, 16u);
    return swap_script_guid_halves(script_guid);
}

uint32_t InvItemRecord128::item_hash() const noexcept
{
    uint32_t v = 0u;
    std::memcpy(&v, raw.data() + 0x10u, sizeof(v));
    return v;
}

Guid16 InvItemRecord128::parent_guid() const noexcept
{
    Guid16 script_guid{};
    std::memcpy(script_guid.bytes.data(), raw.data() + 0x14u, 16u);
    return swap_script_guid_halves(script_guid);
}

uint32_t InvItemRecord128::slot_hash() const noexcept
{
    uint32_t v = 0u;
    std::memcpy(&v, raw.data() + 0x24u, sizeof(v));
    return v;
}

uint8_t InvItemRecord128::flags() const noexcept
{
    return raw[0x28u];
}

int64_t InvItemRecord128::quantity() const noexcept
{
    int64_t v = 0;
    std::memcpy(&v, raw.data() + 0x30u, sizeof(v));
    return v;
}

uint32_t InvItemRecord128::child_count() const noexcept
{
    uint32_t v = 0u;
    std::memcpy(&v, raw.data() + 0x38u, sizeof(v));
    return v;
}

void ScarlettInventoryEngine::reset() noexcept
{
    verified_ = false;
    has_tree_reader_ = false;
    has_ecs_inspector_ = false;
    has_tx_pipeline_ = false;
    has_direct_qty_ = false;
    tree_faulted_ = false;
    ecs_faulted_ = false;
    tx_faulted_ = false;
    qty_faulted_ = false;
    db1_faulted_.store(false, std::memory_order_relaxed);
    image_base_ = 0u;
    image_size_ = 0u;
    inventory_manager_ = nullptr;
    inventory_by_id_ = nullptr;
    inventory_ready_ = nullptr;
    guid_find_ = nullptr;
    item_set_qty_ = nullptr;
    get_veh_from_handle_ = nullptr;
    ecs_g21_ = nullptr;
    ecs_g22_ = nullptr;
    ecs_g23_ = nullptr;
    ecs_g24_ = nullptr;
    ecs_g33_ = nullptr;
    no_tx_id_ = nullptr;
    no_item_id_ = nullptr;
    new_tx_ = nullptr;
    make_change_ = nullptr;
    add_change_ = nullptr;
    free_change_ = nullptr;
    add_removal_ = nullptr;
    commit_tx_ = nullptr;
}

bool ScarlettInventoryEngine::resolve(uintptr_t image_base, uint64_t image_size,
                                      std::string* out_status) noexcept
{
    reset();
    if (image_base < kMinValidPtr || image_size < 0x06000000u) {
        if (out_status)
            *out_status = "No matched 1.0.2.1 game image (running native-only/offline)";
        return false;
    }

    ResolveProbe probe{image_base, image_size};
    seh_probe_1021(&probe);
    if (probe.faulted) {
        tree_faulted_ = true;
        if (out_status)
            *out_status = "Image prologue probe faulted; falling back to script natives only";
        return false;
    }

    if (!probe.inv_by_id_ok) {
        if (out_status)
            *out_status = "CInventoryManager prologues differ from GTA VI 1.0.2.1; native-only fallback";
        return false;
    }

    image_base_ = image_base;
    image_size_ = image_size;
    inventory_manager_ = reinterpret_cast<void* const*>(image_base + Scarlett1021Rvas::kInventoryManager);
    inventory_by_id_ = reinterpret_cast<void* (*)(void*, uint32_t)>(image_base + Scarlett1021Rvas::kInventoryById);
    has_tree_reader_ = true;
    if (probe.inv_ready_ok) {
        inventory_ready_ =
            reinterpret_cast<uint32_t (*)(uint32_t, uint64_t)>(image_base + Scarlett1021Rvas::kInventoryReady);
    }

    if (probe.guid_find_ok)
        guid_find_ = reinterpret_cast<void* (*)(void*, const void*)>(image_base + Scarlett1021Rvas::kGuidFind);
    if (probe.guid_find_ok && probe.set_qty_ok) {
        item_set_qty_ = reinterpret_cast<void (*)(void*, int64_t)>(image_base + Scarlett1021Rvas::kItemSetQuantity);
        has_direct_qty_ = true;
    }

    if (probe.ecs_ok) {
        get_veh_from_handle_ =
            reinterpret_cast<void* (*)(const void*)>(image_base + Scarlett1021Rvas::kGetVehicleFromHandle);
        ecs_g21_ = reinterpret_cast<void* (*)(uint32_t)>(image_base + Scarlett1021Rvas::kGlobalEcsG21);
        ecs_g22_ = reinterpret_cast<void* (*)(uint32_t)>(image_base + Scarlett1021Rvas::kGlobalEcsG22);
        ecs_g23_ = reinterpret_cast<void* (*)(uint32_t)>(image_base + Scarlett1021Rvas::kGlobalEcsG23);
        ecs_g24_ = reinterpret_cast<void* (*)(uint32_t)>(image_base + Scarlett1021Rvas::kGlobalEcsG24);
        ecs_g33_ = reinterpret_cast<void* (*)(uint32_t)>(image_base + Scarlett1021Rvas::kGlobalEcsG33);
        has_ecs_inspector_ = true;
    }

    if (probe.tx_ok) {
        no_tx_id_ = reinterpret_cast<const uint32_t*>(image_base + Scarlett1021Rvas::kNoTransactionId);
        no_item_id_ = reinterpret_cast<const uint8_t*>(image_base + Scarlett1021Rvas::kNoItemId);
        new_tx_ = reinterpret_cast<uint64_t (*)(uint64_t, uint32_t, uint8_t, uint32_t)>(
            image_base + Scarlett1021Rvas::kNewTransaction);
        make_change_ = reinterpret_cast<void (*)(void*, uint32_t, int64_t, const uint8_t*, uint32_t,
                                                 uint8_t, uint32_t, const uint8_t*, uint64_t, uint8_t)>(
            image_base + Scarlett1021Rvas::kMakeChange);
        add_change_ = reinterpret_cast<void (*)(uint64_t, void*, uint8_t)>(
            image_base + Scarlett1021Rvas::kAddChange);
        free_change_ = reinterpret_cast<void (*)(void*)>(image_base + Scarlett1021Rvas::kFreeChange);
        add_removal_ = reinterpret_cast<uint8_t (*)(uint64_t, void*, uint8_t)>(
            image_base + Scarlett1021Rvas::kAddRemoval);
        commit_tx_ = reinterpret_cast<void (*)(uint64_t, uint32_t*, uint64_t*)>(
            image_base + Scarlett1021Rvas::kCommitTransaction);
        has_tx_pipeline_ = true;
    }

    verified_ = (has_tree_reader_ || has_direct_qty_ || has_tx_pipeline_);
    if (out_status) {
        if (has_tx_pipeline_ && has_direct_qty_ && has_ecs_inspector_)
            *out_status = "GTA VI 1.0.2.1 CInventory tree + ECS + TX + direct quantity engine verified";
        else if (has_tx_pipeline_ && has_direct_qty_)
            *out_status = "GTA VI 1.0.2.1 CInventory tree + TX + direct quantity engine verified";
        else if (has_direct_qty_)
            *out_status = "GTA VI 1.0.2.1 direct CInventoryItem engine verified";
        else if (has_tx_pipeline_)
            *out_status = "GTA VI 1.0.2.1 CInventory TX engine verified";
        else if (has_tree_reader_)
            *out_status = "GTA VI 1.0.2.1 CInventory tree reader verified";
        else
            *out_status = "Partial 1.0.2.1 match; native-only fallback";
    }
    return verified_;
}

std::string ScarlettInventoryEngine::fault_summary() const
{
    std::string out;
    auto append = [&](const char* label) {
        if (!out.empty())
            out += ", ";
        out += label;
    };
    if (tree_faulted_) append("tree");
    if (ecs_faulted_) append("ecs");
    if (tx_faulted_) append("tx");
    if (qty_faulted_) append("qty");
    if (db1_faulted_.load(std::memory_order_relaxed)) append("db1");
    return out;
}

bool ScarlettInventoryEngine::read_inventory_tree(int32_t inv_id,
                                                  std::vector<RawInventoryNode>& out_nodes,
                                                  uint32_t max_nodes,
                                                  uint32_t max_depth,
                                                  bool skip_wardrobe_and_weapons) noexcept
{
    out_nodes.clear();
    if (!has_tree_reader() || inv_id == -1 || inv_id == 0 || max_nodes == 0u)
        return false;

    const uint32_t capped_nodes = (max_nodes > 512u) ? 512u : max_nodes;
    const uint32_t capped_depth = (max_depth > 8u) ? 8u : max_depth;
    std::array<RawInventoryNode, 512> staging{};
    std::array<uintptr_t, 512> visited{};

    TreeReadCall call{};
    call.inv_mgr = inventory_manager_;
    call.inv_by_id = inventory_by_id_;
    call.inv_ready = inventory_ready_;
    call.guid_find = guid_find_;
    call.inv_id = inv_id;
    call.by_guid = false;
    call.skip_wardrobe_and_weapons = skip_wardrobe_and_weapons;
    call.out_nodes = staging.data();
    call.visited_addrs = visited.data();
    call.max_nodes = capped_nodes;
    call.max_depth = capped_depth;

    seh_read_inventory_tree(&call);
    if (call.faulted) {
        tree_faulted_ = true;
        return false;
    }
    if (!call.ok)
        return false;

    try {
        out_nodes.assign(staging.begin(), staging.begin() + call.count);
    } catch (...) {
        out_nodes.clear();
        return false;
    }
    return true;
}

bool ScarlettInventoryEngine::read_inventory_subtree_by_guid(int32_t inv_id,
                                                             const Guid16& root_guid,
                                                             std::vector<RawInventoryNode>& out_nodes,
                                                             uint32_t max_nodes,
                                                             uint32_t max_depth) noexcept
{
    out_nodes.clear();
    if (!has_tree_reader() || !guid_find_ || inv_id == -1 || inv_id == 0 ||
        root_guid.is_zero() || max_nodes == 0u) {
        return false;
    }

    const uint32_t capped_nodes = (max_nodes > 512u) ? 512u : max_nodes;
    const uint32_t capped_depth = (max_depth > 8u) ? 8u : max_depth;
    std::array<RawInventoryNode, 512> staging{};
    std::array<uintptr_t, 512> visited{};

    TreeReadCall call{};
    call.inv_mgr = inventory_manager_;
    call.inv_by_id = inventory_by_id_;
    call.inv_ready = inventory_ready_;
    call.guid_find = guid_find_;
    call.inv_id = inv_id;
    std::memcpy(call.target_guid, root_guid.bytes.data(), 16u);
    call.by_guid = true;
    call.skip_wardrobe_and_weapons = false;
    call.out_nodes = staging.data();
    call.visited_addrs = visited.data();
    call.max_nodes = capped_nodes;
    call.max_depth = capped_depth;

    seh_read_inventory_tree(&call);
    if (call.faulted) {
        tree_faulted_ = true;
        return false;
    }
    if (!call.ok)
        return false;

    try {
        out_nodes.assign(staging.begin(), staging.begin() + call.count);
    } catch (...) {
        out_nodes.clear();
        return false;
    }
    return true;
}

bool ScarlettInventoryEngine::inspect_vehicle_storage_ecs(vise::NativeHandle veh,
                                                          VehicleStorageEcsInfo& out_info) noexcept
{
    out_info = {};
    if (!has_ecs_inspector() || !veh.valid())
        return false;

    std::array<EntityEcsStorageInfo, 24> slot_staging{};
    VehStorageEcsCall call{};
    call.get_veh_from_handle = get_veh_from_handle_;
    call.ecs_g21 = ecs_g21_;
    call.ecs_g22 = ecs_g22_;
    call.ecs_g23 = ecs_g23_;
    call.ecs_g24 = ecs_g24_;
    call.ecs_g33 = ecs_g33_;
    call.veh_lo = veh.lo;
    call.veh_hi = veh.hi;
    call.out_g33_slots = slot_staging.data();
    call.max_g33_slots = static_cast<uint32_t>(slot_staging.size());

    seh_inspect_vehicle_storage_ecs(&call);
    if (call.faulted) {
        ecs_faulted_ = true;
        return false;
    }
    if (!call.resolved)
        return false;

    out_info.resolved = true;
    out_info.vehicle = call.veh_info;
    out_info.has_g24_attached = call.has_g24;
    out_info.g24_attached_count = call.g24_count;
    out_info.has_g33_storage = call.has_g33;
    out_info.g33_slot_count = call.g33_count;
    try {
        out_info.g33_slots.assign(slot_staging.begin(), slot_staging.begin() + call.g33_copied);
    } catch (...) {
        out_info.g33_slots.clear();
    }
    return true;
}

void ScarlettInventoryEngine::find_active_object_inventory_ids(std::vector<int32_t>& out_ids,
                                                               uint32_t max_probe,
                                                               uint32_t max_results) noexcept
{
    out_ids.clear();
    if (!has_tree_reader() || max_probe == 0u || max_results == 0u)
        return;

    const uint32_t capped_res = (max_results > 128u) ? 128u : max_results;
    std::array<int32_t, 128> staging{};

    ObjectInvScanCall call{};
    call.inv_mgr = inventory_manager_;
    call.inv_by_id = inventory_by_id_;
    call.out_ids = staging.data();
    call.max_probe = (max_probe > 4096u) ? 4096u : max_probe;
    call.max_results = capped_res;

    seh_find_active_object_invs(&call);
    if (call.faulted) {
        tree_faulted_ = true;
        return;
    }
    try {
        out_ids.assign(staging.begin(), staging.begin() + call.count);
    } catch (...) {
        out_ids.clear();
    }
}

bool ScarlettInventoryEngine::read_ysc_entity_array(uint64_t array_ptr,
                                                    std::vector<vise::NativeHandle>& out_handles,
                                                    uint32_t* out_count,
                                                    uint32_t* out_cap,
                                                    uint32_t* out_elem_size,
                                                    uint32_t max_handles) noexcept
{
    out_handles.clear();
    if (out_count)
        *out_count = 0u;
    if (out_cap)
        *out_cap = 0u;
    if (out_elem_size)
        *out_elem_size = 0u;
    if (array_ptr < kMinValidPtr || array_ptr >= kMaxUserPtr || (array_ptr & 0x7u) != 0u ||
        max_handles == 0u) {
        return false;
    }

    const uint32_t capped = (max_handles > 128u) ? 128u : max_handles;
    std::array<vise::NativeHandle, 128> staging{};

    YscArrayReadCall call{};
    call.arr_ptr = array_ptr;
    call.out_handles = staging.data();
    call.max_handles = capped;

    seh_read_ysc_entity_array(&call);
    if (out_count)
        *out_count = call.header_count;
    if (out_cap)
        *out_cap = call.header_cap;
    if (out_elem_size)
        *out_elem_size = call.header_elem_size;
    if (!call.ok || call.faulted)
        return false;

    try {
        out_handles.assign(staging.begin(), staging.begin() + call.copied);
    } catch (...) {
        out_handles.clear();
        return false;
    }
    return true;
}

bool ScarlettInventoryEngine::submit_transfer_same_inv_tx(int32_t inv_id,
                                                          uint32_t item_hash,
                                                          const Guid16& src_item_guid,
                                                          const Guid16& dst_parent_guid,
                                                          uint32_t slot_hash,
                                                          int64_t amount) noexcept
{
    if (!has_tx_pipeline() || inv_id == -1 || inv_id == 0 ||
        item_hash == 0u || amount <= 0 ||
        src_item_guid.is_zero() || dst_parent_guid.is_zero()) {
        return false;
    }

    SameInvTransferTxCall call{};
    call.inv_mgr = inventory_manager_;
    call.inv_by_id = inventory_by_id_;
    call.inv_ready = inventory_ready_;
    call.no_tx_id = no_tx_id_;
    call.no_item_id = no_item_id_;
    call.new_tx = new_tx_;
    call.make_change = make_change_;
    call.add_change = add_change_;
    call.free_change = free_change_;
    call.add_removal = add_removal_;
    call.commit_tx = commit_tx_;
    call.inv_id = inv_id;
    call.item_hash = item_hash;
    call.slot_hash = slot_hash;
    call.amount = amount;
    std::memcpy(call.src_guid, src_item_guid.bytes.data(), 16u);
    std::memcpy(call.dst_parent_guid, dst_parent_guid.bytes.data(), 16u);

    seh_submit_transfer_same_inv_tx(&call);
    if (call.faulted)
        tx_faulted_ = true;
    return call.ok;
}

bool ScarlettInventoryEngine::submit_add_item_tx(int32_t dst_inv_id,
                                                 uint32_t item_hash,
                                                 int64_t amount,
                                                 const Guid16& dst_parent_guid,
                                                 uint32_t slot_hash) noexcept
{
    if (!has_tx_pipeline() || dst_inv_id == -1 || dst_inv_id == 0 ||
        item_hash == 0u || amount <= 0 || dst_parent_guid.is_zero()) {
        return false;
    }

    AddTxCall call{};
    call.inv_mgr = inventory_manager_;
    call.inv_by_id = inventory_by_id_;
    call.inv_ready = inventory_ready_;
    call.no_tx_id = no_tx_id_;
    call.no_item_id = no_item_id_;
    call.new_tx = new_tx_;
    call.make_change = make_change_;
    call.add_change = add_change_;
    call.free_change = free_change_;
    call.commit_tx = commit_tx_;
    call.dst_inv_id = dst_inv_id;
    call.item_hash = item_hash;
    call.amount = amount;
    call.slot_hash = slot_hash;
    std::memcpy(call.parent_guid, dst_parent_guid.bytes.data(), 16u);

    seh_submit_add_tx(&call);
    if (call.faulted)
        tx_faulted_ = true;
    return call.ok;
}

bool ScarlettInventoryEngine::submit_remove_item_tx(int32_t src_inv_id,
                                                    uint32_t item_hash,
                                                    const Guid16& src_item_guid,
                                                    int64_t amount) noexcept
{
    if (!has_tx_pipeline() || src_inv_id == -1 || src_inv_id == 0 ||
        item_hash == 0u || amount <= 0 || src_item_guid.is_zero()) {
        return false;
    }

    RemoveTxCall call{};
    call.inv_mgr = inventory_manager_;
    call.inv_by_id = inventory_by_id_;
    call.inv_ready = inventory_ready_;
    call.no_tx_id = no_tx_id_;
    call.new_tx = new_tx_;
    call.add_removal = add_removal_;
    call.commit_tx = commit_tx_;
    call.src_inv_id = src_inv_id;
    call.item_hash = item_hash;
    call.amount = amount;
    std::memcpy(call.item_guid, src_item_guid.bytes.data(), 16u);

    seh_submit_remove_tx(&call);
    if (call.faulted)
        tx_faulted_ = true;
    return call.ok;
}

bool ScarlettInventoryEngine::set_stack_quantity_direct(int32_t inv_id,
                                                        const Guid16& item_guid,
                                                        int64_t new_quantity) noexcept
{
    if (!has_direct_qty() || inv_id == -1 || inv_id == 0 ||
        item_guid.is_zero() || new_quantity < 0) {
        return false;
    }

    DirectQtyCall call{};
    call.inv_mgr = inventory_manager_;
    call.inv_by_id = inventory_by_id_;
    call.inv_ready = inventory_ready_;
    call.guid_find = guid_find_;
    call.set_qty = item_set_qty_;
    call.inv_id = inv_id;
    call.new_qty = new_quantity;
    std::memcpy(call.guid, item_guid.bytes.data(), 16u);

    seh_set_qty_direct(&call);
    if (call.faulted)
        qty_faulted_ = true;
    return call.ok;
}

int64_t ScarlettInventoryEngine::lookup_item_stash_weight(uint32_t item_hash,
                                                          uint32_t* out_size_tag) const noexcept
{
    if (out_size_tag)
        *out_size_tag = 0u;
    if (!verified_ || db1_faulted_.load(std::memory_order_relaxed) || item_hash == 0u ||
        image_base_ < kMinValidPtr ||
        !in_image(Scarlett1021Rvas::kItemDb1RootPtr, sizeof(uintptr_t), image_size_)) {
        return 0;
    }

    ItemWeightLookupCall call{};
    call.db1_root_ptr_addr = image_base_ + Scarlett1021Rvas::kItemDb1RootPtr;
    call.item_hash = item_hash;
    seh_lookup_item_stash_weight(&call);
    if (call.faulted) {
        db1_faulted_.store(true, std::memory_order_relaxed);
        return 0;
    }
    if (out_size_tag)
        *out_size_tag = call.size_tag_hash;
    return call.weight;
}

namespace inv_natives {

bool can_vehicle_have_inventory(vise::Host host, vise::NativeHandle veh) noexcept
{
    if (!host || !veh.valid())
        return false;
    vise::NativeCall call{};
    call.push_handle(veh);
    return host.invoke_native(vise::natives::INVENTORY::_INVENTORY_CAN_VEHICLE_HAVE_INVENTORY, call) == VISE_OK &&
           call.return_bool();
}

int32_t get_inventory_id_from_vehicle(vise::Host host, vise::NativeHandle veh) noexcept
{
    if (!host || !veh.valid())
        return -1;
    vise::NativeCall call{};
    call.push_handle(veh);
    if (host.invoke_native(vise::natives::INVENTORY::_INVENTORY_GET_INVENTORY_ID_FROM_VEHICLE, call) != VISE_OK)
        return -1;
    return call.return_i32();
}

int32_t get_inventory_id_from_ped(vise::Host host, vise::NativeHandle ped) noexcept
{
    if (!host || !ped.valid())
        return -1;
    vise::NativeCall call{};
    call.push_handle(ped);
    if (host.invoke_native(vise::natives::INVENTORY::_INVENTORY_GET_INVENTORY_ID_FROM_PED, call) != VISE_OK)
        return -1;
    return call.return_i32();
}

bool can_object_have_inventory(vise::Host host, vise::NativeHandle obj) noexcept
{
    if (!host || !obj.valid())
        return false;
    vise::NativeCall call{};
    call.push_handle(obj);
    return host.invoke_native(vise::natives::INVENTORY::_INVENTORY_CAN_OBJECT_HAVE_INVENTORY, call) == VISE_OK &&
           call.return_bool();
}

int32_t get_inventory_id_from_object(vise::Host host, vise::NativeHandle obj) noexcept
{
    if (!host || !obj.valid())
        return -1;
    vise::NativeCall call{};
    call.push_handle(obj);
    if (host.invoke_native(vise::natives::INVENTORY::_INVENTORY_GET_INVENTORY_ID_FROM_OBJECT, call) != VISE_OK)
        return -1;
    return call.return_i32();
}

vise::NativeHandle get_entity_from_inventory_id(vise::Host host, int32_t inv_id) noexcept
{
    if (!host || inv_id == -1 || inv_id == 0)
        return {};
    // Verified 1.0.2.1 ABI: i32->h (combat-weapons-law-1.0.2.1.md)
    vise::NativeCall call{};
    call.push_i32(inv_id);
    if (host.invoke_native(vise::natives::INVENTORY::_WORLD_GET_ENTITY_FROM_INVENTORY_ID, call) != VISE_OK)
        return {};
    return call.return_handle();
}

bool is_inventory_valid(vise::Host host, int32_t inv_id) noexcept
{
    if (!host || inv_id == -1 || inv_id == 0)
        return false;
    vise::NativeCall call{};
    call.push_i32(inv_id);
    return host.invoke_native(vise::natives::INVENTORY::_INVENTORY_GET_INVENTORY_IS_VALID, call) == VISE_OK &&
           call.return_bool();
}

bool find_root_guid_at_slot(vise::Host host, int32_t inv_id, int32_t root_slot,
                            Guid16& out_guid) noexcept
{
    out_guid = {};
    if (!host || inv_id == -1 || inv_id == 0 || root_slot < 0 || root_slot > 12)
        return false;
    alignas(16) std::array<uint8_t, 32> buf{};
    vise::NativeCall call{};
    call.push_i32(inv_id);
    call.push_i32(root_slot);
    call.push_u64(reinterpret_cast<uint64_t>(buf.data()));
    if (host.invoke_native(vise::natives::INVENTORY::_INVENTORY_FIND_GUID_AT_SLOT, call) != VISE_OK ||
        !call.return_bool()) {
        return false;
    }
    Guid16 script_guid{};
    std::memcpy(script_guid.bytes.data(), buf.data(), 16u);
    out_guid = swap_script_guid_halves(script_guid);
    return !out_guid.is_zero();
}

bool get_inventory_item(vise::Host host, int32_t inv_id, const Guid16& guid,
                        InvItemRecord128& out_rec) noexcept
{
    out_rec = {};
    if (!host || inv_id == -1 || inv_id == 0 || guid.is_zero())
        return false;
    const Guid16 script_guid = swap_script_guid_halves(guid);
    alignas(16) std::array<uint8_t, 32> guid_buf{};
    std::memcpy(guid_buf.data(), script_guid.bytes.data(), 16u);
    vise::NativeCall call{};
    call.push_i32(inv_id);
    call.push_u64(reinterpret_cast<uint64_t>(guid_buf.data()));
    call.push_u64(reinterpret_cast<uint64_t>(out_rec.raw.data()));
    call.push_bool(false);
    return host.invoke_native(vise::natives::INVENTORY::INVENTORY_GET_INVENTORY_ITEM, call) == VISE_OK &&
           call.return_bool();
}

bool get_inventory_item_child(vise::Host host, int32_t inv_id,
                              const Guid16& parent_guid, int32_t child_index,
                              InvItemRecord128& out_child) noexcept
{
    out_child = {};
    if (!host || inv_id == -1 || inv_id == 0 || parent_guid.is_zero() || child_index < 0)
        return false;
    const Guid16 script_parent = swap_script_guid_halves(parent_guid);
    alignas(16) std::array<uint8_t, 32> guid_buf{};
    std::memcpy(guid_buf.data(), script_parent.bytes.data(), 16u);
    vise::NativeCall call{};
    call.push_i32(inv_id);
    call.push_u64(reinterpret_cast<uint64_t>(guid_buf.data()));
    call.push_i32(child_index);
    call.push_u64(reinterpret_cast<uint64_t>(out_child.raw.data()));
    return host.invoke_native(vise::natives::INVENTORY::_INVENTORY_GET_INVENTORY_ITEM_CHILD, call) == VISE_OK &&
           call.return_bool();
}

int64_t get_item_quantity_with_guid(vise::Host host, int32_t inv_id,
                                    const Guid16& guid, bool include_disabled) noexcept
{
    if (!host || inv_id == -1 || inv_id == 0 || guid.is_zero())
        return 0;
    const Guid16 script_guid = swap_script_guid_halves(guid);
    alignas(16) std::array<uint8_t, 32> guid_buf{};
    std::memcpy(guid_buf.data(), script_guid.bytes.data(), 16u);
    vise::NativeCall call{};
    call.push_i32(inv_id);
    call.push_u64(reinterpret_cast<uint64_t>(guid_buf.data()));
    call.push_bool(include_disabled);
    if (host.invoke_native(vise::natives::INVENTORY::_INVENTORY_GET_ITEM_QUANTITY_WITH_GUID, call) != VISE_OK)
        return 0;
    return call.return_i64();
}

bool transfer_item_native(vise::Host host, const TransferOp& op) noexcept
{
    if (!host || op.src_inv_id == -1 || op.src_inv_id == 0 ||
        op.dst_inv_id == -1 || op.dst_inv_id == 0 ||
        op.src_item_guid.is_zero() || op.dst_parent_guid.is_zero() ||
        op.slot_hash == 0u || op.move_quantity <= 0 || op.move_quantity > op.src_qty_before)
        return false;

    // 1.0.2.1 handler 0x03E8B650 -> 0x03EA55F0. The third and fifth arguments
    // go through the GUID reader. The fourth is a 64-bit amount and the sixth
    // is a 32-bit slot ID. The output is a transaction pair, not an item GUID.
    alignas(16) Guid16 source = swap_script_guid_halves(op.src_item_guid);
    alignas(16) Guid16 parent = swap_script_guid_halves(op.dst_parent_guid);
    alignas(16) std::array<uint32_t, 4> result{};
    vise::NativeCall call{};
    call.push_i32(op.src_inv_id);
    call.push_i32(op.dst_inv_id);
    call.push_u64(reinterpret_cast<uint64_t>(source.bytes.data()));
    call.push_i64(op.move_quantity);
    call.push_u64(reinterpret_cast<uint64_t>(parent.bytes.data()));
    call.push_u32(op.slot_hash);
    call.push_u64(reinterpret_cast<uint64_t>(result.data()));
    return host.invoke_native(vise::natives::INVENTORY::_INVENTORY_TRANSFER_ITEM, call) == VISE_OK &&
           call.return_bool();
}

bool remove_item_by_guid(vise::Host host, int32_t inv_id, const Guid16& guid) noexcept
{
    if (!host || inv_id == -1 || inv_id == 0 || guid.is_zero())
        return false;
    // Verified 1.0.2.1 0x04AA6030 -> 0x010FF7B0 expects script-packed GUID halves!
    const Guid16 script_guid = swap_script_guid_halves(guid);
    alignas(16) std::array<uint8_t, 32> guid_buf{};
    std::memcpy(guid_buf.data(), script_guid.bytes.data(), 16u);
    vise::NativeCall call{};
    call.push_i32(inv_id);
    call.push_u64(reinterpret_cast<uint64_t>(guid_buf.data()));
    if (host.invoke_native(vise::natives::INVENTORY::_REMOVE_INVENTORY_ITEM_BY_GUID, call) != VISE_OK)
        return false;
    return call.return_i32() != 0;
}

int32_t get_item_max_count_in_slot(vise::Host host, uint32_t item_hash, uint32_t slot_hash) noexcept
{
    if (!host || item_hash == 0u)
        return 0;
    // Verified 1.0.2.1 0x03E8D940 -> 0x01729700: arg0=item_hash, arg1=slot_hash, arg2=0 -> i32 (-1 = unlimited)
    vise::NativeCall call{};
    call.push_u32(item_hash);
    call.push_u32(slot_hash);
    call.push_i32(0);
    if (host.invoke_native(vise::natives::ITEMDATABASE::_ITEMDATABASE_GET_ITEM_MAX_COUNT_IN_SLOT, call) != VISE_OK)
        return 0;
    return call.return_i32();
}

uint32_t get_item_has_slot_count(vise::Host host, uint32_t item_hash) noexcept
{
    if (!host || item_hash == 0u)
        return 0u;
    // Verified 1.0.2.1 0x03E8D5E0 -> 0x05DC35B0: arg0=item_hash, arg1=0 -> u32
    vise::NativeCall call{};
    call.push_u32(item_hash);
    call.push_i32(0);
    if (host.invoke_native(vise::natives::ITEMDATABASE::_ITEMDATABASE_GET_HAS_SLOT_COUNT, call) != VISE_OK)
        return 0u;
    return call.return_u32();
}

int32_t get_item_category(vise::Host host, uint32_t item_hash) noexcept
{
    if (!host || item_hash == 0u)
        return 0;
    vise::NativeCall call{};
    call.push_u32(item_hash);
    if (host.invoke_native(vise::natives::ITEMDATABASE::_GET_ITEM_CATEGORY, call) != VISE_OK)
        return 0;
    return call.return_i32();
}

int32_t get_leftover_loot_cash(vise::Host host, vise::NativeHandle entity) noexcept
{
    if (!host || !entity.valid())
        return 0;
    vise::NativeCall call{};
    call.push_handle(entity);
    if (host.invoke_native(vise::natives::ENTITY::_GET_LEFTOVER_LOOT_CASH_AMOUNT, call) != VISE_OK)
        return 0;
    return call.return_i32();
}

bool set_leftover_loot_cash(vise::Host host, vise::NativeHandle entity, int32_t amount) noexcept
{
    if (!host || !entity.valid() || amount < 0)
        return false;
    vise::NativeCall call{};
    call.push_handle(entity);
    call.push_i32(amount);
    return host.invoke_native(vise::natives::ENTITY::_SET_LOOT_CASH_AMOUNT, call) == VISE_OK &&
           call.return_bool();
}

bool delete_carriable_entity(vise::Host host, vise::NativeHandle& entity) noexcept
{
    if (!host || !entity.valid())
        return false;

    // Verified 1.0.2.1 ABI: ENTITY::_DELETE_CARRIABLE (0x50E65678F2F24D49) takes u64* to 16B handle.
    alignas(16) vise::NativeHandle aligned = entity;
    vise::NativeCall carriable_call{};
    carriable_call.push_u64(reinterpret_cast<uint64_t>(&aligned));
    if (host.invoke_native(vise::natives::ENTITY::_DELETE_CARRIABLE, carriable_call) == VISE_OK) {
        // Verify whether entity was removed; fall back to OBJECT::DELETE_OBJECT if still alive.
        vise::NativeCall exists_call{};
        exists_call.push_handle(entity);
        if (host.invoke_native(vise::natives::ENTITY::DOES_ENTITY_EXIST, exists_call) == VISE_OK &&
            !exists_call.return_bool()) {
            entity = {};
            return true;
        }
    }

    const vise::game::NativeInvoker inv(host);
    // Mark as mission entity before DELETE_OBJECT fallback (entity-lifecycle-1.0.2.1.md Â§3).
    vise::NativeCall mission_call{};
    mission_call.push_handle(entity);
    mission_call.push_bool(true);
    mission_call.push_bool(true);
    (void)host.invoke_native(vise::natives::ENTITY::SET_ENTITY_AS_MISSION_ENTITY, mission_call);

    const vise::game::Object objects(inv);
    const auto original = entity;
    if (!objects.delete_object(entity))
        return false;
    vise::NativeCall exists_call{};
    exists_call.push_handle(original);
    return host.invoke_native(vise::natives::ENTITY::DOES_ENTITY_EXIST, exists_call) == VISE_OK &&
           !exists_call.return_bool();
}

uint64_t get_all_attached_entities(vise::Host host,
                                   vise::NativeHandle parent,
                                   std::vector<vise::NativeHandle>& out_entities,
                                   uint32_t* out_arr_count,
                                   uint32_t* out_arr_cap,
                                   uint32_t* out_arr_elem_size) noexcept
{
    out_entities.clear();
    if (out_arr_count)
        *out_arr_count = 0u;
    if (out_arr_cap)
        *out_arr_cap = 0u;
    if (out_arr_elem_size)
        *out_arr_elem_size = 0u;
    if (!host || !parent.valid())
        return 0u;

    // Verified 1.0.2.1 ABI: ENTITY::_GET_ALL_ATTACHED_ENTITIES (0x2FAA28C16C830F1C) h->u64
    vise::NativeCall call{};
    call.push_handle(parent);
    if (host.invoke_native(vise::natives::ENTITY::_GET_ALL_ATTACHED_ENTITIES, call) != VISE_OK)
        return 0u;

    const uint64_t raw = call.return_u64();
    if (raw == 0u)
        return 0u;

    // Primary format: 1.0.2.1 RAGE9 YscArray<Entity> pointer.
    if (ScarlettInventoryEngine::read_ysc_entity_array(raw, out_entities, out_arr_count,
                                                       out_arr_cap, out_arr_elem_size)) {
        return raw;
    }

    // Secondary format: if small positive 32-bit value, test if it is a valid ItemSet ID.
    if (raw <= 0x7FFFFFFFull) {
        const auto itemset_id = static_cast<int32_t>(raw);
        vise::NativeCall valid_call{};
        valid_call.push_i32(itemset_id);
        if (host.invoke_native(vise::natives::ITEMSETS::IS_ITEMSET_VALID, valid_call) == VISE_OK &&
            valid_call.return_bool()) {
            vise::NativeCall size_call{};
            size_call.push_i32(itemset_id);
            if (host.invoke_native(vise::natives::ITEMSETS::GET_ITEMSET_SIZE, size_call) == VISE_OK) {
                const int32_t cnt = size_call.return_i32();
                const int32_t lim = (cnt > 64) ? 64 : ((cnt < 0) ? 0 : cnt);
                for (int32_t i = 0; i < lim; ++i) {
                    vise::NativeCall get_call{};
                    get_call.push_i32(i);
                    get_call.push_i32(itemset_id);
                    if (host.invoke_native(vise::natives::ITEMSETS::GET_INDEXED_ITEM_IN_ITEMSET,
                                           get_call) == VISE_OK) {
                        const uint64_t scr_item = get_call.return_u64();
                        if (scr_item != 0u) {
                            vise::NativeCall valid_item{};
                            valid_item.push_u64(scr_item);
                            if (host.invoke_native(vise::natives::MISC::_DOES_ITEM_HAVE_VALID_BASE,
                                                   valid_item) == VISE_OK &&
                                valid_item.return_bool()) {
                                vise::NativeCall ent_call{};
                                ent_call.push_u64(scr_item);
                                if (host.invoke_native(vise::natives::MISC::_GET_ENTITY_FROM_ITEM,
                                                       ent_call) == VISE_OK) {
                                    const auto h = ent_call.return_handle();
                                    if (h.valid())
                                        out_entities.push_back(h);
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    return raw;
}

} // namespace inv_natives

} // namespace trunk_combiner

#pragma once
#include "game_types.h"
#include <cstring>
#include <vector>

namespace Allocator {

inline int find_free_run(const Inventory& inv, int need) {
    int run_start = -1, run_len = 0;
    for (int i = 0; i < INVENTORY_SLOTS; ++i) {
        if (inv.slots[i] == WPN_NONE) {
            if (run_len == 0) run_start = i;
            if (++run_len >= need) return run_start;
        } else {
            run_len   = 0;
            run_start = -1;
        }
    }
    return -1;
}

inline void fill_slots(Inventory& inv, int start, int count, int wid) {
    for (int i = start; i < start + count; ++i)
        inv.slots[i] = wid;
}

inline void clear_slots(Inventory& inv, int start, int count) {
    for (int i = start; i < start + count; ++i)
        inv.slots[i] = WPN_NONE;
}

inline int find_weapon_run(const Inventory& inv, int wid, int* out_len = nullptr) {
    for (int i = 0; i < INVENTORY_SLOTS; ) {
        if (inv.slots[i] == wid) {
            int s = i;
            while (i < INVENTORY_SLOTS && inv.slots[i] == wid) ++i;
            if (out_len) *out_len = i - s;
            return s;
        } else {
            ++i;
        }
    }
    return -1;
}

inline int free_slots(const Inventory& inv) {
    int n = 0;
    for (int i = 0; i < INVENTORY_SLOTS; ++i)
        if (inv.slots[i] == WPN_NONE) ++n;
    return n;
}

inline bool lts_add(Inventory& inv, int wid) {
    if (inv.lts_count >= MAX_LTS_WEAPONS) return false;
    inv.lts[inv.lts_count++] = wid;
    return true;
}

inline bool lts_remove(Inventory& inv, int wid) {
    for (int i = 0; i < inv.lts_count; ++i) {
        if (inv.lts[i] == wid) {
            inv.lts[i] = inv.lts[--inv.lts_count];
            return true;
        }
    }
    return false;
}

inline bool lts_has(const Inventory& inv, int wid) {
    for (int i = 0; i < inv.lts_count; ++i)
        if (inv.lts[i] == wid) return true;
    return false;
}

enum AllocResult { ALLOC_OK, ALLOC_NO_LTS_SPACE, ALLOC_FAILED };

inline AllocResult place_weapon(Inventory& inv, int wid) {
    if (wid < 0 || wid >= (int)(sizeof(WEAPON_TABLE) / sizeof(WEAPON_TABLE[0])))
        return ALLOC_FAILED;

    int need = WEAPON_TABLE[wid].slot_size;
    int pos  = find_free_run(inv, need);
    if (pos >= 0) {
        fill_slots(inv, pos, need, wid);
        return ALLOC_OK;
    }

    struct Run { int start, len, wpn; };
    std::vector<Run> runs;
    for (int i = 0; i < INVENTORY_SLOTS; ) {
        if (inv.slots[i] != WPN_NONE) {
            int w = inv.slots[i], s = i;
            while (i < INVENTORY_SLOTS && inv.slots[i] == w) ++i;
            runs.push_back({s, i - s, w});
        } else {
            ++i;
        }
    }

    for (int a = 0; a < (int)runs.size() - 1; ++a)
        for (int b = a + 1; b < (int)runs.size(); ++b)
            if (runs[b].len < runs[a].len) { auto t = runs[a]; runs[a] = runs[b]; runs[b] = t; }

    int evicted = 0;
    int temp[INVENTORY_SLOTS];
    memcpy(temp, inv.slots, sizeof(inv.slots));

    pos = -1;
    for (auto& r : runs) {
        if (inv.lts_count + evicted >= MAX_LTS_WEAPONS) return ALLOC_NO_LTS_SPACE;
        for (int i = r.start; i < r.start + r.len; ++i) temp[i] = WPN_NONE;
        evicted++;
        int rs = -1, rl = 0;
        for (int i = 0; i < INVENTORY_SLOTS; ++i) {
            if (temp[i] == WPN_NONE) {
                if (rl == 0) rs = i;
                if (++rl >= need) { pos = rs; break; }
            } else {
                rl = 0; rs = -1;
            }
        }
        if (pos >= 0) break;
    }

    if (pos < 0) return ALLOC_FAILED;

    for (int i = 0; i < evicted; ++i) {
        if (!lts_add(inv, runs[i].wpn)) return ALLOC_NO_LTS_SPACE;
        clear_slots(inv, runs[i].start, runs[i].len);
    }

    fill_slots(inv, pos, need, wid);
    return ALLOC_OK;
}

inline bool remove_weapon(Inventory& inv, int wid) {
    int len = 0;
    int pos = find_weapon_run(inv, wid, &len);
    if (pos < 0) return false;
    clear_slots(inv, pos, len);
    return true;
}

inline AllocResult swap_in(Inventory& inv, int wid) {
    if (!lts_has(inv, wid)) return ALLOC_FAILED;
    AllocResult r = place_weapon(inv, wid);
    if (r == ALLOC_OK) lts_remove(inv, wid);
    return r;
}

inline bool has_ultimate_eligibility(const Inventory& inv) {
    return find_weapon_run(inv, WPN_SOLAR_CORE)  >= 0 &&
           find_weapon_run(inv, WPN_LUNAR_BLADE) >= 0;
}

inline bool has_in_inventory(const Inventory& inv, int wid) {
    return find_weapon_run(inv, wid) >= 0;
}

}
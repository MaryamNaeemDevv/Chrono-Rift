#pragma once
#include "game_types.h"
#include "inventory.h"
#include <cstdlib>
#include <cstdio>
#include <cstring>

namespace EntityFactory {

struct RollInfo {
    unsigned int full;
    int last_digit;
    int second_last_digit;
};

inline RollInfo parse_roll(unsigned int roll_no) {
    return {roll_no, (int)(roll_no % 10), (int)((roll_no / 10) % 10)};
}

inline void seed_rng(unsigned int roll_no) {
    srand(roll_no);
}

inline int rand_range(int lo, int hi) {
    return lo + rand() % (hi - lo + 1);
}

inline void seed_player_inventory(EntityState& e) {
    const int small_weapons[] = {
        WPN_SPLINTER, WPN_VENOM_DAGGER, WPN_OBSIDIAN_AXE,
        WPN_THUNDERSTAFF, WPN_FROSTBOW, WPN_IRON_HALBERD
    };
    int n = sizeof(small_weapons) / sizeof(small_weapons[0]);
    for (int attempt = 0; attempt < 6; ++attempt) {
        int wid = small_weapons[rand() % n];
        Allocator::place_weapon(e.inventory, wid);
    }
}

inline void seed_enemy_inventory(EntityState& e) {
    // Per spec: "If an NPC holds a weapon, the weapon will not be dropped when it dies."
    // roll_weapon_drop already enforces this (had_weapon -> no drop).
    // So enemies must sometimes start WITHOUT a weapon for drops to be possible.
    // Give each enemy a 50% chance of starting with one weapon.
    if (rand() % 2 == 0) return;  // starts unarmed -> eligible for a drop on death

    const int enemy_pool[] = {
        WPN_SPLINTER, WPN_VENOM_DAGGER, WPN_OBSIDIAN_AXE, WPN_THUNDERSTAFF
    };
    int n = sizeof(enemy_pool) / sizeof(enemy_pool[0]);
    int wid = enemy_pool[rand() % n];
    Allocator::place_weapon(e.inventory, wid);
}

inline void init_player(EntityState& e, int id, const char* name,
                        int player_count, const RollInfo& ri) {
    memset(&e, 0, sizeof(e));
    e.active      = true;
    e.type        = ET_PLAYER;
    e.id          = id;
    strncpy(e.name, name, sizeof(e.name) - 1);

    e.hp_max      = (int)ri.full + rand_range(100, 1000);
    e.hp          = e.hp_max;
    e.damage      = ri.last_digit + 10;
    e.speed       = 100 / player_count;
    e.stamina_max = STAMINA_MAX_PLAYER;
    e.stamina     = 0;

    e.stunned        = false;
    e.holds_solar    = false;
    e.holds_lunar    = false;
    e.holds_eclipse  = false;
    e.dropped_weapon = WPN_NONE;
    e.process_pid    = 0;

    e.inventory.clear();
    seed_player_inventory(e);
}

inline void init_enemy(EntityState& e, int id, int index, const RollInfo& ri) {
    memset(&e, 0, sizeof(e));
    e.active      = true;
    e.type        = ET_ENEMY;
    e.id          = id;
    snprintf(e.name, sizeof(e.name), "Enemy_%d", index + 1);

    int last2     = (int)(ri.full % 100);
    e.hp_max      = last2 + rand_range(50, 200);
    e.hp          = e.hp_max;
    e.damage      = ri.second_last_digit + 10;
    e.speed       = rand_range(10, 30);
    e.stamina_max = STAMINA_MAX_ENEMY;
    e.stamina     = 0;

    e.stunned        = false;
    e.holds_solar    = false;
    e.holds_lunar    = false;
    e.holds_eclipse  = false;
    e.dropped_weapon = WPN_NONE;
    e.process_pid    = 0;

    e.inventory.clear();
    seed_enemy_inventory(e);
}

inline WeaponID roll_weapon_drop(const EntityState& enemy) {
    bool had_weapon = false;
    for (int i = 0; i < INVENTORY_SLOTS; ++i)
        if (enemy.inventory.slots[i] != WPN_NONE) { had_weapon = true; break; }

    if (had_weapon) return WPN_NONE;

    if (rand() % 100 >= 40) return WPN_NONE;

    const int droppable[] = {
        WPN_IRON_HALBERD, WPN_VENOM_DAGGER, WPN_THUNDERSTAFF,
        WPN_OBSIDIAN_AXE, WPN_FROSTBOW, WPN_SPLINTER
    };
    return (WeaponID)droppable[rand() % 6];
}

}
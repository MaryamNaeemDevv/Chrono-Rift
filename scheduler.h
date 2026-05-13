#pragma once
#include "game_types.h"
#include <climits>
#include <cmath>

namespace Scheduler {

inline int tick(GameState* gs) {
    ScopedLock lk(&gs->state_mutex);
    int ready = 0;
    for (int i = 0; i < gs->entity_count; ++i) {
        EntityState& e = gs->entities[i];
        if (!e.active || e.stunned) continue;
        e.stamina += e.speed;
        if (e.stamina > e.stamina_max) e.stamina = e.stamina_max;
        if (e.stamina >= e.stamina_max) ++ready;
    }
    return ready;
}

inline int pick_next(const GameState* gs) {
    int best_player       = -1;
    int best_player_speed = -1;
    int best_enemy        = -1;
    int best_enemy_speed  = -1;

    for (int i = 0; i < gs->entity_count; ++i) {
        const EntityState& e = gs->entities[i];
        if (!e.active || e.stunned) continue;
        if (e.stamina < e.stamina_max) continue;
        if (e.type == ET_PLAYER) {
            if (e.speed > best_player_speed ||
                (e.speed == best_player_speed && i < best_player)) {
                best_player_speed = e.speed;
                best_player       = i;
            }
        } else {
            if (e.speed > best_enemy_speed ||
                (e.speed == best_enemy_speed && i < best_enemy)) {
                best_enemy_speed = e.speed;
                best_enemy       = i;
            }
        }
    }

    return best_player >= 0 ? best_player : best_enemy;
}

inline void deplete_stamina(EntityState& e, ActionType act) {
    e.stamina = (act == ACT_SKIP) ? e.stamina_max / 2 : 0;
}

inline double ticks_until_ready(const EntityState& e) {
    if (!e.active || e.speed <= 0) return 1e9;
    return (double)(e.stamina_max - e.stamina) / (double)e.speed;
}

inline void reset_stamina(EntityState& e) {
    e.stamina = 0;
}

}
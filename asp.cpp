#include "game_types.h"
#include "shm_utils.h"
#include "signals.h"

#include <pthread.h>
#include <semaphore.h>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cerrno>

struct EnemyCtx {
    GameState* gs;
    int        enemy_id;
    sem_t      wake;
};

static int ai_pick_player(GameState* gs) {
    int alive[MAX_PLAYERS];
    int count = 0;
    for (int i = 0; i < gs->entity_count; ++i)
        if (gs->entities[i].active && gs->entities[i].type == ET_PLAYER)
            alive[count++] = i;
    if (count == 0) return -1;
    return alive[rand() % count];
}

static void* enemy_thread(void* arg) {
    EnemyCtx*  ctx = static_cast<EnemyCtx*>(arg);
    GameState* gs  = ctx->gs;
    int        eid = ctx->enemy_id;

    while (!gs->game_over) {
        sem_wait(&ctx->wake);
        if (gs->game_over) break;
        if (gs->current_turn_entity != eid) continue;

        EntityState& me = gs->entities[eid];
        if (!me.active) {
            sem_post(&gs->action_ready);
            continue;
        }

        EntityAction act{};
        act.entity_id = eid;

        int target = ai_pick_player(gs);
        if (target < 0 || rand() % 100 >= 85) {
            act.type = ACT_SKIP;
            printf("[ASP] %s skips.\n", me.name);
        } else {
            
            int best_slot = -1;
            int best_dmg  = -1;
            for (int s = 0; s < INVENTORY_SLOTS; ++s) {
                int wid = me.inventory.slots[s];
                if (wid < 0) continue;
                
                if (s > 0 && me.inventory.slots[s-1] == wid) continue;
                if (WEAPON_TABLE[wid].damage > best_dmg) {
                    best_dmg  = WEAPON_TABLE[wid].damage;
                    best_slot = s;
                }
            }
            act.target_id = target;
            if (best_slot >= 0) {
                act.type        = ACT_USE_WEAPON;
                act.weapon_slot = best_slot;
                printf("[ASP] %s uses %s on %s\n",
                       me.name, WEAPON_TABLE[me.inventory.slots[best_slot]].name,
                       gs->entities[target].name);
            } else {
                act.type = ACT_STRIKE;
                printf("[ASP] %s attacks %s\n", me.name, gs->entities[target].name);
            }
        }

        {
            ScopedLock lk(&gs->state_mutex);
            gs->pending_action = act;
        }
        sem_post(&gs->action_ready);
    }
    return nullptr;
}

static EnemyCtx              g_ctxs[MAX_ENEMIES];
static pthread_t             g_threads[MAX_ENEMIES];
static int                   g_enemy_count = 0;
static volatile sig_atomic_t g_asp_stop    = 0;

static void asp_sigterm(int) { g_asp_stop = 1; }

static void* dispatcher_thread(void* arg) {
    GameState* gs = static_cast<GameState*>(arg);

    while (!gs->game_over && !g_asp_stop) {
        sem_wait(&gs->turn_grant_asp);
        if (gs->game_over || g_asp_stop) break;

        int acting = gs->current_turn_entity;
        for (int i = 0; i < g_enemy_count; ++i) {
            if (g_ctxs[i].enemy_id == acting) {
                sem_post(&g_ctxs[i].wake);
                break;
            }
        }
    }
    for (int i = 0; i < g_enemy_count; ++i)
        sem_post(&g_ctxs[i].wake);
    return nullptr;
}

int main(int argc, char* argv[]) {
    if (argc < 3) {
        fprintf(stderr, "Usage: asp <roll_number> <enemy_count>\n");
        return 1;
    }

    unsigned int roll_no     = (unsigned int)atoi(argv[1]);
    int          enemy_count = atoi(argv[2]);
    if (enemy_count < 1 || enemy_count > MAX_ENEMIES) return 1;
    g_enemy_count = enemy_count;

    srand(roll_no ^ (unsigned)getpid());

    GameState* gs = shm_open_existing();
    if (!gs) return 1;

    register_stun_handler(gs);
    signal(SIGTERM, asp_sigterm);

    printf("[ASP] Started. Managing %d enemy/enemies.\n", enemy_count);

    int entity_start = -1;
    for (int i = 0; i < gs->entity_count; ++i) {
        if (gs->entities[i].type == ET_ENEMY) {
            entity_start = i;
            break;
        }
    }
    if (entity_start < 0) {
        fprintf(stderr, "[ASP] No enemy entities found.\n");
        return 1;
    }

    for (int i = 0; i < enemy_count; ++i) {
        g_ctxs[i].gs       = gs;
        g_ctxs[i].enemy_id = entity_start + i;
        sem_init(&g_ctxs[i].wake, 0, 0);
        pthread_create(&g_threads[i], nullptr, enemy_thread, &g_ctxs[i]);
    }

    pthread_t disp_tid;
    pthread_create(&disp_tid, nullptr, dispatcher_thread, gs);

    for (int i = 0; i < enemy_count; ++i)
        pthread_join(g_threads[i], nullptr);

    pthread_join(disp_tid, nullptr);

    for (int i = 0; i < enemy_count; ++i)
        sem_destroy(&g_ctxs[i].wake);

    shm_close(gs);
    printf("[ASP] Exiting.\n");
    return 0;
}
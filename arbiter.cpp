#include "game_types.h"
#include "shm_utils.h"
#include "scheduler.h"
#include "signals.h"
#include "entity_factory.h"
#include "deadlock_detector.h"
#include "inventory.h"
#include "GameUi.h"

#include <sys/wait.h>
#include <sys/types.h>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cerrno>
#include <string>
#include <pthread.h>
#include <semaphore.h>
#include <time.h>
#include <SFML/Graphics.hpp>

static const char* HERO_NAMES[4] = { "Chrono", "Frog", "Alya", "Magus" };

static const char* ENEMY_NAMES[] = {
    "Blob", "Cybot", "Free Lancer", "Ghost of Cyrus",
    "Imp", "Jinn Bottle", "Mage", "Mother Brain", "Son of the Sun"
};
static const int ENEMY_NAME_COUNT = 9;

static void apply_action(GameState* gs, const EntityAction& act);
static void handle_entity_death(GameState* gs, int entity_id);
static void check_win_lose(GameState* gs);

static void apply_action(GameState* gs, const EntityAction& act) {
    int  killed_id     = -1;
    bool do_ultimate   = false;
    char msg[ACTION_LOG_MSG_SZ];

    {
        ScopedLock lk(&gs->state_mutex);
        EntityState& actor = gs->entities[act.entity_id];

        switch (act.type) {

        case ACT_STRIKE: {
            if (act.target_id < 0 || act.target_id >= gs->entity_count) break;
            EntityState& tgt = gs->entities[act.target_id];
            if (!tgt.active) break;
            tgt.hp -= actor.damage;
            if (tgt.hp < 0) tgt.hp = 0;
            snprintf(msg, sizeof(msg), "%s strikes %s for %d HP.", actor.name, tgt.name, actor.damage);
            log_action(gs, msg);
            if (tgt.hp == 0) killed_id = act.target_id;
            break;
        }

        case ACT_EXHAUST: {
            if (act.target_id < 0 || act.target_id >= gs->entity_count) break;
            EntityState& tgt = gs->entities[act.target_id];
            if (!tgt.active) break;
            tgt.stamina -= actor.damage;
            if (tgt.stamina < 0) tgt.stamina = 0;
            snprintf(msg, sizeof(msg), "%s exhausts %s stamina by %d.", actor.name, tgt.name, actor.damage);
            log_action(gs, msg);
            break;
        }

        case ACT_USE_WEAPON: {
            if (act.target_id < 0 || act.target_id >= gs->entity_count) break;
            if (act.weapon_slot < 0 || act.weapon_slot >= INVENTORY_SLOTS) break;
            int wid = actor.inventory.slots[act.weapon_slot];
            if (wid < 0) break;
            EntityState& tgt = gs->entities[act.target_id];
            if (!tgt.active) break;
            int dmg = WEAPON_TABLE[wid].damage;
            tgt.hp -= dmg;
            if (tgt.hp < 0) tgt.hp = 0;
            snprintf(msg, sizeof(msg), "%s uses %s on %s for %d HP.",
                     actor.name, WEAPON_TABLE[wid].name, tgt.name, dmg);
            log_action(gs, msg);
            if (tgt.hp == 0) killed_id = act.target_id;
            break;
        }

        case ACT_SWAP_IN: {
            Allocator::AllocResult r = Allocator::swap_in(actor.inventory, (int)act.swap_in_weapon);
            snprintf(msg, sizeof(msg), "%s swaps in %s: %s.",
                     actor.name,
                     act.swap_in_weapon >= 0 ? WEAPON_TABLE[act.swap_in_weapon].name : "?",
                     r == Allocator::ALLOC_OK ? "OK" : "FAILED");
            log_action(gs, msg);
            break;
        }

        case ACT_HEAL: {
            int restored = actor.hp_max / 10;
            actor.hp += restored;
            if (actor.hp > actor.hp_max) actor.hp = actor.hp_max;
            snprintf(msg, sizeof(msg), "%s heals for %d HP.", actor.name, restored);
            log_action(gs, msg);
            break;
        }

        case ACT_SKIP:
            snprintf(msg, sizeof(msg), "%s skips their turn.", actor.name);
            log_action(gs, msg);
            break;

        case ACT_ULTIMATE:
            if (!Allocator::has_ultimate_eligibility(actor.inventory)) {
                snprintf(msg, sizeof(msg), "%s tried Ultimate but lacks both artifacts!", actor.name);
                log_action(gs, msg);
                break;
            }
            snprintf(msg, sizeof(msg), "%s triggers ULTIMATE ABILITY!", actor.name);
            log_action(gs, msg);
            do_ultimate = true;
            break;

        case ACT_PICKUP_WEAPON: {
            if (!gs->weapon_drop_pending.active) break;
            WeaponID wid = act.pickup_weapon;
            if (wid < 0) break;
            Allocator::AllocResult r = Allocator::place_weapon(actor.inventory, (int)wid);
            if (r == Allocator::ALLOC_OK)
                snprintf(msg, sizeof(msg), "%s picked up %s.", actor.name, WEAPON_TABLE[wid].name);
            else
                snprintf(msg, sizeof(msg), "%s could not pick up %s (no space).", actor.name, WEAPON_TABLE[wid].name);
            log_action(gs, msg);
            gs->weapon_drop_pending.active = false;
            break;
        }

        case ACT_DECLINE_PICKUP: {
            if (!gs->weapon_drop_pending.active) break;
            WeaponID wid = gs->weapon_drop_pending.weapon_id;
            for (int i = 0; i < gs->entity_count; ++i) {
                EntityState& en = gs->entities[i];
                if (!en.active || en.type != ET_ENEMY) continue;
                Allocator::AllocResult r = Allocator::place_weapon(en.inventory, (int)wid);
                if (r == Allocator::ALLOC_OK) {
                    snprintf(msg, sizeof(msg), "%s snatched %s from the ground.",
                             en.name, WEAPON_TABLE[wid].name);
                    log_action(gs, msg);
                    break;
                }
            }
            gs->weapon_drop_pending.active = false;
            break;
        }

        case ACT_QUIT:
            gs->game_over = true;
            log_action(gs, "Player requested quit.");
            break;

        default:
            break;
        }

        // Pickup/decline are bonus prompts triggered after a kill, not the
        // player's combat turn. The kill action already depleted stamina.
        // Depleting again would freeze the picker out of their next real turn.
        if (act.type != ACT_PICKUP_WEAPON && act.type != ACT_DECLINE_PICKUP)
            Scheduler::deplete_stamina(actor, act.type);
    }

    if (do_ultimate)
        trigger_ultimate_pause(gs, gs->asp_pid);

    if (killed_id >= 0)
        handle_entity_death(gs, killed_id);

    {
        ScopedLock lk(&gs->state_mutex);
        check_win_lose(gs);
    }
}

// Set by main() before game loop; used by handle_entity_death to know the mode.
static bool g_arbiter_mp_mode = false;
static int  g_arbiter_p2_start = -1;

static void handle_entity_death(GameState* gs, int entity_id) {
    char msg[ACTION_LOG_MSG_SZ];
    WeaponID drop = WPN_NONE;

    {
        ScopedLock lk(&gs->state_mutex);
        EntityState& e = gs->entities[entity_id];
        if (!e.active) return;
        e.active = false;

        snprintf(msg, sizeof(msg), "%s has been defeated!", e.name);
        log_action(gs, msg);

        if (!g_arbiter_mp_mode) {
            // SP: ET_ENEMY entities tracked by enemy_count/enemies_killed
            if (e.type == ET_ENEMY) {
                gs->enemy_count--;
                gs->enemies_killed++;

                drop = EntityFactory::roll_weapon_drop(e);
                if (drop != WPN_NONE) {
                    gs->weapon_drop_pending.active    = true;
                    gs->weapon_drop_pending.weapon_id = drop;
                    gs->weapon_drop_pending.killer_player_id = -1;
                    for (int i = 0; i < gs->entity_count; ++i) {
                        if (gs->entities[i].type == ET_PLAYER && gs->entities[i].active) {
                            gs->weapon_drop_pending.killer_player_id = i;
                            break;
                        }
                    }
                    snprintf(msg, sizeof(msg), "%s dropped %s! Pick it up?",
                             e.name, WEAPON_TABLE[drop].name);
                    log_action(gs, msg);
                }
            } else {
                gs->player_count--;
            }
        } else {
            // MP: all entities are ET_PLAYER, track sides by index.
            // mp_check_win() (called after apply_action) handles win detection.
            if (entity_id < g_arbiter_p2_start)
                gs->player_count--;   // P1 hero fell
            // P2 falls are tracked by mp_check_win via active flag scan
        }
    }

    pthread_mutex_lock(&gs->resource_table.table_mutex);
    for (int a = 0; a < ART_COUNT; ++a) {
        if (gs->resource_table.artifacts[a].holder_id == entity_id) {
            gs->resource_table.artifacts[a].locked    = false;
            gs->resource_table.artifacts[a].holder_id = -1;
        }
    }
    pthread_mutex_unlock(&gs->resource_table.table_mutex);
}

static void check_win_lose(GameState* gs) {
    if (g_arbiter_mp_mode) return;  // MP handled by mp_check_win() after each turn

    if (gs->enemies_killed >= ENEMIES_TO_WIN) {
        gs->game_over  = true;
        gs->player_won = true;
        log_action(gs, "VICTORY! Enemies defeated.");
    } else if (gs->enemy_count <= 0 && gs->enemies_killed > 0) {
        gs->game_over  = true;
        gs->player_won = true;
        log_action(gs, "VICTORY! All opponents defeated.");
    } else if (gs->player_count <= 0) {
        gs->game_over  = true;
        gs->player_won = false;
        log_action(gs, "DEFEAT! All heroes have fallen.");
    }
}

int main(int argc, char* argv[]) {
    if (argc < 2) {
        fprintf(stderr, "Usage: arbiter <roll_number>\n");
        return 1;
    }

    unsigned int roll_no = (unsigned int)atoi(argv[1]);

    sf::Font font;
    if (!font.loadFromFile("/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf"))
        font.loadFromFile("/usr/share/fonts/truetype/liberation/LiberationMono-Regular.ttf");

    // -----------------------------------------------------------------------
    // Mode selection: Single Player or 2-Player Local
    // -----------------------------------------------------------------------
    int mode = run_mode_screen(font);
    if (mode == 0) return 0;
    bool mp_mode = (mode == 2);

    int player_count = 0;
    bool p2_sel[4]   = {};
    int  p2_count    = 0;

    if (!mp_mode) {
        player_count = run_selection_screen(font);
        if (player_count == 0) return 0;
    } else {
        bool p1_sel[4] = {};
        player_count = run_selection_screen_for(font, "Player 1", p1_sel);
        if (player_count == 0) return 0;
        p2_count = run_selection_screen_for(font, "Player 2", p2_sel);
        if (p2_count == 0) return 0;
    }

    GameState* gs = shm_create();
    if (!gs) { fprintf(stderr, "Failed to create shared memory\n"); return 1; }

    gs->arbiter_pid = getpid();
    gs->rng_seed    = roll_no;
    gs->weapon_drop_pending.active = false;

    EntityFactory::seed_rng(roll_no);
    EntityFactory::RollInfo ri = EntityFactory::parse_roll(roll_no);

    int eid = 0;
    gs->player_count = player_count;

    // P1 heroes — ET_PLAYER, same as always
    for (int i = 0; i < player_count; ++i) {
        EntityFactory::init_player(gs->entities[eid], eid, HERO_NAMES[i], player_count, ri);
        eid++;
    }

    int enemy_count  = 0;
    int p2_eid_start = eid;   // first entity index that belongs to Player 2 (MP only)

    if (!mp_mode) {
        // ---- Single Player: random AI enemies (unchanged) ------------------
        enemy_count = EntityFactory::rand_range(2, MAX_ENEMIES);
        gs->enemy_count = enemy_count;
        for (int i = 0; i < enemy_count; ++i) {
            EntityFactory::init_enemy(gs->entities[eid], eid, i, ri);
            int name_idx = i % ENEMY_NAME_COUNT;
            strncpy(gs->entities[eid].name, ENEMY_NAMES[name_idx],
                    sizeof(gs->entities[eid].name) - 1);
            gs->entities[eid].name[sizeof(gs->entities[eid].name) - 1] = '\0';
            eid++;
        }
    } else {
        // ---- Multiplayer: P2 heroes are ET_PLAYER, human-controlled --------
        // They go through turn_grant_hip just like P1. The render thread uses
        // g_p2_start to know which side is which; check_win_lose_mp() below
        // uses the same index range instead of enemy_count / enemies_killed.
        for (int i = 0; i < 4; ++i) {
            if (!p2_sel[i]) continue;
            EntityFactory::init_player(gs->entities[eid], eid, HERO_NAMES[i], p2_count, ri);
            // Keep type ET_PLAYER — no ASP involvement. Inventory seeded by
            // init_player; no drop mechanic in MP so that's fine.
            eid++;
        }
        // enemy_count/enemies_killed not used in MP win logic; keep at 0.
        gs->enemy_count = 0;
    }

    gs->entity_count = eid;

    char roll_str[16], pc_str[16];
    snprintf(roll_str, sizeof(roll_str), "%u", roll_no);
    snprintf(pc_str,   sizeof(pc_str),   "%d", player_count);

    // Tell the render thread mode + P2 start index before spawning it
    set_mp_mode(mp_mode);
    if (mp_mode) set_mp_config(player_count, p2_eid_start);

    // Tell our own static functions the same info
    g_arbiter_mp_mode  = mp_mode;
    g_arbiter_p2_start = mp_mode ? p2_eid_start : -1;

    pid_t hip_pid = fork();
    if (hip_pid == 0) {
        execl("./hip", "./hip", roll_str, pc_str, nullptr);
        perror("execl hip"); _exit(1);
    }
    if (hip_pid < 0) { perror("fork hip"); return 1; }

    gs->hip_pid = hip_pid;
    // All entities are ET_PLAYER now — all under hip process in MP too
    for (int i = 0; i < gs->entity_count; ++i)
        gs->entities[i].process_pid = hip_pid;

    pid_t asp_pid = -1;
    if (!mp_mode) {
        // Only launch ASP in single-player mode
        asp_pid = fork();
        if (asp_pid == 0) {
            execl("./asp", "./asp", roll_str, std::to_string(enemy_count).c_str(), nullptr);
            perror("execl asp"); _exit(1);
        }
        if (asp_pid < 0) { perror("fork asp"); return 1; }
        gs->asp_pid = asp_pid;
        for (int i = player_count; i < gs->entity_count; ++i)
            gs->entities[i].process_pid = asp_pid;
    } else {
        gs->asp_pid = -1;
    }

    register_arbiter_handlers(gs, asp_pid > 0 ? asp_pid : 0);

    DeadlockDetector dd;
    dd.start(gs);

    pthread_t render_tid;
    pthread_create(&render_tid, nullptr, render_thread_fn, gs);

    printf("[ARBITER] Game started. Roll=%u Mode=%s P1=%d %s=%d\n",
           roll_no, mp_mode ? "MP" : "SP", player_count,
           mp_mode ? "P2" : "Enemies",
           mp_mode ? p2_count : enemy_count);

    // MP win check by index range instead of enemy_count/enemies_killed
    auto mp_check_win = [&]() {
        if (!mp_mode) return;
        int p1_alive = 0, p2_alive = 0;
        for (int i = 0; i < gs->entity_count; ++i) {
            if (!gs->entities[i].active) continue;
            if (i < p2_eid_start) p1_alive++;
            else                  p2_alive++;
        }
        if (p2_alive == 0 && !gs->game_over) {
            ScopedLock lk(&gs->state_mutex);
            gs->game_over = true; gs->player_won = true;
            log_action(gs, "VICTORY! Player 1 wins — all of Player 2's heroes fallen!");
        } else if (p1_alive == 0 && !gs->game_over) {
            ScopedLock lk(&gs->state_mutex);
            gs->game_over = true; gs->player_won = false;
            log_action(gs, "Player 2 wins — all of Player 1's heroes fallen!");
        }
    };

    // In MP, dispatch_turn sends turn_grant_hip for everyone.
    // In SP, only ET_PLAYER goes to hip; ET_ENEMY goes to asp.
    auto dispatch_turn = [&](int acting, bool is_player) -> bool {
        pthread_mutex_lock(&gs->state_mutex);
        gs->current_turn_entity = acting;
        pthread_mutex_unlock(&gs->state_mutex);

        struct timespec dl;
        clock_gettime(CLOCK_REALTIME, &dl);
        dl.tv_sec += is_player ? 120 : NPC_TURN_TIMEOUT;

        if (is_player)
            sem_post(&gs->turn_grant_hip);
        else
            sem_post(&gs->turn_grant_asp);

        int rc = sem_timedwait(&gs->action_ready, &dl);

        EntityAction act{};
        pthread_mutex_lock(&gs->state_mutex);
        if (rc == 0) act = gs->pending_action;
        gs->current_turn_entity = -1;
        pthread_mutex_unlock(&gs->state_mutex);

        if (gs->game_over || g_quit_requested) return false;

        if (rc != 0) {
            act.entity_id = acting;
            act.type      = ACT_SKIP;
            if (!is_player) {
                char tmsg[ACTION_LOG_MSG_SZ];
                snprintf(tmsg, sizeof(tmsg), "[TIMEOUT] %s auto-skipped.",
                         gs->entities[acting].name);
                pthread_mutex_lock(&gs->state_mutex);
                log_action(gs, tmsg);
                pthread_mutex_unlock(&gs->state_mutex);
            }
        }
        apply_action(gs, act);
        if (mp_mode) mp_check_win();

        if (!is_player && !gs->game_over && !g_quit_requested)
            usleep(900 * 1000);

        return !gs->game_over && !g_quit_requested;
    };

    Scheduler::tick(gs);

    while (!gs->game_over && !g_quit_requested) {

        // Weapon drops only exist in single-player mode
        while (!mp_mode && gs->weapon_drop_pending.active && !gs->game_over && !g_quit_requested) {
            int picker = gs->weapon_drop_pending.killer_player_id;
            if (picker >= 0 && picker < gs->entity_count && gs->entities[picker].active) {
                dispatch_turn(picker, true);
            } else {
                pthread_mutex_lock(&gs->state_mutex);
                gs->weapon_drop_pending.active = false;
                pthread_mutex_unlock(&gs->state_mutex);
            }
        }

        if (gs->game_over || g_quit_requested) break;

        int acting = Scheduler::pick_next(gs);
        if (acting < 0) {
            // Per spec: "each second the entity's speed is added to its stamina."
            // Without this sleep the scheduler spins millions of times per second,
            // pins a CPU core, starves the render thread's mutex, and causes the
            // UI to visually freeze even though input is still technically processed.
            usleep(1000 * 1000);  // 1 real second per tick
            Scheduler::tick(gs);
            continue;
        }

        bool is_player = (gs->entities[acting].type == ET_PLAYER);
        dispatch_turn(acting, is_player);
    }

    printf("[ARBITER] Game over. %s\n", gs->player_won ? "Players win!" : "Players lose.");

    dd.stop();

    gs->game_over = true;
    // Post enough semaphores to unblock any thread that may be waiting.
    // In MP there is no ASP, but we may have up to 8 entities waiting on
    // turn_grant_hip; post generously so no thread deadlocks on exit.
    for (int i = 0; i < gs->entity_count + 2; ++i)
        sem_post(&gs->turn_grant_hip);
    sem_post(&gs->turn_grant_asp);
    sem_post(&gs->turn_grant_asp);
    sem_post(&gs->action_ready);

    kill(hip_pid, SIGTERM);
    waitpid(hip_pid, nullptr, 0);

    if (!mp_mode && asp_pid > 0) {
        kill(asp_pid, SIGTERM);
        waitpid(asp_pid, nullptr, 0);
    }

    pthread_join(render_tid, nullptr);

    shm_destroy(gs);
    printf("[ARBITER] Clean exit.\n");
    return 0;
}
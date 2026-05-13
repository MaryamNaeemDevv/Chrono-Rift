#pragma once
#include <cstdint>
#include <cstring>
#include <pthread.h>
#include <semaphore.h>

static constexpr int MAX_ENTITIES        = 16;
static constexpr int MAX_PLAYERS         = 4;
static constexpr int MAX_ENEMIES         = 9;
static constexpr int INVENTORY_SLOTS     = 20;
static constexpr int MAX_LTS_WEAPONS     = 64;
static constexpr int MAX_WEAPONS_IN_GAME = 8;
static constexpr int ACTION_LOG_LEN      = 16;
static constexpr int ACTION_LOG_MSG_SZ   = 128;

static constexpr int STAMINA_MAX_PLAYER = 100;
static constexpr int STAMINA_MAX_ENEMY  = 150;
static constexpr int STUN_DURATION_SEC  = 3;
static constexpr int ULTIMATE_PAUSE_SEC = 10;
static constexpr int NPC_TURN_TIMEOUT   = 3;
static constexpr int ENEMIES_TO_WIN     = 10;

enum WeaponID : int {
    WPN_NONE          = -1,
    WPN_SOLAR_CORE    =  0,
    WPN_LUNAR_BLADE   =  1,
    WPN_IRON_HALBERD  =  2,
    WPN_VENOM_DAGGER  =  3,
    WPN_THUNDERSTAFF  =  4,
    WPN_OBSIDIAN_AXE  =  5,
    WPN_FROSTBOW      =  6,
    WPN_SPLINTER      =  7,
    WPN_ECLIPSE_RELIC =  8,
};

struct WeaponDef {
    const char* name;
    int         slot_size;
    int         damage;
    bool        is_artifact;
};

inline const WeaponDef WEAPON_TABLE[] = {
    {"Solar Core",    10, 95, true },
    {"Lunar Blade",   10, 90, true },
    {"Iron Halberd",   7, 55, false},
    {"Venom Dagger",   4, 30, false},
    {"Thunderstaff",   6, 50, false},
    {"Obsidian Axe",   5, 45, false},
    {"Frostbow",       6, 48, false},
    {"Splinter Stick", 2, 12, false},
    {"Eclipse Relic",  5, 70, true },
};

enum EntityType { ET_PLAYER, ET_ENEMY };

enum ActionType {
    ACT_NONE,
    ACT_STRIKE,
    ACT_EXHAUST,
    ACT_USE_WEAPON,
    ACT_SWAP_IN,
    ACT_HEAL,
    ACT_SKIP,
    ACT_ULTIMATE,
    ACT_QUIT,
    ACT_PICKUP_WEAPON,
    ACT_DECLINE_PICKUP,
};

struct EntityAction {
    int        entity_id;
    ActionType type;
    int        target_id;
    int        weapon_slot;
    WeaponID   swap_in_weapon;
    WeaponID   pickup_weapon;
};

struct Inventory {
    int slots[INVENTORY_SLOTS];
    int lts[MAX_LTS_WEAPONS];
    int lts_count;

    void clear() {
        memset(slots, -1, sizeof(slots));
        memset(lts,   -1, sizeof(lts));
        lts_count = 0;
    }
};

enum ArtifactID { ART_SOLAR = 0, ART_LUNAR = 1, ART_ECLIPSE = 2, ART_COUNT = 3 };

struct ArtifactEntry {
    bool present;
    bool locked;
    int  holder_id;
};

struct ResourceTable {
    ArtifactEntry   artifacts[ART_COUNT];
    pthread_mutex_t table_mutex;
};

struct PendingDrop {
    bool     active;
    WeaponID weapon_id;
    int      killer_player_id;
};

struct EntityState {
    bool       active;
    EntityType type;
    int        id;
    char       name[32];

    int hp_max;
    int hp;
    int damage;
    int speed;
    int stamina_max;
    int stamina;

    bool stunned;

    pid_t     process_pid;
    pthread_t thread_handle;

    Inventory inventory;

    bool holds_solar;
    bool holds_lunar;
    bool holds_eclipse;

    WeaponID dropped_weapon;
};

struct GameState {
    pthread_mutex_t state_mutex;
    sem_t           action_ready;
    sem_t           turn_grant_hip;
    sem_t           turn_grant_asp;

    EntityState entities[MAX_ENTITIES];
    int         entity_count;
    int         player_count;
    int         enemy_count;
    int         enemies_killed;

    int  current_turn_entity;
    bool ultimate_active;

    ResourceTable resource_table;

    EntityAction pending_action;

    bool eclipse_introduced;
    bool game_over;
    bool player_won;

    PendingDrop weapon_drop_pending;

    char log_msgs[ACTION_LOG_LEN][ACTION_LOG_MSG_SZ];
    int  log_head;
    int  log_count;

    pid_t        arbiter_pid;
    pid_t        hip_pid;
    pid_t        asp_pid;
    unsigned int rng_seed;
};

static constexpr const char* SHM_NAME = "/chrono_rift_shm";
static constexpr size_t      SHM_SIZE = sizeof(GameState);
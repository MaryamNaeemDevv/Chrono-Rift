#pragma once
#include "game_types.h"
#include <pthread.h>
#include <unistd.h>
#include <cstdio>
#include <cstring>

struct DeadlockCtx {
    GameState*    gs;
    volatile bool stop;
};

static inline int detect_deadlock(GameState* gs) {
    pthread_mutex_lock(&gs->resource_table.table_mutex);

    int held_by[ART_COUNT];
    for (int a = 0; a < ART_COUNT; ++a)
        held_by[a] = gs->resource_table.artifacts[a].locked
                   ? gs->resource_table.artifacts[a].holder_id : -1;

    pthread_mutex_unlock(&gs->resource_table.table_mutex);

    ScopedLock lk(&gs->state_mutex);

    int solar_holder = -1, lunar_holder = -1, eclipse_holder = -1;
    for (int i = 0; i < gs->entity_count; ++i) {
        if (!gs->entities[i].active) continue;
        if (gs->entities[i].holds_solar)   solar_holder   = i;
        if (gs->entities[i].holds_lunar)   lunar_holder   = i;
        if (gs->entities[i].holds_eclipse) eclipse_holder = i;
    }

    if (solar_holder >= 0 && lunar_holder >= 0 && solar_holder != lunar_holder)
        return (solar_holder < lunar_holder) ? solar_holder : lunar_holder;

    (void)held_by;
    (void)eclipse_holder;
    return -1;
}

static inline void force_release(GameState* gs, int entity_id) {
    if (entity_id < 0 || entity_id >= gs->entity_count) return;

    char msg[ACTION_LOG_MSG_SZ];
    snprintf(msg, sizeof(msg), "[DEADLOCK] %s forced to release artifacts.",
             gs->entities[entity_id].name);

    pthread_mutex_lock(&gs->resource_table.table_mutex);
    for (int a = 0; a < ART_COUNT; ++a) {
        if (gs->resource_table.artifacts[a].holder_id == entity_id) {
            gs->resource_table.artifacts[a].locked    = false;
            gs->resource_table.artifacts[a].holder_id = -1;
        }
    }
    pthread_mutex_unlock(&gs->resource_table.table_mutex);

    {
        ScopedLock lk(&gs->state_mutex);
        gs->entities[entity_id].holds_solar   = false;
        gs->entities[entity_id].holds_lunar   = false;
        gs->entities[entity_id].holds_eclipse = false;
        log_action(gs, msg);
    }

    printf("%s\n", msg);
}

static void* deadlock_detector_thread(void* arg) {
    DeadlockCtx* ctx = static_cast<DeadlockCtx*>(arg);
    while (!ctx->stop && !ctx->gs->game_over) {
        sleep(2);
        int victim = detect_deadlock(ctx->gs);
        if (victim >= 0) force_release(ctx->gs, victim);
    }
    return nullptr;
}

struct DeadlockDetector {
    DeadlockCtx ctx;
    pthread_t   thread;
    bool        running = false;

    void start(GameState* gs) {
        ctx = {gs, false};
        running = true;
        pthread_create(&thread, nullptr, deadlock_detector_thread, &ctx);
    }

    void stop() {
        ctx.stop = true;
        if (running) {
            pthread_join(thread, nullptr);
            running = false;
        }
    }
};
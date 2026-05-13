#pragma once
#include "game_types.h"
#include <signal.h>
#include <unistd.h>
#include <cstdio>
#include <ctime>
#include <pthread.h>

static GameState*            g_gs_ptr        = nullptr;
static pid_t                 g_asp_pid       = 0;
static volatile sig_atomic_t g_quit_requested = 0;

inline void stun_handler(int, siginfo_t* si, void*) {
    int eid = si->si_value.sival_int;
    if (!g_gs_ptr || eid < 0 || eid >= MAX_ENTITIES) return;

    EntityState& e = g_gs_ptr->entities[eid];
    e.stunned = true;
    if (e.stamina >= e.stamina_max) e.stamina = 0;

    struct timespec ts = {STUN_DURATION_SEC, 0}, rem;
    while (nanosleep(&ts, &rem) < 0 && errno == EINTR) ts = rem;

    e.stunned = false;
}

inline void sigalrm_handler(int) {
    if (g_asp_pid > 0) kill(g_asp_pid, SIGCONT);
    if (g_gs_ptr) g_gs_ptr->ultimate_active = false;
}

inline void sigterm_handler(int) {
    g_quit_requested = 1;
    if (g_gs_ptr) g_gs_ptr->game_over = true;
}

inline void register_stun_handler(GameState* gs) {
    g_gs_ptr = gs;
    struct sigaction sa{};
    sa.sa_sigaction = stun_handler;
    sa.sa_flags     = SA_SIGINFO | SA_RESTART;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGUSR1, &sa, nullptr);
}

inline void register_arbiter_handlers(GameState* gs, pid_t asp_pid) {
    g_gs_ptr  = gs;
    g_asp_pid = asp_pid;

    struct sigaction sa_alrm{};
    sa_alrm.sa_handler = sigalrm_handler;
    sa_alrm.sa_flags   = SA_RESTART;
    sigemptyset(&sa_alrm.sa_mask);
    sigaction(SIGALRM, &sa_alrm, nullptr);

    struct sigaction sa_term{};
    sa_term.sa_handler = sigterm_handler;
    sa_term.sa_flags   = SA_RESTART;
    sigemptyset(&sa_term.sa_mask);
    sigaction(SIGTERM, &sa_term, nullptr);
}

inline void send_stun(GameState* gs, int entity_id) {
    if (entity_id < 0 || entity_id >= gs->entity_count) return;
    pid_t target = gs->entities[entity_id].process_pid;
    if (target <= 0) return;

    union sigval sv;
    sv.sival_int = entity_id;
    sigqueue(target, SIGUSR1, sv);

    char msg[ACTION_LOG_MSG_SZ];
    snprintf(msg, sizeof(msg), "[STUN] %s stunned for %d sec.",
             gs->entities[entity_id].name, STUN_DURATION_SEC);
    log_action(gs, msg);
}

inline void trigger_ultimate_pause(GameState* gs, pid_t asp_pid) {
    if (asp_pid <= 0) return;
    {
        ScopedLock lk(&gs->state_mutex);
        gs->ultimate_active = true;
        log_action(gs, "[ULTIMATE] ASP suspended for 10 seconds.");
    }
    kill(asp_pid, SIGSTOP);
    alarm(ULTIMATE_PAUSE_SEC);
}

inline void request_quit(pid_t arbiter_pid) {
    kill(arbiter_pid, SIGTERM);
}
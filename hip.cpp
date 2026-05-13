#include "game_types.h"
#include "shm_utils.h"
#include "signals.h"

#include <pthread.h>
#include <semaphore.h>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <csignal>
#include <cerrno>

static volatile sig_atomic_t g_hip_stop = 0;
static void hip_sigterm(int) { g_hip_stop = 1; }

int main(int argc, char* argv[]) {
    if (argc < 3) {
        fprintf(stderr, "Usage: hip <roll_number> <player_count>\n");
        return 1;
    }
    (void)argv;  // UI mode: input is handled by the render thread in arbiter

    GameState* gs = shm_open_existing();
    if (!gs) return 1;

    register_stun_handler(gs);
    signal(SIGTERM, hip_sigterm);

    printf("[HIP] Started (UI mode – input handled by render thread).\n");

    
    
    
    while (!gs->game_over && !g_hip_stop)
        sleep(1);

    shm_close(gs);
    printf("[HIP] Exiting.\n");
    return 0;
}
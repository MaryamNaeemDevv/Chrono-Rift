#pragma once
#include "game_types.h"
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <pthread.h>
#include <semaphore.h>
#include <cstdlib>
#include <cstdio>
#include <cerrno>
#include <cstring>

inline GameState* shm_create() {
    shm_unlink(SHM_NAME);

    int fd = shm_open(SHM_NAME, O_CREAT | O_RDWR, 0666);
    if (fd < 0) { perror("shm_open create"); return nullptr; }

    if (ftruncate(fd, SHM_SIZE) < 0) {
        perror("ftruncate");
        close(fd);
        return nullptr;
    }

    void* ptr = mmap(nullptr, SHM_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (ptr == MAP_FAILED) { perror("mmap create"); return nullptr; }

    GameState* gs = static_cast<GameState*>(ptr);
    memset(gs, 0, SHM_SIZE);

    pthread_mutexattr_t mattr;
    pthread_mutexattr_init(&mattr);
    pthread_mutexattr_setpshared(&mattr, PTHREAD_PROCESS_SHARED);
    pthread_mutexattr_settype(&mattr, PTHREAD_MUTEX_ERRORCHECK);
    pthread_mutex_init(&gs->state_mutex, &mattr);
    pthread_mutexattr_destroy(&mattr);

    pthread_mutexattr_t rattr;
    pthread_mutexattr_init(&rattr);
    pthread_mutexattr_setpshared(&rattr, PTHREAD_PROCESS_SHARED);
    pthread_mutex_init(&gs->resource_table.table_mutex, &rattr);
    pthread_mutexattr_destroy(&rattr);

    sem_init(&gs->action_ready,   1, 0);
    sem_init(&gs->turn_grant_hip, 1, 0);
    sem_init(&gs->turn_grant_asp, 1, 0);

    gs->resource_table.artifacts[ART_SOLAR]   = {true,  false, -1};
    gs->resource_table.artifacts[ART_LUNAR]   = {true,  false, -1};
    gs->resource_table.artifacts[ART_ECLIPSE] = {false, false, -1};

    gs->current_turn_entity = -1;
    gs->enemies_killed      = 0;
    gs->eclipse_introduced  = false;
    gs->game_over           = false;
    gs->player_won          = false;
    gs->ultimate_active     = false;
    gs->log_head            = 0;
    gs->log_count           = 0;

    return gs;
}

inline GameState* shm_open_existing() {
    int fd = shm_open(SHM_NAME, O_RDWR, 0666);
    if (fd < 0) { perror("shm_open existing"); return nullptr; }

    void* ptr = mmap(nullptr, SHM_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (ptr == MAP_FAILED) { perror("mmap existing"); return nullptr; }

    return static_cast<GameState*>(ptr);
}

inline void shm_close(GameState* gs) {
    if (gs) munmap(gs, SHM_SIZE);
}

inline void shm_destroy(GameState* gs) {
    if (!gs) return;
    pthread_mutex_destroy(&gs->state_mutex);
    pthread_mutex_destroy(&gs->resource_table.table_mutex);
    sem_destroy(&gs->action_ready);
    sem_destroy(&gs->turn_grant_hip);
    sem_destroy(&gs->turn_grant_asp);
    munmap(gs, SHM_SIZE);
    shm_unlink(SHM_NAME);
}

struct ScopedLock {
    pthread_mutex_t* m;
    explicit ScopedLock(pthread_mutex_t* mtx) : m(mtx) { pthread_mutex_lock(m); }
    ~ScopedLock() { pthread_mutex_unlock(m); }
};

inline void log_action(GameState* gs, const char* msg) {
    int idx = gs->log_head % ACTION_LOG_LEN;
    strncpy(gs->log_msgs[idx], msg, ACTION_LOG_MSG_SZ - 1);
    gs->log_msgs[idx][ACTION_LOG_MSG_SZ - 1] = '\0';
    gs->log_head = (gs->log_head + 1) % ACTION_LOG_LEN;
    if (gs->log_count < ACTION_LOG_LEN) gs->log_count++;
}
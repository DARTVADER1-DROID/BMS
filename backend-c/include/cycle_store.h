#ifndef BMS_CYCLE_STORE_H
#define BMS_CYCLE_STORE_H

#include "cycle_counter.h"

#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>

#define CYCLE_STORE_PATH_MAX 512

typedef struct {
    char directory[CYCLE_STORE_PATH_MAX];
    pthread_mutex_t lock;
    bool initialized;
} CycleStore;

bool cycle_store_init(CycleStore *store, const char *directory);
void cycle_store_destroy(CycleStore *store);
bool cycle_store_load(
    CycleStore *store,
    const char *battery_id,
    CycleCounter *counter
);
bool cycle_store_save(
    CycleStore *store,
    const char *battery_id,
    const CycleCounter *counter
);

#endif

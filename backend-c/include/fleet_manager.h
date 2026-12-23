#ifndef BMS_FLEET_MANAGER_H
#define BMS_FLEET_MANAGER_H

#include "bms.h"
#include "cycle_counter.h"
#include "cycle_store.h"

#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifndef BMS_FLEET_CAPACITY
#define BMS_FLEET_CAPACITY 32
#endif

#define BMS_FLEET_ID_MAX 36
#define BMS_FLEET_NAME_MAX 63

typedef struct {
    double voltage_min;
    double voltage_max;
    double current_min;
    double current_max;
    double temperature_min;
    double temperature_max;
    double soc_voltage_min;
    double soc_voltage_max;
    double rated_useful_life;
    double rated_capacity_ah;
    int discharge_current_sign;
    bool control_enabled;
} BmsFleetConfig;

typedef enum {
    FLEET_OK = 0,
    FLEET_ERR_INVALID,
    FLEET_ERR_NOT_FOUND,
    FLEET_ERR_DUPLICATE,
    FLEET_ERR_DUPLICATE_CREDENTIAL,
    FLEET_ERR_FULL,
    FLEET_ERR_UNAUTHORIZED,
    FLEET_ERR_TRANSITION,
    FLEET_ERR_UNSAFE,
    FLEET_ERR_DISABLED,
    FLEET_ERR_REPLAY,
    FLEET_ERR_BMS,
    FLEET_ERR_STORAGE
} FleetResult;

typedef struct {
    char id[BMS_FLEET_ID_MAX + 1];
    char name[BMS_FLEET_NAME_MAX + 1];
    unsigned char token_hash[32];
    uint64_t last_sequence;
    int64_t last_seen_unix;
    bool has_sequence;
    pthread_mutex_t telemetry_lock;
    Bms bms;
    CycleCounter cycle_counter;
    int discharge_current_sign;
    bool occupied;
} BmsFleetEntry;

typedef struct {
    pthread_rwlock_t lock;
    CycleStore cycle_store;
    BmsFleetEntry entries[BMS_FLEET_CAPACITY];
    size_t count;
    bool initialized;
} BmsFleetManager;

typedef struct {
    char id[BMS_FLEET_ID_MAX + 1];
    char name[BMS_FLEET_NAME_MAX + 1];
    BmsState state;
    bool online;
    bool safe;
    bool control_enabled;
    double voltage;
    double current;
    double temperature;
    double last_seen;
    int64_t cycle_count;
    int64_t last_seen_unix;
    double rated_capacity_ah;
    int discharge_current_sign;
    double accumulated_discharge_ah;
    double equivalent_full_cycles;
    double soc;
    double soh;
    double rul;
    char warning[96];
} BmsFleetSnapshot;

FleetResult fleet_init(BmsFleetManager *fleet);
void fleet_destroy(BmsFleetManager *fleet);

FleetResult fleet_register(
    BmsFleetManager *fleet,
    const char *id,
    const char *name,
    const char *token,
    const BmsFleetConfig *config);

FleetResult fleet_unregister(BmsFleetManager *fleet, const char *id);

FleetResult fleet_update_telemetry(
    BmsFleetManager *fleet,
    const char *id,
    const char *token,
    double voltage,
    double current,
    double temperature,
    double received_at,
    uint64_t sequence);

FleetResult fleet_reset_cycles(
    BmsFleetManager *fleet,
    const char *id,
    const char *actor);

FleetResult fleet_control(BmsFleetManager *fleet, const char *id, BmsState state);

FleetResult fleet_snapshot(
    BmsFleetManager *fleet,
    const char *id,
    BmsFleetSnapshot *snapshot);

FleetResult fleet_list(
    BmsFleetManager *fleet,
    BmsFleetSnapshot *snapshots,
    size_t capacity,
    size_t *count);

void fleet_tick(BmsFleetManager *fleet, double now);

const char *fleet_result_name(FleetResult result);

#endif

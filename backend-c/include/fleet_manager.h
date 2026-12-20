#ifndef BMS_FLEET_MANAGER_H
#define BMS_FLEET_MANAGER_H
#include "bms.h"
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifndef BMS_FLEET_CAPACITY
#define BMS_FLEET_CAPACITY 32
#endif
#define BMS_FLEET_ID_MAX 36
#define BMS_FLEET_NAME_MAX 63
typedef struct { double voltage_min,voltage_max,current_min,current_max,temperature_min,temperature_max,soc_voltage_min,soc_voltage_max,rated_useful_life; bool control_enabled; } BmsFleetConfig;
typedef enum { FLEET_OK=0,FLEET_ERR_INVALID,FLEET_ERR_NOT_FOUND,FLEET_ERR_DUPLICATE,FLEET_ERR_DUPLICATE_CREDENTIAL,FLEET_ERR_FULL,FLEET_ERR_UNAUTHORIZED,FLEET_ERR_TRANSITION,FLEET_ERR_UNSAFE,FLEET_ERR_DISABLED,FLEET_ERR_REPLAY,FLEET_ERR_BMS } FleetResult;
typedef struct { char id[BMS_FLEET_ID_MAX+1],name[BMS_FLEET_NAME_MAX+1]; unsigned char token_hash[32]; uint64_t last_sequence; bool has_sequence; pthread_mutex_t telemetry_lock; Bms bms; bool occupied; } BmsFleetEntry;
typedef struct { pthread_rwlock_t lock; BmsFleetEntry entries[BMS_FLEET_CAPACITY]; size_t count; bool initialized; } BmsFleetManager;
typedef struct { char id[BMS_FLEET_ID_MAX+1],name[BMS_FLEET_NAME_MAX+1]; BmsState state; bool online,safe,control_enabled; double voltage,current,temperature,last_seen; int64_t cycle_count; } BmsFleetSnapshot;
FleetResult fleet_init(BmsFleetManager *);
void fleet_destroy(BmsFleetManager *);
FleetResult fleet_register(BmsFleetManager *,const char *,const char *,const char *,const BmsFleetConfig *);
FleetResult fleet_unregister(BmsFleetManager *,const char *);
FleetResult fleet_update_telemetry(BmsFleetManager *,const char *,const char *,double,double,double,double,uint64_t);
FleetResult fleet_control(BmsFleetManager *,const char *,BmsState);
FleetResult fleet_snapshot(BmsFleetManager *,const char *,BmsFleetSnapshot *);
FleetResult fleet_list(BmsFleetManager *,BmsFleetSnapshot *,size_t,size_t *);
void fleet_tick(BmsFleetManager *,double);
const char *fleet_result_name(FleetResult);
#endif

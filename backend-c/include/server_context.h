#ifndef BMS_SERVER_CONTEXT_H
#define BMS_SERVER_CONTEXT_H

#include "bms.h"
#include "fleet_manager.h"

typedef struct {
    Bms *bms;
    BmsFleetManager *fleet;
    const char *device_token;
    const char *auth_username;
    const char *cors_origin;
} BmsServerContext;

#endif

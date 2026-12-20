#ifndef BMS_FLEET_ROUTES_H
#define BMS_FLEET_ROUTES_H
#include "server_context.h"
#include <microhttpd.h>
enum MHD_Result fleet_routes_handle(const BmsServerContext *,struct MHD_Connection *,const char *,const char *,const char *);
#endif

#include "fleet_routes.h"

#include "auth.h"
#include "fleet_manager.h"
#include "http_response.h"

#include <cjson/cJSON.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static enum MHD_Result send_error(
    const BmsServerContext *context,
    struct MHD_Connection *connection,
    unsigned int status,
    const char *message)
{
    cJSON *json = http_create_json_object();
    cJSON_AddStringToObject(json, "error", message);

    enum MHD_Result result =
        http_send_json_response(context, connection, status, json);
    cJSON_Delete(json);
    return result;
}

static bool get_string(cJSON *json, const char *key, const char **value)
{
    cJSON *item = cJSON_GetObjectItemCaseSensitive(json, key);
    if (!cJSON_IsString(item) || item->valuestring == NULL ||
        item->valuestring[0] == '\0') {
        return false;
    }

    *value = item->valuestring;
    return true;
}

static bool get_number(cJSON *json, const char *key, double *value)
{
    cJSON *item = cJSON_GetObjectItemCaseSensitive(json, key);
    if (!cJSON_IsNumber(item)) {
        return false;
    }

    *value = item->valuedouble;
    return true;
}

static void add_snapshot(cJSON *json, const BmsFleetSnapshot *snapshot)
{
    cJSON_AddStringToObject(json, "id", snapshot->id);
    cJSON_AddStringToObject(json, "name", snapshot->name);
    cJSON_AddStringToObject(json, "state", bms_state_name(snapshot->state));
    cJSON_AddBoolToObject(json, "online", snapshot->online);
    cJSON_AddBoolToObject(json, "safe", snapshot->safe);
    cJSON_AddBoolToObject(json, "control_enabled", snapshot->control_enabled);
    cJSON_AddNumberToObject(json, "voltage", snapshot->voltage);
    cJSON_AddNumberToObject(json, "current", snapshot->current);
    cJSON_AddNumberToObject(json, "temperature", snapshot->temperature);
    cJSON_AddNumberToObject(json, "last_seen", snapshot->last_seen);
    cJSON_AddNumberToObject(json, "last_seen_unix", (double)snapshot->last_seen_unix);
    cJSON_AddNumberToObject(json, "cycle_count", (double)snapshot->cycle_count);
    cJSON_AddNumberToObject(json, "rated_capacity_ah", snapshot->rated_capacity_ah);
    cJSON_AddNumberToObject(json, "discharge_current_sign", (double)snapshot->discharge_current_sign);
    cJSON_AddNumberToObject(json, "accumulated_discharge_ah", snapshot->accumulated_discharge_ah);
    cJSON_AddNumberToObject(json, "equivalent_full_cycles", snapshot->equivalent_full_cycles);
    if (isfinite(snapshot->soc)) cJSON_AddNumberToObject(json, "soc", snapshot->soc);
    else cJSON_AddNullToObject(json, "soc");
    if (isfinite(snapshot->soh)) cJSON_AddNumberToObject(json, "soh", snapshot->soh);
    else cJSON_AddNullToObject(json, "soh");
    if (isfinite(snapshot->rul)) cJSON_AddNumberToObject(json, "rul", snapshot->rul);
    else cJSON_AddNullToObject(json, "rul");
    cJSON_AddStringToObject(json, "warning", snapshot->warning);
}

static enum MHD_Result handle_register(
    const BmsServerContext *context,
    struct MHD_Connection *connection,
    const char *body)
{
    cJSON *json = cJSON_Parse(body != NULL ? body : "");
    const char *id = NULL;
    const char *name = NULL;
    const char *token = NULL;
    BmsFleetConfig config;
    double discharge_current_sign = 0.0;

    bool valid =
        json != NULL &&
        get_string(json, "id", &id) &&
        get_string(json, "name", &name) &&
        get_string(json, "device_token", &token) &&
        get_number(json, "voltage_min", &config.voltage_min) &&
        get_number(json, "voltage_max", &config.voltage_max) &&
        get_number(json, "current_min", &config.current_min) &&
        get_number(json, "current_max", &config.current_max) &&
        get_number(json, "temperature_min", &config.temperature_min) &&
        get_number(json, "temperature_max", &config.temperature_max) &&
        get_number(json, "soc_voltage_min", &config.soc_voltage_min) &&
        get_number(json, "soc_voltage_max", &config.soc_voltage_max) &&
        get_number(json, "rated_useful_life", &config.rated_useful_life) &&
        get_number(json, "rated_capacity_ah", &config.rated_capacity_ah) &&
        get_number(json, "discharge_current_sign", &discharge_current_sign);

    if (discharge_current_sign != 1.0 && discharge_current_sign != -1.0) {
        valid = false;
    }
    config.discharge_current_sign = (int)discharge_current_sign;

    cJSON *control_enabled =
        json != NULL ? cJSON_GetObjectItemCaseSensitive(json, "control_enabled") : NULL;
    if (control_enabled != NULL && !cJSON_IsBool(control_enabled)) {
        valid = false;
    }
    config.control_enabled = cJSON_IsTrue(control_enabled);

    FleetResult result = valid
                             ? fleet_register(context->fleet, id, name, token, &config)
                             : FLEET_ERR_INVALID;
    cJSON_Delete(json);

    if (result != FLEET_OK) {
        unsigned int status =
            (result == FLEET_ERR_DUPLICATE ||
             result == FLEET_ERR_DUPLICATE_CREDENTIAL)
                ? 409
                : result == FLEET_ERR_FULL ? 507
                : result == FLEET_ERR_STORAGE ? 500 : 400;
        return send_error(context, connection, status, fleet_result_name(result));
    }

    return send_error(context, connection, 201, "battery_registered");
}

static enum MHD_Result handle_list(
    const BmsServerContext *context,
    struct MHD_Connection *connection)
{
    BmsFleetSnapshot snapshots[BMS_FLEET_CAPACITY];
    size_t count = 0;

    FleetResult result =
        fleet_list(context->fleet, snapshots, BMS_FLEET_CAPACITY, &count);
    if (result != FLEET_OK) {
        return send_error(context, connection, 500, fleet_result_name(result));
    }

    cJSON *json = http_create_json_object();
    cJSON *batteries = cJSON_AddArrayToObject(json, "batteries");

    for (size_t i = 0; i < count; ++i) {
        cJSON *battery = cJSON_CreateObject();
        add_snapshot(battery, &snapshots[i]);
        cJSON_AddItemToArray(batteries, battery);
    }

    cJSON_AddNumberToObject(json, "count", (double)count);
    enum MHD_Result response =
        http_send_json_response(context, connection, 200, json);
    cJSON_Delete(json);
    return response;
}

static enum MHD_Result handle_telemetry(
    const BmsServerContext *context,
    struct MHD_Connection *connection,
    const char *id,
    const char *body)
{
    cJSON *json = cJSON_Parse(body != NULL ? body : "");
    double voltage = 0;
    double current = 0;
    double temperature = 0;
    double sequence_number = 0;

    bool valid =
        json != NULL &&
        get_number(json, "voltage", &voltage) &&
        get_number(json, "current", &current) &&
        get_number(json, "temperature", &temperature) &&
        get_number(json, "sequence", &sequence_number) &&
        sequence_number >= 0 &&
        sequence_number <= 9007199254740991.0 &&
        floor(sequence_number) == sequence_number;
    cJSON_Delete(json);

    if (!valid) {
        return send_error(context, connection, 400, "invalid_telemetry");
    }

    const char *authorization =
        MHD_lookup_connection_value(connection, MHD_HEADER_KIND, "Authorization");
    if (authorization == NULL || strncmp(authorization, "Bearer ", 7) != 0) {
        return send_error(context, connection, 401, "unauthorized_device");
    }

    FleetResult result = fleet_update_telemetry(
        context->fleet,
        id,
        authorization + 7,
        voltage,
        current,
        temperature,
        http_monotonic_time_seconds(),
        (uint64_t)sequence_number);

    if (result == FLEET_OK) {
        return send_error(context, connection, 200, "telemetry_updated");
    }

    unsigned int status = result == FLEET_ERR_UNAUTHORIZED
                              ? 401
                              : result == FLEET_ERR_NOT_FOUND
                                    ? 404
                                    : result == FLEET_ERR_REPLAY ? 409
                                    : result == FLEET_ERR_STORAGE ? 500 : 400;
    return send_error(context, connection, status, fleet_result_name(result));
}

static enum MHD_Result handle_control(
    const BmsServerContext *context,
    struct MHD_Connection *connection,
    const char *id,
    const char *action)
{
    BmsState state = strcmp(action, "charge") == 0
                         ? BMS_CHARGING
                         : strcmp(action, "discharge") == 0 ? BMS_DISCHARGING : BMS_IDLE;

    FleetResult result = fleet_control(context->fleet, id, state);
    if (result == FLEET_OK) {
        return send_error(context, connection, 200, "command_accepted");
    }

    unsigned int status = result == FLEET_ERR_NOT_FOUND ? 404 : 409;
    return send_error(context, connection, status, fleet_result_name(result));
}

enum MHD_Result fleet_routes_handle(
    const BmsServerContext *context,
    struct MHD_Connection *connection,
    const char *url,
    const char *method,
    const char *body)
{
    const char *base = "/api/fleet/batteries";
    size_t base_length = strlen(base);

    if (context->fleet == NULL) {
        return send_error(context, connection, 503, "fleet_unavailable");
    }

    bool state_changing =
        strcmp(method, MHD_HTTP_METHOD_POST) == 0 ||
        strcmp(method, MHD_HTTP_METHOD_PUT) == 0 ||
        strcmp(method, MHD_HTTP_METHOD_PATCH) == 0 ||
        strcmp(method, MHD_HTTP_METHOD_DELETE) == 0;
    bool device_telemetry = strcmp(method, MHD_HTTP_METHOD_POST) == 0
        && strstr(url, "/telemetry") != NULL;
    if (state_changing && !device_telemetry && !auth_validate_csrf(connection)) {
        return send_error(context, connection, 403, "csrf_failed");
    }

    if (strcmp(url, base) == 0) {
        if (strcmp(method, MHD_HTTP_METHOD_GET) == 0) {
            return handle_list(context, connection);
        }
        if (strcmp(method, MHD_HTTP_METHOD_POST) == 0) {
            return handle_register(context, connection, body);
        }
        return send_error(context, connection, 405, "method_not_allowed");
    }

    if (strncmp(url, base, base_length) != 0 || url[base_length] != '/') {
        return send_error(context, connection, 404, "not_found");
    }

    const char *tail = url + base_length + 1;
    const char *separator = strchr(tail, '/');
    size_t id_length =
        separator != NULL ? (size_t)(separator - tail) : strlen(tail);

    if (id_length == 0 || id_length > BMS_FLEET_ID_MAX) {
        return send_error(context, connection, 400, "invalid_battery_id");
    }

    char id[BMS_FLEET_ID_MAX + 1];
    memcpy(id, tail, id_length);
    id[id_length] = '\0';

    if (separator == NULL) {
        if (strcmp(method, MHD_HTTP_METHOD_DELETE) == 0) {
            FleetResult result = fleet_unregister(context->fleet, id);
            if (result == FLEET_OK) {
                return send_error(context, connection, 200, "battery_removed");
            }

            unsigned int status = result == FLEET_ERR_NOT_FOUND ? 404 : 400;
            return send_error(context, connection, status, fleet_result_name(result));
        }

        if (strcmp(method, MHD_HTTP_METHOD_GET) == 0) {
            BmsFleetSnapshot snapshot;
            FleetResult result = fleet_snapshot(context->fleet, id, &snapshot);
            if (result != FLEET_OK) {
                return send_error(context, connection, 404, fleet_result_name(result));
            }

            cJSON *json = http_create_json_object();
            add_snapshot(json, &snapshot);
            enum MHD_Result response =
                http_send_json_response(context, connection, 200, json);
            cJSON_Delete(json);
            return response;
        }

        return send_error(context, connection, 405, "method_not_allowed");
    }

    const char *action = separator + 1;
    if (strcmp(action, "telemetry") == 0 &&
        strcmp(method, MHD_HTTP_METHOD_POST) == 0) {
        return handle_telemetry(context, connection, id, body);
    }

    if (strcmp(action, "cycles/reset") == 0) {
        char username[129];
        const char *admin_username = getenv("BMS_ADMIN_USERNAME");

        if (strcmp(method, MHD_HTTP_METHOD_POST) != 0) {
            return send_error(context, connection, 405, "method_not_allowed");
        }
        if (admin_username == NULL || admin_username[0] == '\0'
            || !auth_read_session(connection, username, sizeof(username))
            || strcmp(username, admin_username) != 0) {
            return send_error(context, connection, 403, "admin_required");
        }

        FleetResult result = fleet_reset_cycles(context->fleet, id, username);
        if (result == FLEET_OK) {
            return send_error(context, connection, 200, "cycle_count_reset");
        }
        unsigned int status = result == FLEET_ERR_NOT_FOUND ? 404
            : result == FLEET_ERR_STORAGE ? 500 : 400;
        return send_error(context, connection, status, fleet_result_name(result));
    }

    if (strcmp(action, "charge") == 0 ||
        strcmp(action, "discharge") == 0 ||
        strcmp(action, "stop") == 0) {
        if (strcmp(method, MHD_HTTP_METHOD_POST) != 0) {
            return send_error(context, connection, 405, "method_not_allowed");
        }
        return handle_control(context, connection, id, action);
    }

    return send_error(context, connection, 404, "not_found");
}

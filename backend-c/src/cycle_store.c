#define _POSIX_C_SOURCE 200809L

#include "cycle_store.h"

#include <cjson/cJSON.h>

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

static bool valid_battery_id(const char *id)
{
    size_t length;

    if (id == NULL) return false;
    length = strlen(id);
    if (length == 0U || length > 36U) return false;

    for (size_t index = 0U; index < length; ++index) {
        const unsigned char character = (unsigned char)id[index];
        if (!((character >= 'a' && character <= 'z')
              || (character >= 'A' && character <= 'Z')
              || (character >= '0' && character <= '9')
              || character == '-' || character == '_' || character == '.')) {
            return false;
        }
    }
    return true;
}

static bool make_path(
    const CycleStore *store,
    const char *battery_id,
    char *output,
    size_t output_size)
{
    int length;

    if (store == NULL || !store->initialized
        || !valid_battery_id(battery_id) || output == NULL) {
        return false;
    }

    length = snprintf(
        output, output_size, "%s/cycle-%s.json",
        store->directory, battery_id);
    return length >= 0 && (size_t)length < output_size;
}

bool cycle_store_init(CycleStore *store, const char *directory)
{
    struct stat status;
    const char *selected_directory =
        directory != NULL && directory[0] != '\0' ? directory : "./data";
    size_t length;

    if (store == NULL) return false;
    length = strlen(selected_directory);
    if (length == 0U || length >= sizeof(store->directory)) return false;

    memset(store, 0, sizeof(*store));
    memcpy(store->directory, selected_directory, length + 1U);

    if (stat(store->directory, &status) != 0) {
        if (errno != ENOENT || mkdir(store->directory, 0700) != 0) {
            return false;
        }
    } else if (!S_ISDIR(status.st_mode)) {
        return false;
    }

    if (pthread_mutex_init(&store->lock, NULL) != 0) return false;
    store->initialized = true;
    return true;
}

void cycle_store_destroy(CycleStore *store)
{
    if (store == NULL || !store->initialized) return;
    store->initialized = false;
    pthread_mutex_destroy(&store->lock);
    memset(store->directory, 0, sizeof(store->directory));
}

bool cycle_store_load(
    CycleStore *store,
    const char *battery_id,
    CycleCounter *counter,
    int discharge_current_sign)
{
    char path[CYCLE_STORE_PATH_MAX + 64];
    char buffer[4097];
    FILE *file;
    size_t bytes_read;
    cJSON *document = NULL;
    cJSON *schema_item;
    cJSON *id_item;
    cJSON *capacity_item;
    cJSON *completed_item;
    cJSON *accumulated_item;
    cJSON *rejected_item;
    cJSON *sign_item;
    CycleCounter candidate;
    bool success = false;

    if (store == NULL || !store->initialized || counter == NULL
        || (discharge_current_sign != 1 && discharge_current_sign != -1)
        || !make_path(store, battery_id, path, sizeof(path))) {
        return false;
    }

    pthread_mutex_lock(&store->lock);
    file = fopen(path, "rb");
    if (file == NULL) {
        pthread_mutex_unlock(&store->lock);
        return errno == ENOENT;
    }

    bytes_read = fread(buffer, 1U, sizeof(buffer) - 1U, file);
    if (ferror(file) != 0 || fgetc(file) != EOF) {
        fclose(file);
        pthread_mutex_unlock(&store->lock);
        return false;
    }
    buffer[bytes_read] = '\0';
    fclose(file);

    document = cJSON_ParseWithLength(buffer, bytes_read);
    if (document == NULL || !cJSON_IsObject(document)) goto cleanup;

    schema_item = cJSON_GetObjectItemCaseSensitive(document, "schema_version");
    id_item = cJSON_GetObjectItemCaseSensitive(document, "battery_id");
    capacity_item = cJSON_GetObjectItemCaseSensitive(document, "rated_capacity_ah");
    completed_item = cJSON_GetObjectItemCaseSensitive(document, "completed_cycles");
    accumulated_item = cJSON_GetObjectItemCaseSensitive(document, "accumulated_discharge_ah");
    rejected_item = cJSON_GetObjectItemCaseSensitive(document, "rejected_samples");
    sign_item = cJSON_GetObjectItemCaseSensitive(document, "discharge_current_sign");

    if (!cJSON_IsNumber(schema_item) || schema_item->valuedouble != 2.0
        || !cJSON_IsString(id_item) || strcmp(id_item->valuestring, battery_id) != 0
        || !cJSON_IsNumber(capacity_item) || !cJSON_IsNumber(completed_item)
        || !cJSON_IsNumber(accumulated_item)
        || !cJSON_IsNumber(rejected_item)
        || !cJSON_IsNumber(sign_item)
        || sign_item->valuedouble != (double)discharge_current_sign
        || completed_item->valuedouble < 0.0
        || completed_item->valuedouble > 1000000000.0
        || floor(completed_item->valuedouble) != completed_item->valuedouble
        || rejected_item->valuedouble < 0.0
        || rejected_item->valuedouble > 9007199254740991.0
        || floor(rejected_item->valuedouble) != rejected_item->valuedouble) {
        goto cleanup;
    }

    if (!cycle_counter_init(
            &candidate,
            capacity_item->valuedouble,
            (uint64_t)completed_item->valuedouble,
            accumulated_item->valuedouble)) {
        goto cleanup;
    }

    candidate.rejected_samples = (uint64_t)rejected_item->valuedouble;
    *counter = candidate;
    success = true;

cleanup:
    cJSON_Delete(document);
    pthread_mutex_unlock(&store->lock);
    return success;
}

bool cycle_store_save(
    CycleStore *store,
    const char *battery_id,
    const CycleCounter *counter,
    int discharge_current_sign)
{
    char path[CYCLE_STORE_PATH_MAX + 64];
    char temporary_path[CYCLE_STORE_PATH_MAX + 96];
    cJSON *document = NULL;
    char *serialized = NULL;
    int descriptor = -1;
    FILE *file = NULL;
    bool success = false;
    int path_length;

    if (store == NULL || !store->initialized || counter == NULL
        || !valid_battery_id(battery_id)
        || (discharge_current_sign != 1 && discharge_current_sign != -1)
        || !isfinite(counter->rated_capacity_ah)
        || counter->rated_capacity_ah <= 0.0
        || !isfinite(counter->accumulated_discharge_ah)
        || counter->accumulated_discharge_ah < 0.0
        || counter->accumulated_discharge_ah >= counter->rated_capacity_ah
        || counter->completed_cycles > 1000000000ULL
        || !make_path(store, battery_id, path, sizeof(path))) {
        return false;
    }

    pthread_mutex_lock(&store->lock);
    document = cJSON_CreateObject();
    if (document == NULL) goto cleanup;

    cJSON_AddNumberToObject(document, "schema_version", 2);
    cJSON_AddStringToObject(document, "battery_id", battery_id);
    cJSON_AddNumberToObject(document, "rated_capacity_ah", counter->rated_capacity_ah);
    cJSON_AddNumberToObject(document, "discharge_current_sign", (double)discharge_current_sign);
    cJSON_AddNumberToObject(document, "completed_cycles", (double)counter->completed_cycles);
    cJSON_AddNumberToObject(document, "accumulated_discharge_ah", counter->accumulated_discharge_ah);
    cJSON_AddNumberToObject(document, "rejected_samples", (double)counter->rejected_samples);

    serialized = cJSON_PrintUnformatted(document);
    if (serialized == NULL) goto cleanup;

    path_length = snprintf(
        temporary_path, sizeof(temporary_path), "%s.tmp.%ld",
        path, (long)getpid());
    if (path_length < 0 || (size_t)path_length >= sizeof(temporary_path)) goto cleanup;

    descriptor = open(temporary_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (descriptor < 0) goto cleanup;
    file = fdopen(descriptor, "wb");
    if (file == NULL) {
        close(descriptor);
        descriptor = -1;
        goto cleanup;
    }
    descriptor = -1;

    if (fwrite(serialized, 1U, strlen(serialized), file) != strlen(serialized)
        || fflush(file) != 0
        || fsync(fileno(file)) != 0) {
        fclose(file);
        file = NULL;
        unlink(temporary_path);
        goto cleanup;
    }
    if (fclose(file) != 0) {
        file = NULL;
        unlink(temporary_path);
        goto cleanup;
    }
    file = NULL;

    if (rename(temporary_path, path) != 0) {
        unlink(temporary_path);
        goto cleanup;
    }
    success = true;

cleanup:
    if (file != NULL) fclose(file);
    if (descriptor >= 0) close(descriptor);
    free(serialized);
    cJSON_Delete(document);
    pthread_mutex_unlock(&store->lock);
    return success;
}

bool cycle_store_append_reset_audit(
    CycleStore *store,
    const char *battery_id,
    const char *actor,
    const char *result,
    uint64_t previous_cycles,
    double previous_discharge_ah,
    double rated_capacity_ah)
{
    char path[CYCLE_STORE_PATH_MAX + 32];
    cJSON *document = NULL;
    char *serialized = NULL;
    int descriptor = -1;
    bool success = false;
    size_t length;
    size_t written = 0U;

    if (store == NULL || !store->initialized
        || !valid_battery_id(battery_id)
        || actor == NULL || actor[0] == '\\0'
        || strlen(actor) > 128U
        || result == NULL || result[0] == '\\0'
        || strlen(result) > 32U
        || !isfinite(previous_discharge_ah) || previous_discharge_ah < 0.0
        || !isfinite(rated_capacity_ah) || rated_capacity_ah <= 0.0) {
        return false;
    }

    for (const unsigned char *cursor = (const unsigned char *)actor;
         *cursor != 0U; ++cursor) {
        if (*cursor < 32U || *cursor == 127U) return false;
    }

    const int audit_path_length = snprintf(
        path, sizeof(path), "%s/cycle-audit.jsonl", store->directory);
    if (audit_path_length < 0 || (size_t)audit_path_length >= sizeof(path)) {
        return false;
    }

    pthread_mutex_lock(&store->lock);
    document = cJSON_CreateObject();
    if (document == NULL) goto cleanup;

    const time_t audit_time = time(NULL);
    cJSON_AddNumberToObject(
        document, "timestamp_unix",
        audit_time == (time_t)-1 ? 0.0 : (double)audit_time);
    cJSON_AddStringToObject(document, "battery_id", battery_id);
    cJSON_AddStringToObject(document, "actor", actor);
    cJSON_AddStringToObject(document, "action", "cycle_count_reset");
    cJSON_AddStringToObject(document, "result", result);
    cJSON_AddNumberToObject(document, "previous_completed_cycles", (double)previous_cycles);
    cJSON_AddNumberToObject(document, "previous_discharge_ah", previous_discharge_ah);
    cJSON_AddNumberToObject(document, "rated_capacity_ah", rated_capacity_ah);

    serialized = cJSON_PrintUnformatted(document);
    if (serialized == NULL) goto cleanup;
    length = strlen(serialized);

    descriptor = open(path, O_WRONLY | O_CREAT | O_APPEND, 0600);
    if (descriptor < 0) goto cleanup;

    while (written < length + 1U) {
        const char *source = written < length ? serialized + written : "\\n";
        const size_t remaining = written < length ? length - written : 1U;
        const ssize_t count = write(descriptor, source, remaining);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) goto cleanup;
        written += (size_t)count;
    }

    if (fsync(descriptor) != 0) goto cleanup;
    success = true;

cleanup:
    if (descriptor >= 0) close(descriptor);
    free(serialized);
    cJSON_Delete(document);
    pthread_mutex_unlock(&store->lock);
    return success;
}

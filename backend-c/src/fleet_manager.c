#define _POSIX_C_SOURCE 200809L

#define BMS_CYCLE_MAX_SAMPLE_GAP_SECONDS 7.0

#include "fleet_manager.h"

#include <math.h>
#include <stdlib.h>
#include <time.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <string.h>
#include <stdio.h>

static bool text_valid(const char *value, size_t max_length, bool allow_spaces)
{
    if (value == NULL) {
        return false;
    }

    size_t length = strlen(value);
    if (length == 0 || length > max_length) {
        return false;
    }

    for (size_t i = 0; i < length; ++i) {
        unsigned char ch = (unsigned char)value[i];
        bool is_alphanumeric =
            (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
            (ch >= '0' && ch <= '9');
        bool is_allowed_punctuation =
            ch == '-' || ch == '_' || ch == '.';

        if (ch < 32 || ch == 127 ||
            (!allow_spaces && !is_alphanumeric && !is_allowed_punctuation)) {
            return false;
        }
    }

    return true;
}

static bool config_valid(const BmsFleetConfig *config)
{
    return config != NULL &&
           isfinite(config->voltage_min) &&
           isfinite(config->voltage_max) &&
           isfinite(config->current_min) &&
           isfinite(config->current_max) &&
           isfinite(config->temperature_min) &&
           isfinite(config->temperature_max) &&
           isfinite(config->soc_voltage_min) &&
           isfinite(config->soc_voltage_max) &&
           isfinite(config->rated_useful_life) &&
           isfinite(config->rated_capacity_ah) &&
           config->rated_capacity_ah > 0.0 &&
           config->rated_capacity_ah <= 1000000.0 &&
           (config->discharge_current_sign == 1 || config->discharge_current_sign == -1) &&
           config->voltage_min < config->voltage_max &&
           config->current_min < config->current_max &&
           config->temperature_min < config->temperature_max &&
           config->soc_voltage_min < config->soc_voltage_max &&
           config->rated_useful_life >= 0 &&
           config->voltage_min >= -1000 &&
           config->voltage_max <= 1000 &&
           config->current_min >= -10000 &&
           config->current_max <= 10000 &&
           config->temperature_min >= -200 &&
           config->temperature_max <= 300 &&
           config->soc_voltage_min >= -1000 &&
           config->soc_voltage_max <= 1000;
}

static bool digest_token(const char *token, unsigned char digest[32])
{
    unsigned int digest_length = 0;

    return text_valid(token, 256, false) &&
           strlen(token) >= 32 &&
           EVP_Digest(
               token,
               strlen(token),
               digest,
               &digest_length,
               EVP_sha256(),
               NULL) == 1 &&
           digest_length == 32;
}

static BmsFleetEntry *find_entry(BmsFleetManager *fleet, const char *id)
{
    for (size_t i = 0; i < BMS_FLEET_CAPACITY; ++i) {
        BmsFleetEntry *entry = &fleet->entries[i];
        if (entry->occupied && strcmp(entry->id, id) == 0) {
            return entry;
        }
    }

    return NULL;
}

static void make_snapshot(BmsFleetEntry *entry, BmsFleetSnapshot *snapshot)
{
    memset(snapshot, 0, sizeof(*snapshot));
    memcpy(snapshot->id, entry->id, sizeof(snapshot->id));
    memcpy(snapshot->name, entry->name, sizeof(snapshot->name));

    pthread_mutex_lock(&entry->bms.lock);
    snapshot->state = entry->bms.state;
    snapshot->online = entry->bms.hardware_connected;
    snapshot->control_enabled = entry->bms.control_enabled;
    snapshot->voltage = entry->bms.voltage;
    snapshot->current = entry->bms.current;
    snapshot->temperature = entry->bms.temperature;
    snapshot->last_seen = entry->bms.last_seen;
    (void)snprintf(snapshot->warning, sizeof(snapshot->warning), "%s", entry->bms.warning);
    pthread_mutex_unlock(&entry->bms.lock);

    pthread_mutex_lock(&entry->telemetry_lock);
    snapshot->cycle_count = (int64_t)entry->cycle_counter.completed_cycles;
    snapshot->last_seen_unix = entry->last_seen_unix;
    snapshot->rated_capacity_ah = entry->cycle_counter.rated_capacity_ah;
    snapshot->discharge_current_sign = entry->discharge_current_sign;
    snapshot->accumulated_discharge_ah = entry->cycle_counter.accumulated_discharge_ah;
    (void)cycle_counter_equivalent_full_cycles(
        &entry->cycle_counter, &snapshot->equivalent_full_cycles);
    pthread_mutex_unlock(&entry->telemetry_lock);

    snapshot->safe = bms_is_safe(&entry->bms);
    snapshot->soc = bms_soc(&entry->bms);
    snapshot->soh = bms_soh(&entry->bms);
    snapshot->rul = bms_rul(&entry->bms);
}

FleetResult fleet_init(BmsFleetManager *fleet)
{
    if (fleet == NULL) {
        return FLEET_ERR_INVALID;
    }

    memset(fleet, 0, sizeof(*fleet));
    if (pthread_rwlock_init(&fleet->lock, NULL) != 0) {
        return FLEET_ERR_INVALID;
    }
    if (!cycle_store_init(&fleet->cycle_store, getenv("BMS_DATA_DIR"))) {
        pthread_rwlock_destroy(&fleet->lock);
        return FLEET_ERR_STORAGE;
    }

    fleet->initialized = true;
    return FLEET_OK;
}

void fleet_destroy(BmsFleetManager *fleet)
{
    if (fleet == NULL || !fleet->initialized) {
        return;
    }

    pthread_rwlock_wrlock(&fleet->lock);
    for (size_t i = 0; i < BMS_FLEET_CAPACITY; ++i) {
        BmsFleetEntry *entry = &fleet->entries[i];
        if (!entry->occupied) {
            continue;
        }

        bms_destroy(&entry->bms);
        pthread_mutex_destroy(&entry->telemetry_lock);
        OPENSSL_cleanse(entry, sizeof(*entry));
    }

    fleet->count = 0;
    fleet->initialized = false;
    pthread_rwlock_unlock(&fleet->lock);
    pthread_rwlock_destroy(&fleet->lock);
    cycle_store_destroy(&fleet->cycle_store);
}

FleetResult fleet_register(
    BmsFleetManager *fleet,
    const char *id,
    const char *name,
    const char *token,
    const BmsFleetConfig *config)
{
    unsigned char digest[32] = {0};

    if (fleet == NULL || !fleet->initialized ||
        !text_valid(id, BMS_FLEET_ID_MAX, false) ||
        !text_valid(name, BMS_FLEET_NAME_MAX, true) ||
        !digest_token(token, digest) ||
        !config_valid(config)) {
        OPENSSL_cleanse(digest, sizeof(digest));
        return FLEET_ERR_INVALID;
    }

    pthread_rwlock_wrlock(&fleet->lock);

    if (find_entry(fleet, id) != NULL) {
        pthread_rwlock_unlock(&fleet->lock);
        OPENSSL_cleanse(digest, sizeof(digest));
        return FLEET_ERR_DUPLICATE;
    }

    for (size_t i = 0; i < BMS_FLEET_CAPACITY; ++i) {
        BmsFleetEntry *entry = &fleet->entries[i];
        if (entry->occupied &&
            CRYPTO_memcmp(digest, entry->token_hash, sizeof(digest)) == 0) {
            pthread_rwlock_unlock(&fleet->lock);
            OPENSSL_cleanse(digest, sizeof(digest));
            return FLEET_ERR_DUPLICATE_CREDENTIAL;
        }
    }

    BmsFleetEntry *entry = NULL;
    for (size_t i = 0; i < BMS_FLEET_CAPACITY; ++i) {
        if (!fleet->entries[i].occupied) {
            entry = &fleet->entries[i];
            break;
        }
    }

    if (entry == NULL) {
        pthread_rwlock_unlock(&fleet->lock);
        OPENSSL_cleanse(digest, sizeof(digest));
        return FLEET_ERR_FULL;
    }

    memset(entry, 0, sizeof(*entry));
    memcpy(entry->id, id, strlen(id) + 1);
    memcpy(entry->name, name, strlen(name) + 1);
    memcpy(entry->token_hash, digest, sizeof(digest));

    if (pthread_mutex_init(&entry->telemetry_lock, NULL) != 0) {
        OPENSSL_cleanse(entry, sizeof(*entry));
        pthread_rwlock_unlock(&fleet->lock);
        OPENSSL_cleanse(digest, sizeof(digest));
        return FLEET_ERR_INVALID;
    }

    if (!cycle_counter_init(&entry->cycle_counter, config->rated_capacity_ah, 0U, 0.0)) {
        pthread_mutex_destroy(&entry->telemetry_lock);
        OPENSSL_cleanse(entry, sizeof(*entry));
        pthread_rwlock_unlock(&fleet->lock);
        OPENSSL_cleanse(digest, sizeof(digest));
        return FLEET_ERR_INVALID;
    }
    if (!cycle_store_load(&fleet->cycle_store, id, &entry->cycle_counter, config->discharge_current_sign)) {
        pthread_mutex_destroy(&entry->telemetry_lock);
        OPENSSL_cleanse(entry, sizeof(*entry));
        pthread_rwlock_unlock(&fleet->lock);
        OPENSSL_cleanse(digest, sizeof(digest));
        return FLEET_ERR_STORAGE;
    }
    if (fabs(entry->cycle_counter.rated_capacity_ah - config->rated_capacity_ah) > 1e-9) {
        pthread_mutex_destroy(&entry->telemetry_lock);
        OPENSSL_cleanse(entry, sizeof(*entry));
        pthread_rwlock_unlock(&fleet->lock);
        OPENSSL_cleanse(digest, sizeof(digest));
        return FLEET_ERR_INVALID;
    }

    bms_init(&entry->bms);

    pthread_mutex_lock(&entry->bms.lock);
    entry->bms.voltage_min = config->voltage_min;
    entry->bms.voltage_max = config->voltage_max;
    entry->bms.current_min = config->current_min;
    entry->bms.current_max = config->current_max;
    entry->bms.temperature_min = config->temperature_min;
    entry->bms.temperature_max = config->temperature_max;
    entry->bms.soc_voltage_min = config->soc_voltage_min;
    entry->bms.soc_voltage_max = config->soc_voltage_max;
    entry->bms.rated_useful_life = config->rated_useful_life;
    entry->discharge_current_sign = config->discharge_current_sign;
    entry->bms.control_enabled = config->control_enabled;
    entry->bms.cycle_count = (int64_t)entry->cycle_counter.completed_cycles;
    entry->bms.hardware_connected = false;
    pthread_mutex_unlock(&entry->bms.lock);

    entry->occupied = true;
    fleet->count++;

    pthread_rwlock_unlock(&fleet->lock);
    OPENSSL_cleanse(digest, sizeof(digest));
    return FLEET_OK;
}

FleetResult fleet_unregister(BmsFleetManager *fleet, const char *id)
{
    if (fleet == NULL || !fleet->initialized ||
        !text_valid(id, BMS_FLEET_ID_MAX, false)) {
        return FLEET_ERR_INVALID;
    }

    pthread_rwlock_wrlock(&fleet->lock);
    BmsFleetEntry *entry = find_entry(fleet, id);
    if (entry == NULL) {
        pthread_rwlock_unlock(&fleet->lock);
        return FLEET_ERR_NOT_FOUND;
    }

    bms_destroy(&entry->bms);
    pthread_mutex_destroy(&entry->telemetry_lock);
    OPENSSL_cleanse(entry, sizeof(*entry));
    fleet->count--;

    pthread_rwlock_unlock(&fleet->lock);
    return FLEET_OK;
}

FleetResult fleet_update_telemetry(
    BmsFleetManager *fleet,
    const char *id,
    const char *token,
    double voltage,
    double current,
    double temperature,
    double received_at,
    uint64_t sequence)
{
    unsigned char digest[32] = {0};

    if (fleet == NULL || !fleet->initialized ||
        !text_valid(id, BMS_FLEET_ID_MAX, false) ||
        !digest_token(token, digest) ||
        !isfinite(received_at) || received_at < 0) {
        OPENSSL_cleanse(digest, sizeof(digest));
        return FLEET_ERR_INVALID;
    }

    pthread_rwlock_rdlock(&fleet->lock);
    BmsFleetEntry *entry = find_entry(fleet, id);
    if (entry == NULL) {
        pthread_rwlock_unlock(&fleet->lock);
        OPENSSL_cleanse(digest, sizeof(digest));
        return FLEET_ERR_NOT_FOUND;
    }

    bool authorized =
        CRYPTO_memcmp(digest, entry->token_hash, sizeof(digest)) == 0;
    OPENSSL_cleanse(digest, sizeof(digest));

    pthread_mutex_lock(&entry->telemetry_lock);

    FleetResult result;
    if (!authorized) {
        result = FLEET_ERR_UNAUTHORIZED;
    } else if (entry->has_sequence && sequence <= entry->last_sequence) {
        result = FLEET_ERR_REPLAY;
    } else if (bms_update_telemetry(
                   &entry->bms,
                   voltage,
                   current,
                   temperature,
                   received_at) != BMS_OK) {
        (void)cycle_counter_add_sample(
            &entry->cycle_counter, current, received_at, false,
            BMS_CYCLE_MAX_SAMPLE_GAP_SECONDS);
        result = FLEET_ERR_INVALID;
    } else {
        const CycleCounter previous_counter = entry->cycle_counter;
        const bool sample_safe = bms_is_safe(&entry->bms);
        CycleCounterResult counter_result = cycle_counter_add_sample(
            &entry->cycle_counter, current * (double)entry->discharge_current_sign,
            received_at, sample_safe,
            BMS_CYCLE_MAX_SAMPLE_GAP_SECONDS);
        if (counter_result == CYCLE_COUNTER_OK
            || counter_result == CYCLE_COUNTER_TIME_GAP
            || counter_result == CYCLE_COUNTER_INVALID_SAMPLE) {
            if (cycle_store_save(&fleet->cycle_store, id, &entry->cycle_counter, entry->discharge_current_sign)) {
                entry->last_sequence = sequence;
                entry->has_sequence = true;
                const time_t wall_time = time(NULL);
                entry->last_seen_unix = wall_time == (time_t)-1
                    ? 0 : (int64_t)wall_time;
                pthread_mutex_lock(&entry->bms.lock);
                entry->bms.cycle_count = (int64_t)entry->cycle_counter.completed_cycles;
                pthread_mutex_unlock(&entry->bms.lock);
                result = FLEET_OK;
            } else {
                entry->cycle_counter = previous_counter;
                result = FLEET_ERR_STORAGE;
            }
        } else {
            entry->cycle_counter = previous_counter;
            result = FLEET_ERR_INVALID;
        }
    }

    pthread_mutex_unlock(&entry->telemetry_lock);
    pthread_rwlock_unlock(&fleet->lock);
    return result;
}

FleetResult fleet_reset_cycles(
    BmsFleetManager *fleet,
    const char *id,
    const char *actor)
{
    if (fleet == NULL || !fleet->initialized
        || !text_valid(id, BMS_FLEET_ID_MAX, false)
        || !text_valid(actor, 128U, true)) {
        return FLEET_ERR_INVALID;
    }

    pthread_rwlock_rdlock(&fleet->lock);
    BmsFleetEntry *entry = find_entry(fleet, id);
    if (entry == NULL) {
        pthread_rwlock_unlock(&fleet->lock);
        return FLEET_ERR_NOT_FOUND;
    }

    pthread_mutex_lock(&entry->telemetry_lock);
    const CycleCounter previous = entry->cycle_counter;

    if (!cycle_store_append_reset_audit(
            &fleet->cycle_store, id, actor, "requested",
            previous.completed_cycles, previous.accumulated_discharge_ah,
            previous.rated_capacity_ah)) {
        pthread_mutex_unlock(&entry->telemetry_lock);
        pthread_rwlock_unlock(&fleet->lock);
        return FLEET_ERR_STORAGE;
    }

    cycle_counter_reset(&entry->cycle_counter);
    if (!cycle_store_save(
            &fleet->cycle_store, id, &entry->cycle_counter,
            entry->discharge_current_sign)) {
        entry->cycle_counter = previous;
        (void)cycle_store_append_reset_audit(
            &fleet->cycle_store, id, actor, "failed",
            previous.completed_cycles, previous.accumulated_discharge_ah,
            previous.rated_capacity_ah);
        pthread_mutex_unlock(&entry->telemetry_lock);
        pthread_rwlock_unlock(&fleet->lock);
        return FLEET_ERR_STORAGE;
    }

    if (!cycle_store_append_reset_audit(
            &fleet->cycle_store, id, actor, "completed",
            previous.completed_cycles, previous.accumulated_discharge_ah,
            previous.rated_capacity_ah)) {
        entry->cycle_counter = previous;
        const bool restored = cycle_store_save(
            &fleet->cycle_store, id, &entry->cycle_counter,
            entry->discharge_current_sign);
        (void)cycle_store_append_reset_audit(
            &fleet->cycle_store, id, actor,
            restored ? "rolled_back" : "rollback_failed",
            previous.completed_cycles, previous.accumulated_discharge_ah,
            previous.rated_capacity_ah);
        pthread_mutex_unlock(&entry->telemetry_lock);
        pthread_rwlock_unlock(&fleet->lock);
        return FLEET_ERR_STORAGE;
    }

    pthread_mutex_lock(&entry->bms.lock);
    entry->bms.cycle_count = 0;
    pthread_mutex_unlock(&entry->bms.lock);

    pthread_mutex_unlock(&entry->telemetry_lock);
    pthread_rwlock_unlock(&fleet->lock);
    return FLEET_OK;
}

FleetResult fleet_control(BmsFleetManager *fleet, const char *id, BmsState state)
{
    if (fleet == NULL || !fleet->initialized ||
        !text_valid(id, BMS_FLEET_ID_MAX, false)) {
        return FLEET_ERR_INVALID;
    }

    pthread_rwlock_rdlock(&fleet->lock);
    BmsFleetEntry *entry = find_entry(fleet, id);
    if (entry == NULL) {
        pthread_rwlock_unlock(&fleet->lock);
        return FLEET_ERR_NOT_FOUND;
    }

    BmsResult result;
    switch (state) {
    case BMS_IDLE:
        result = bms_stop(&entry->bms);
        break;
    case BMS_CHARGING:
        result = bms_start_charging(&entry->bms);
        break;
    case BMS_DISCHARGING:
        result = bms_start_discharging(&entry->bms);
        break;
    default:
        result = BMS_ERR_INVALID;
        break;
    }

    pthread_rwlock_unlock(&fleet->lock);

    if (result == BMS_OK) {
        return FLEET_OK;
    }
    if (result == BMS_ERR_TRANSITION) {
        return FLEET_ERR_TRANSITION;
    }
    if (result == BMS_ERR_UNSAFE) {
        return FLEET_ERR_UNSAFE;
    }
    if (result == BMS_ERR_DISABLED) {
        return FLEET_ERR_DISABLED;
    }

    return FLEET_ERR_BMS;
}

FleetResult fleet_snapshot(
    BmsFleetManager *fleet,
    const char *id,
    BmsFleetSnapshot *snapshot)
{
    if (fleet == NULL || !fleet->initialized || snapshot == NULL ||
        !text_valid(id, BMS_FLEET_ID_MAX, false)) {
        return FLEET_ERR_INVALID;
    }

    pthread_rwlock_rdlock(&fleet->lock);
    BmsFleetEntry *entry = find_entry(fleet, id);
    if (entry != NULL) {
        make_snapshot(entry, snapshot);
    }
    pthread_rwlock_unlock(&fleet->lock);

    return entry != NULL ? FLEET_OK : FLEET_ERR_NOT_FOUND;
}

FleetResult fleet_list(
    BmsFleetManager *fleet,
    BmsFleetSnapshot *snapshots,
    size_t capacity,
    size_t *count)
{
    if (fleet == NULL || !fleet->initialized || count == NULL ||
        (snapshots == NULL && capacity != 0)) {
        return FLEET_ERR_INVALID;
    }

    pthread_rwlock_rdlock(&fleet->lock);
    *count = fleet->count;

    if (capacity < fleet->count) {
        pthread_rwlock_unlock(&fleet->lock);
        return FLEET_ERR_FULL;
    }

    size_t index = 0;
    for (size_t i = 0; i < BMS_FLEET_CAPACITY; ++i) {
        if (fleet->entries[i].occupied) {
            make_snapshot(&fleet->entries[i], &snapshots[index]);
            index++;
        }
    }

    pthread_rwlock_unlock(&fleet->lock);
    return FLEET_OK;
}

void fleet_tick(BmsFleetManager *fleet, double now)
{
    if (fleet == NULL || !fleet->initialized || !isfinite(now) || now < 0) {
        return;
    }

    pthread_rwlock_rdlock(&fleet->lock);
    for (size_t i = 0; i < BMS_FLEET_CAPACITY; ++i) {
        if (fleet->entries[i].occupied) {
            bms_tick(&fleet->entries[i].bms, now);
        }
    }
    pthread_rwlock_unlock(&fleet->lock);
}

const char *fleet_result_name(FleetResult result)
{
    switch (result) {
    case FLEET_OK:
        return "ok";
    case FLEET_ERR_INVALID:
        return "invalid_request";
    case FLEET_ERR_NOT_FOUND:
        return "battery_not_found";
    case FLEET_ERR_DUPLICATE:
        return "duplicate_battery";
    case FLEET_ERR_DUPLICATE_CREDENTIAL:
        return "device_token_already_assigned";
    case FLEET_ERR_FULL:
        return "fleet_capacity_reached";
    case FLEET_ERR_UNAUTHORIZED:
        return "unauthorized_device";
    case FLEET_ERR_TRANSITION:
        return "invalid_state_transition";
    case FLEET_ERR_UNSAFE:
        return "safety_interlock";
    case FLEET_ERR_DISABLED:
        return "control_not_commissioned";
    case FLEET_ERR_REPLAY:
        return "replayed_or_out_of_order_telemetry";
    case FLEET_ERR_BMS:
        return "bms_operation_rejected";
    case FLEET_ERR_STORAGE:
        return "cycle_state_persistence_failed";
    default:
        return "unknown_error";
    }
}

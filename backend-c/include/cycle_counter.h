#ifndef BMS_CYCLE_COUNTER_H
#define BMS_CYCLE_COUNTER_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    double rated_capacity_ah;
    uint64_t completed_cycles;
    double accumulated_discharge_ah;
    double previous_discharge_current_a;
    double previous_sample_time_s;
    bool has_previous_sample;
    uint64_t rejected_samples;
} CycleCounter;

typedef enum {
    CYCLE_COUNTER_OK = 0,
    CYCLE_COUNTER_INVALID_ARGUMENT,
    CYCLE_COUNTER_INVALID_SAMPLE,
    CYCLE_COUNTER_TIME_GAP,
    CYCLE_COUNTER_OVERFLOW
} CycleCounterResult;

bool cycle_counter_init(
    CycleCounter *counter,
    double rated_capacity_ah,
    uint64_t completed_cycles,
    double accumulated_discharge_ah
);

CycleCounterResult cycle_counter_add_sample(
    CycleCounter *counter,
    double current_a,
    double sample_time_s,
    bool telemetry_valid,
    double maximum_sample_gap_s
);

bool cycle_counter_equivalent_full_cycles(
    const CycleCounter *counter,
    double *equivalent_cycles
);

void cycle_counter_reset(CycleCounter *counter);

#endif

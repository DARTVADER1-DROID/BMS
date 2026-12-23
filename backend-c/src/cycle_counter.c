#include "cycle_counter.h"

#include <math.h>
#include <stddef.h>
#include <stdint.h>

static double discharge_component(double current_a)
{
    return current_a > 0.0 ? current_a : 0.0;
}

bool cycle_counter_init(
    CycleCounter *counter,
    double rated_capacity_ah,
    uint64_t completed_cycles,
    double accumulated_discharge_ah)
{
    CycleCounter candidate = {0};

    if (counter == NULL
        || !isfinite(rated_capacity_ah)
        || rated_capacity_ah <= 0.0
        || !isfinite(accumulated_discharge_ah)
        || accumulated_discharge_ah < 0.0
        || accumulated_discharge_ah >= rated_capacity_ah) {
        return false;
    }

    candidate.rated_capacity_ah = rated_capacity_ah;
    candidate.completed_cycles = completed_cycles;
    candidate.accumulated_discharge_ah = accumulated_discharge_ah;
    *counter = candidate;
    return true;
}

CycleCounterResult cycle_counter_add_sample(
    CycleCounter *counter,
    double current_a,
    double sample_time_s,
    bool telemetry_valid,
    double maximum_sample_gap_s)
{
    double elapsed_s;
    double previous_current;
    double current;
    double discharged_ah;
    double total_ah;
    double completed_as_double;
    uint64_t completed_increment;

    if (counter == NULL
        || !isfinite(maximum_sample_gap_s)
        || maximum_sample_gap_s <= 0.0
        || !isfinite(counter->rated_capacity_ah)
        || counter->rated_capacity_ah <= 0.0
        || !isfinite(counter->accumulated_discharge_ah)
        || counter->accumulated_discharge_ah < 0.0
        || counter->accumulated_discharge_ah >= counter->rated_capacity_ah) {
        return CYCLE_COUNTER_INVALID_ARGUMENT;
    }

    if (!telemetry_valid || !isfinite(current_a)
        || !isfinite(sample_time_s) || sample_time_s < 0.0) {
        counter->has_previous_sample = false;
        if (counter->rejected_samples < UINT64_MAX) {
            counter->rejected_samples++;
        }
        return CYCLE_COUNTER_INVALID_SAMPLE;
    }

    current = discharge_component(current_a);

    if (!counter->has_previous_sample) {
        counter->previous_discharge_current_a = current;
        counter->previous_sample_time_s = sample_time_s;
        counter->has_previous_sample = true;
        return CYCLE_COUNTER_OK;
    }

    elapsed_s = sample_time_s - counter->previous_sample_time_s;
    if (!isfinite(elapsed_s) || elapsed_s <= 0.0) {
        counter->has_previous_sample = false;
        if (counter->rejected_samples < UINT64_MAX) {
            counter->rejected_samples++;
        }
        return CYCLE_COUNTER_INVALID_SAMPLE;
    }

    previous_current = counter->previous_discharge_current_a;
    counter->previous_discharge_current_a = current;
    counter->previous_sample_time_s = sample_time_s;

    if (elapsed_s > maximum_sample_gap_s) {
        return CYCLE_COUNTER_TIME_GAP;
    }

    discharged_ah =
        ((previous_current + current) / 2.0) * (elapsed_s / 3600.0);
    if (!isfinite(discharged_ah) || discharged_ah < 0.0) {
        if (counter->rejected_samples < UINT64_MAX) {
            counter->rejected_samples++;
        }
        return CYCLE_COUNTER_INVALID_SAMPLE;
    }

    total_ah = counter->accumulated_discharge_ah + discharged_ah;
    if (!isfinite(total_ah) || total_ah < 0.0) {
        return CYCLE_COUNTER_OVERFLOW;
    }

    completed_as_double = floor(total_ah / counter->rated_capacity_ah);
    if (!isfinite(completed_as_double)
        || completed_as_double > (double)(UINT64_MAX - counter->completed_cycles)) {
        return CYCLE_COUNTER_OVERFLOW;
    }

    completed_increment = (uint64_t)completed_as_double;
    total_ah -= (double)completed_increment * counter->rated_capacity_ah;

    if (total_ah < 0.0 && total_ah > -1e-10) {
        total_ah = 0.0;
    }
    if (total_ah >= counter->rated_capacity_ah) {
        return CYCLE_COUNTER_OVERFLOW;
    }

    counter->completed_cycles += completed_increment;
    counter->accumulated_discharge_ah = total_ah;
    return CYCLE_COUNTER_OK;
}

bool cycle_counter_equivalent_full_cycles(
    const CycleCounter *counter,
    double *equivalent_cycles)
{
    if (counter == NULL || equivalent_cycles == NULL
        || !isfinite(counter->rated_capacity_ah)
        || counter->rated_capacity_ah <= 0.0
        || !isfinite(counter->accumulated_discharge_ah)
        || counter->accumulated_discharge_ah < 0.0
        || counter->accumulated_discharge_ah >= counter->rated_capacity_ah) {
        return false;
    }

    *equivalent_cycles = (double)counter->completed_cycles
        + counter->accumulated_discharge_ah / counter->rated_capacity_ah;
    return isfinite(*equivalent_cycles);
}

void cycle_counter_reset(CycleCounter *counter)
{
    if (counter == NULL) {
        return;
    }

    counter->completed_cycles = 0U;
    counter->accumulated_discharge_ah = 0.0;
    counter->previous_discharge_current_a = 0.0;
    counter->previous_sample_time_s = 0.0;
    counter->has_previous_sample = false;
}

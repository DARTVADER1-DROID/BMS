#include "cycle_counter.h"

#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>

static void test_partial_and_full_cycles(void)
{
    CycleCounter counter;
    double efc = 0.0;

    assert(cycle_counter_init(&counter, 10.0, 0U, 0.0));
    assert(cycle_counter_add_sample(&counter, 10.0, 0.0, true, 10.0)
        == CYCLE_COUNTER_OK);
    assert(cycle_counter_add_sample(&counter, 10.0, 1800.0, true, 3600.0)
        == CYCLE_COUNTER_OK);
    assert(fabs(counter.accumulated_discharge_ah - 5.0) < 1e-9);
    assert(cycle_counter_equivalent_full_cycles(&counter, &efc));
    assert(fabs(efc - 0.5) < 1e-9);

    assert(cycle_counter_add_sample(&counter, 10.0, 3600.0, true, 3600.0)
        == CYCLE_COUNTER_OK);
    assert(counter.completed_cycles == 1U);
    assert(fabs(counter.accumulated_discharge_ah) < 1e-9);
}

static void test_charge_current_does_not_increment_cycles(void)
{
    CycleCounter counter;

    assert(cycle_counter_init(&counter, 10.0, 0U, 0.0));
    assert(cycle_counter_add_sample(&counter, -5.0, 0.0, true, 10.0)
        == CYCLE_COUNTER_OK);
    assert(cycle_counter_add_sample(&counter, -5.0, 3600.0, true, 3600.0)
        == CYCLE_COUNTER_OK);
    assert(counter.completed_cycles == 0U);
    assert(counter.accumulated_discharge_ah == 0.0);
}

static void test_invalid_sample_pauses_and_preserves_progress(void)
{
    CycleCounter counter;

    assert(cycle_counter_init(&counter, 10.0, 0U, 2.5));
    assert(cycle_counter_add_sample(&counter, 5.0, 0.0, true, 10.0)
        == CYCLE_COUNTER_OK);
    assert(cycle_counter_add_sample(&counter, NAN, 1.0, true, 10.0)
        == CYCLE_COUNTER_INVALID_SAMPLE);
    assert(!counter.has_previous_sample);
    assert(fabs(counter.accumulated_discharge_ah - 2.5) < 1e-9);
    assert(counter.rejected_samples == 1U);
}

static void test_large_gap_is_not_integrated(void)
{
    CycleCounter counter;

    assert(cycle_counter_init(&counter, 10.0, 0U, 1.0));
    assert(cycle_counter_add_sample(&counter, 10.0, 0.0, true, 2.0)
        == CYCLE_COUNTER_OK);
    assert(cycle_counter_add_sample(&counter, 10.0, 3.0, true, 2.0)
        == CYCLE_COUNTER_TIME_GAP);
    assert(fabs(counter.accumulated_discharge_ah - 1.0) < 1e-9);
    assert(counter.has_previous_sample);
}

static void test_duplicate_or_backwards_timestamp_is_rejected(void)
{
    CycleCounter counter;

    assert(cycle_counter_init(&counter, 10.0, 0U, 0.0));
    assert(cycle_counter_add_sample(&counter, 1.0, 1.0, true, 5.0)
        == CYCLE_COUNTER_OK);
    assert(cycle_counter_add_sample(&counter, 1.0, 1.0, true, 5.0)
        == CYCLE_COUNTER_INVALID_SAMPLE);
    assert(!counter.has_previous_sample);
}

static void test_initialization_and_reset(void)
{
    CycleCounter counter;
    assert(!cycle_counter_init(&counter, 0.0, 0U, 0.0));
    assert(!cycle_counter_init(&counter, 10.0, 0U, 10.0));
    assert(cycle_counter_init(&counter, 10.0, 12U, 4.0));
    cycle_counter_reset(&counter);
    assert(counter.completed_cycles == 0U);
    assert(counter.accumulated_discharge_ah == 0.0);
    assert(!counter.has_previous_sample);
}

int main(void)
{
    test_partial_and_full_cycles();
    test_charge_current_does_not_increment_cycles();
    test_invalid_sample_pauses_and_preserves_progress();
    test_large_gap_is_not_integrated();
    test_duplicate_or_backwards_timestamp_is_rejected();
    test_initialization_and_reset();
    puts("Cycle counter tests passed");
    return 0;
}

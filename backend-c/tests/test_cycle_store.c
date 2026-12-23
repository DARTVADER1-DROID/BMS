#define _POSIX_C_SOURCE 200809L

#include "cycle_store.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/types.h>
#include <unistd.h>

int main(void)
{
    char directory[128];
    char path[192];
    char audit_path[192];
    CycleStore store;
    CycleCounter original;
    CycleCounter restored;
    double efc = 0.0;

    (void)snprintf(directory, sizeof(directory), "./cycle-store-test-%ld", (long)getpid());
    (void)snprintf(path, sizeof(path), "%s/cycle-pack-1.json", directory);
    (void)snprintf(audit_path, sizeof(audit_path), "%s/cycle-audit.jsonl", directory);

    assert(cycle_store_init(&store, directory));
    assert(cycle_counter_init(&original, 10.0, 3U, 2.5));
    original.rejected_samples = 7U;
    assert(cycle_store_save(&store, "pack-1", &original, 1));

    assert(cycle_counter_init(&restored, 1.0, 0U, 0.0));
    assert(cycle_store_load(&store, "pack-1", &restored, 1));
    assert(restored.rated_capacity_ah == 10.0);
    assert(restored.completed_cycles == 3U);
    assert(fabs(restored.accumulated_discharge_ah - 2.5) < 1e-9);
    assert(restored.rejected_samples == 7U);
    assert(!restored.has_previous_sample);
    assert(cycle_counter_equivalent_full_cycles(&restored, &efc));
    assert(fabs(efc - 3.25) < 1e-9);

    assert(!cycle_store_load(&store, "pack-1", &restored, -1));
    assert(cycle_store_load(&store, "missing-pack", &restored, 1));
    assert(!cycle_store_save(&store, "../outside", &restored, 1));
    assert(cycle_store_append_reset_audit(
        &store, "pack-1", "test-admin", "completed", 3U, 2.5, 10.0));

    cycle_store_destroy(&store);
    assert(unlink(path) == 0);
    assert(unlink(audit_path) == 0);
    assert(rmdir(directory) == 0);
    puts("Cycle store tests passed");
    return 0;
}

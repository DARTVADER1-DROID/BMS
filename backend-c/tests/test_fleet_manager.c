#include "fleet_manager.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>

static const char *DEVICE_TOKEN = "0123456789abcdef0123456789abcdef";

int main(void)
{
    BmsFleetManager fleet;
    BmsFleetSnapshot snapshots[2];
    size_t count = 0;
    BmsFleetConfig config = {
        .voltage_min = 2.5,
        .voltage_max = 4.3,
        .current_min = -5,
        .current_max = 5,
        .temperature_min = 0,
        .temperature_max = 60,
        .soc_voltage_min = 2.5,
        .soc_voltage_max = 4.2,
        .rated_useful_life = 1000,
        .rated_capacity_ah = 10.0,
        .discharge_current_sign = 1,
        .control_enabled = true,
    };

    assert(fleet_init(&fleet) == FLEET_OK);
    assert(fleet_register(&fleet, "pack-1", "Pack One", DEVICE_TOKEN, &config) == FLEET_OK);
    assert(fleet_register(&fleet, "pack-1", "Again", DEVICE_TOKEN, &config) ==
           FLEET_ERR_DUPLICATE);
    assert(fleet_register(&fleet, "bad/id", "Bad", DEVICE_TOKEN, &config) ==
           FLEET_ERR_INVALID);
    assert(fleet_register(&fleet, "pack-2", "Second", DEVICE_TOKEN, &config) ==
           FLEET_ERR_DUPLICATE_CREDENTIAL);

    assert(fleet_update_telemetry(
               &fleet, "pack-1", DEVICE_TOKEN, 3.7, 1.0, 25, 10, 1) == FLEET_OK);
    assert(fleet_update_telemetry(
               &fleet, "pack-1", DEVICE_TOKEN, 3.7, 1.0, 25, 11, 2) == FLEET_OK);
    assert(fleet_update_telemetry(
               &fleet, "pack-1", DEVICE_TOKEN, 3.7, 1.0, 25, 12, 1) == FLEET_ERR_REPLAY);
    assert(fleet_update_telemetry(
               &fleet, "pack-1", "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", 3.7, 0, 25, 13, 3) ==
           FLEET_ERR_UNAUTHORIZED);

    assert(fleet_control(&fleet, "pack-1", BMS_CHARGING) == FLEET_OK);
    assert(fleet_control(&fleet, "pack-1", BMS_DISCHARGING) == FLEET_ERR_TRANSITION);
    assert(fleet_control(&fleet, "pack-1", BMS_IDLE) == FLEET_OK);

    assert(fleet_snapshot(&fleet, "pack-1", &snapshots[0]) == FLEET_OK);
    assert(snapshots[0].online);
    assert(snapshots[0].rated_capacity_ah == 10.0);
    assert(snapshots[0].accumulated_discharge_ah > 0.0);
    assert(snapshots[0].equivalent_full_cycles > 0.0);
    const double persisted_efc = snapshots[0].equivalent_full_cycles;

    fleet_destroy(&fleet);
    assert(fleet_init(&fleet) == FLEET_OK);
    assert(fleet_register(&fleet, "pack-1", "Pack One", DEVICE_TOKEN, &config) == FLEET_OK);
    assert(fleet_snapshot(&fleet, "pack-1", &snapshots[0]) == FLEET_OK);
    assert(fabs(snapshots[0].equivalent_full_cycles - persisted_efc) < 1e-9);

    assert(fleet_reset_cycles(&fleet, "pack-1", "test-admin") == FLEET_OK);
    assert(fleet_snapshot(&fleet, "pack-1", &snapshots[0]) == FLEET_OK);
    assert(snapshots[0].cycle_count == 0);
    assert(snapshots[0].equivalent_full_cycles == 0.0);
    assert(fleet_list(&fleet, snapshots, 2, &count) == FLEET_OK);
    assert(count == 1);

    assert(fleet_unregister(&fleet, "pack-1") == FLEET_OK);
    assert(fleet_snapshot(&fleet, "pack-1", &snapshots[0]) == FLEET_ERR_NOT_FOUND);

    fleet_destroy(&fleet);
    puts("fleet tests passed");
    return 0;
}

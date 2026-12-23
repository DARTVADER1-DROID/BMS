# BMS Fleet API (C backend)

The fleet registry is in-memory and has a compile-time capacity of 32 batteries by default (BMS_FLEET_CAPACITY). Registrations are cleared on process restart; provision and persist the registry externally before production use. Per-battery cycle state is persisted as atomic JSON files under BMS_DATA_DIR (default ./data). Configure BMS_DATA_DIR to a durable mounted directory in production. The registered rated_capacity_ah is required for EFC calculations and cannot be silently changed when restoring an existing cycle record.

All fleet management and dashboard routes require the existing authenticated dashboard session. Mutating dashboard operations require the existing CSRF token. Device telemetry is authenticated independently with that battery's bearer token.

## Register a battery

POST /api/fleet/batteries (dashboard session + X-CSRF-Token). JSON body:

    {
      "id": "pack-001", "name": "Rack A battery 1",
      "device_token": "<at-least-32-character-random-token>",
      "voltage_min": 2.5, "voltage_max": 4.3,
      "current_min": -5.0, "current_max": 5.0,
      "temperature_min": 0.0, "temperature_max": 60.0,
      "soc_voltage_min": 2.5, "soc_voltage_max": 4.2,
      "rated_useful_life": 1000, "rated_capacity_ah": 10.0, "discharge_current_sign": 1,\n      "control_enabled": false
    }

Generate each device token from a cryptographically secure random source, keep it secret, and provision it only to the matching device. The server stores a SHA-256 digest and compares it in constant time. Control is disabled unless explicitly commissioned for that battery.

## Telemetry

POST /api/fleet/batteries/{id}/telemetry with Authorization: Bearer <device-token>. JSON body:

    {"voltage":3.72,"current":0.4,"temperature":28.5,"sequence":1}

The sequence must be a strictly increasing non-negative integer for that device (JSON-safe integer range). It prevents duplicate/out-of-order payload replay. The server stamps receipt time using its monotonic clock; device clocks are not trusted. The required discharge_current_sign must be set to 1 when positive sensor current means discharge, or -1 when negative sensor current means discharge; calibrate this against the actual sensor wiring before registration. EFC uses trapezoidal Ah integration and ignores intervals longer than 7 seconds; invalid or unsafe samples pause accumulation. Cycle state is atomically persisted per battery under BMS_DATA_DIR.

## Read and control

- GET /api/fleet/batteries — list all registered batteries.
- GET /api/fleet/batteries/{id} — one battery snapshot, including rated capacity, configured current polarity, last telemetry receipt time, accumulated discharge Ah and EFC.
- POST /api/fleet/batteries/{id}/cycles/reset — reset EFC state; requires CSRF and a session username matching BMS_ADMIN_USERNAME. Writes requested/completed audit records to cycle-audit.jsonl.
- POST /api/fleet/batteries/{id}/charge — start charging.
- POST /api/fleet/batteries/{id}/discharge — start discharging.
- POST /api/fleet/batteries/{id}/stop — stop (idempotent).
- DELETE /api/fleet/batteries/{id} — unregister a battery.

Charge/discharge requests delegate to the existing BMS FSM. Direct charge-to-discharge transitions and repeated start commands are rejected; stop returns the battery to idle. Each battery is monitored for stale heartbeat by the safety-monitor thread.

## Concurrency and lifecycle

The fleet uses a fixed-size registry guarded by a read/write lock. Operations hold a registry read lock for the complete battery operation; registration/removal use the write lock. Removal waits for in-flight operations before destroying the BMS mutex. No internal battery pointer is returned. Per-battery telemetry sequencing has its own mutex. Lock order is registry lock, telemetry mutex (telemetry only), then BMS mutex.

The legacy /update, /charge, /discharge, /stop, and read endpoints continue to target the original default BMS. Fleet routes do not implicitly alter that legacy battery.
import { computed, reactive, readonly } from 'vue';
import { api } from '../../services/api/client';
import type { FleetBatteryResponse, TelemetryResponse } from '../../services/api/contracts';
import { useFleetStore } from '../fleet/fleet-store';
import { appendHistory } from './telemetry';

const fleet = useFleetStore();
const state = reactive({
  batteryId: '',
  batteryName: '',
  connected: false,
  hardwareConnected: false,
  safe: false,
  controlEnabled: false,
  batteryState: 'unknown',
  telemetry: null as TelemetryResponse | null,
  soc: null as number | null,
  soh: null as number | null,
  rul: null as number | null,
  cycleCount: 0,
  equivalentFullCycles: 0,
  accumulatedDischargeAh: 0,
  ratedCapacityAh: 0,
  dischargeCurrentSign: 1 as 1 | -1,
  warnings: [] as string[],
  voltageHistory: [] as number[],
  currentHistory: [] as number[],
  temperatureHistory: [] as number[],
  loading: false,
  stale: false,
  lastUpdated: null as Date | null,
  pollInterval: 1000,
  error: '',
});

let timer: ReturnType<typeof setTimeout> | null = null;
let active = false;
let polling = false;
let requestGeneration = 0;
let pollGeneration = 0;
let controller: AbortController | null = null;

function clearBatteryContext(): void {
  state.batteryId = '';
  state.batteryName = '';
  state.connected = false;
  state.hardwareConnected = false;
  state.safe = false;
  state.controlEnabled = false;
  state.batteryState = 'unknown';
  state.telemetry = null;
  state.soc = null;
  state.soh = null;
  state.rul = null;
  state.cycleCount = 0;
  state.equivalentFullCycles = 0;
  state.accumulatedDischargeAh = 0;
  state.ratedCapacityAh = 0;
  state.dischargeCurrentSign = 1;
  state.warnings = [];
  state.voltageHistory = [];
  state.currentHistory = [];
  state.temperatureHistory = [];
  state.stale = false;
  state.lastUpdated = null;
  state.error = '';
}

function mapSnapshot(snapshot: FleetBatteryResponse): void {
  state.batteryId = snapshot.id;
  state.batteryName = snapshot.name;
  state.connected = true;
  state.hardwareConnected = snapshot.online;
  state.safe = snapshot.safe;
  state.controlEnabled = snapshot.control_enabled;
  state.batteryState = snapshot.state || 'unknown';
  state.telemetry = {
    voltage: snapshot.voltage,
    current: snapshot.current,
    temperature: snapshot.temperature,
    time: snapshot.last_seen,
    hardware_connection: snapshot.online,
  };
  state.soc = snapshot.soc ?? null;
  state.soh = snapshot.soh ?? null;
  state.rul = snapshot.rul ?? null;
  state.cycleCount = snapshot.cycle_count;
  state.equivalentFullCycles = snapshot.equivalent_full_cycles;
  state.accumulatedDischargeAh = snapshot.accumulated_discharge_ah;
  state.ratedCapacityAh = snapshot.rated_capacity_ah;
  state.dischargeCurrentSign = snapshot.discharge_current_sign;
  state.warnings = [
    ...(snapshot.warning ? [snapshot.warning] : []),
    ...(!snapshot.safe && !snapshot.warning ? ['Battery safety interlock is active.'] : []),
  ];
  state.stale = !snapshot.online;
  state.lastUpdated = snapshot.last_seen_unix > 0 ? new Date(snapshot.last_seen_unix * 1000) : null;
  state.voltageHistory = appendHistory(state.voltageHistory, snapshot.voltage, 60);
  state.currentHistory = appendHistory(state.currentHistory, snapshot.current, 60);
  state.temperatureHistory = appendHistory(state.temperatureHistory, snapshot.temperature, 60);
}

async function refresh(): Promise<void> {
  const batteryId = fleet.state.selectedId;
  if (!batteryId) {
    requestGeneration++;
    controller?.abort();
    controller = null;
    polling = false;
    clearBatteryContext();
    state.loading = false;
    return;
  }
  if (polling) return;

  polling = true;
  const currentGeneration = ++requestGeneration;
  const requestController = new AbortController();
  controller?.abort();
  controller = requestController;
  state.loading = state.telemetry === null || state.batteryId !== batteryId;
  state.error = '';

  try {
    const snapshot = await api.fleetGet(batteryId, requestController.signal);
    if (
      requestController.signal.aborted ||
      currentGeneration !== requestGeneration ||
      fleet.state.selectedId !== batteryId ||
      snapshot.id !== batteryId
    ) {
      return;
    }
    mapSnapshot(snapshot);
    state.error = '';
  } catch (error) {
    if (
      currentGeneration === requestGeneration &&
      !requestController.signal.aborted &&
      fleet.state.selectedId === batteryId
    ) {
      state.connected = false;
      state.stale = true;
      state.error =
        error instanceof Error ? error.message : 'Unable to refresh the selected battery snapshot.';
    }
  } finally {
    if (currentGeneration === requestGeneration) {
      if (controller === requestController) controller = null;
      state.loading = false;
      polling = false;
    }
  }
}

async function poll(currentPollGeneration: number): Promise<void> {
  await refresh();
  if (active && currentPollGeneration === pollGeneration) {
    timer = setTimeout(() => void poll(currentPollGeneration), state.pollInterval);
  }
}

function stopPolling(): void {
  active = false;
  if (timer !== null) clearTimeout(timer);
  timer = null;
  requestGeneration++;
  pollGeneration++;
  controller?.abort();
  controller = null;
  polling = false;
  state.loading = false;
}

function startPolling(): void {
  if (active) return;
  active = true;
  const currentPollGeneration = ++pollGeneration;
  void poll(currentPollGeneration);
}

function setPollInterval(milliseconds: number): void {
  if (milliseconds !== 1000) return;
  state.pollInterval = 1000;
}

async function runCommand(command: 'charge' | 'discharge' | 'stop'): Promise<string> {
  const batteryId = fleet.state.selectedId;
  if (!batteryId) throw new Error('Select a battery in Fleet before issuing a command.');
  if (state.batteryId !== batteryId)
    throw new Error('Wait for the selected battery snapshot to load.');
  if (!state.controlEnabled) throw new Error('Controls are not commissioned for this battery.');
  if (
    command !== 'stop' &&
    (!state.connected ||
      state.stale ||
      !state.hardwareConnected ||
      !state.safe ||
      state.batteryState !== 'idle')
  ) {
    throw new Error(
      'Charge and discharge require a fresh, online, safe battery in the idle state.',
    );
  }
  await api.fleetControl(batteryId, command);
  await refresh();
  return `${command} command accepted`;
}

async function updateCycleCount(_count: number): Promise<string> {
  throw new Error(
    'Manual cycle-count editing is disabled. Cycle count is intended to be measured automatically.',
  );
}

export function useDashboardStore() {
  return {
    state: readonly(state),
    isLive: computed(
      () => state.connected && state.hardwareConnected && state.telemetry !== null && !state.stale,
    ),
    refresh,
    startPolling,
    stopPolling,
    setPollInterval,
    runCommand,
    updateCycleCount,
  };
}

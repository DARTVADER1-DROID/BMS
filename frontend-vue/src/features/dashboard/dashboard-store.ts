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
let generation = 0;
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
  state.warnings = [
    ...(snapshot.warning ? [snapshot.warning] : []),
    ...(!snapshot.safe && !snapshot.warning ? ['Battery safety interlock is active.'] : []),
  ];
  state.stale = !snapshot.online;
  state.lastUpdated = new Date();
  state.voltageHistory = appendHistory(state.voltageHistory, snapshot.voltage, 60);
  state.currentHistory = appendHistory(state.currentHistory, snapshot.current, 60);
  state.temperatureHistory = appendHistory(state.temperatureHistory, snapshot.temperature, 60);
}

async function refresh(): Promise<void> {
  const batteryId = fleet.state.selectedId;
  if (!batteryId) {
    generation++;
    controller?.abort();
    controller = null;
    polling = false;
    clearBatteryContext();
    state.loading = false;
    return;
  }
  if (polling) return;

  polling = true;
  const currentGeneration = ++generation;
  const requestController = new AbortController();
  controller?.abort();
  controller = requestController;
  state.loading = state.telemetry === null || state.batteryId !== batteryId;
  state.error = '';

  try {
    const snapshot = await api.fleetGet(batteryId, requestController.signal);
    if (
      requestController.signal.aborted ||
      currentGeneration !== generation ||
      fleet.state.selectedId !== batteryId ||
      snapshot.id !== batteryId
    ) {
      return;
    }
    mapSnapshot(snapshot);
    state.error = '';
  } catch (error) {
    if (
      currentGeneration === generation &&
      !requestController.signal.aborted &&
      fleet.state.selectedId === batteryId
    ) {
      state.connected = false;
      state.stale = true;
      state.error =
        error instanceof Error
          ? error.message
          : 'Unable to refresh the selected battery snapshot.';
    }
  } finally {
    if (currentGeneration === generation) {
      if (controller === requestController) controller = null;
      state.loading = false;
      polling = false;
    }
  }
}

async function poll(currentGeneration: number): Promise<void> {
  await refresh();
  if (active && currentGeneration === generation) {
    timer = setTimeout(() => void poll(currentGeneration), state.pollInterval);
  } else if (active && !fleet.state.selectedId) {
    timer = setTimeout(() => void poll(currentGeneration), state.pollInterval);
  }
}

function stopPolling(): void {
  active = false;
  if (timer !== null) clearTimeout(timer);
  timer = null;
  generation++;
  controller?.abort();
  controller = null;
  polling = false;
  state.loading = false;
}

function startPolling(): void {
  if (active) return;
  active = true;
  const currentGeneration = ++generation;
  void poll(currentGeneration);
}

function setPollInterval(milliseconds: number): void {
  if (milliseconds !== 1000) return;
  state.pollInterval = 1000;
}

async function runCommand(command: 'charge' | 'discharge' | 'stop'): Promise<string> {
  const batteryId = fleet.state.selectedId;
  if (!batteryId) throw new Error('Select a battery in Fleet before issuing a command.');
  await fleet.runControl(batteryId, command);
  await refresh();
  return `${command} command accepted`;
}

async function updateCycleCount(_count: number): Promise<string> {
  throw new Error('Manual cycle-count editing is disabled. Cycle count is intended to be measured automatically.');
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

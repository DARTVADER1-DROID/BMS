import { computed, reactive, readonly } from 'vue';
import { ApiError, api } from '../../services/api/client';
import type { FleetAction, FleetBattery, FleetRegistration } from './fleet-types';
import { isValidFleetId, isValidFleetName, validateFleetConfiguration } from './fleet-types';

const POLL_INTERVAL_MS = 5000;
const state = reactive({
  batteries: [] as FleetBattery[],
  selectedId: '',
  loading: false,
  refreshing: false,
  error: '',
  actionBusy: '',
  lastUpdated: null as Date | null,
});
let active = false;
let timer: ReturnType<typeof setTimeout> | null = null;
let controller: AbortController | null = null;
let inFlight: Promise<void> | null = null;
let requestGeneration = 0;
let pollGeneration = 0;

const selected = computed(
  () => state.batteries.find((battery) => battery.id === state.selectedId) ?? null,
);

function friendlyError(error: unknown): string {
  if (!(error instanceof ApiError)) {
    return error instanceof Error ? error.message : 'The fleet request failed.';
  }
  const messages: Record<string, string> = {
    unauthenticated: 'Your session has expired. Sign in again.',
    csrf_failed: 'The security token expired. Refresh the page and retry.',
    invalid_request: 'The registration data is invalid.',
    duplicate_battery: 'A battery with this ID is already registered.',
    device_token_already_assigned: 'This device token is already assigned to another battery.',
    fleet_capacity_reached: 'The fleet has reached its configured capacity.',
    battery_not_found: 'This battery no longer exists. Refresh the fleet.',
    invalid_state_transition: "That operation is not allowed from the battery's current state.",
    safety_interlock: 'The backend safety interlock rejected this operation.',
    control_not_commissioned: 'Controls have not been commissioned for this battery.',
    bms_operation_rejected: 'The BMS rejected this operation.',
    cycle_state_persistence_failed:
      'The backend could not persist cycle-count state. Check its durable data directory.',
  };
  return messages[error.message] || error.message;
}

async function refresh(force = false): Promise<void> {
  if (inFlight && !force) return inFlight;
  if (force) {
    controller?.abort();
    controller = null;
    inFlight = null;
    requestGeneration++;
  }
  const currentController = new AbortController();
  controller = currentController;
  const generation = ++requestGeneration;
  state.refreshing = true;
  state.loading = state.batteries.length === 0;
  const refreshTask = (async () => {
    try {
      const response = await api.fleetList(currentController.signal);
      if (currentController.signal.aborted || generation !== requestGeneration) return;
      if (
        !Array.isArray(response.batteries) ||
        response.batteries.length > 32 ||
        response.count !== response.batteries.length
      ) {
        throw new Error('The backend returned an invalid fleet snapshot.');
      }
      const ids = new Set<string>();
      for (const battery of response.batteries) {
        if (
          !battery ||
          !isValidFleetId(battery.id) ||
          !isValidFleetName(battery.name) ||
          ids.has(battery.id) ||
          typeof battery.state !== 'string' ||
          typeof battery.online !== 'boolean' ||
          typeof battery.safe !== 'boolean' ||
          typeof battery.control_enabled !== 'boolean' ||
          !['idle', 'charging', 'discharging'].includes(battery.state) ||
          ![
            battery.voltage,
            battery.current,
            battery.temperature,
            battery.last_seen,
            battery.last_seen_unix,
            battery.cycle_count,
            battery.rated_capacity_ah,
            battery.discharge_current_sign,
            battery.accumulated_discharge_ah,
            battery.equivalent_full_cycles,
          ].every(Number.isFinite) ||
          battery.last_seen < 0 ||
          battery.last_seen_unix < 0 ||
          battery.cycle_count < 0 ||
          battery.rated_capacity_ah <= 0 ||
          ![1, -1].includes(battery.discharge_current_sign) ||
          battery.accumulated_discharge_ah < 0 ||
          battery.equivalent_full_cycles < 0
        ) {
          throw new Error('The backend returned malformed battery data.');
        }
        ids.add(battery.id);
      }
      state.batteries = response.batteries;
      if (!ids.has(state.selectedId)) state.selectedId = '';
      state.error = '';
      state.lastUpdated = new Date();
    } catch (error) {
      if (
        generation === requestGeneration &&
        !(error instanceof DOMException && error.name === 'AbortError')
      ) {
        state.error = friendlyError(error);
      }
    } finally {
      if (generation === requestGeneration) {
        if (controller === currentController) controller = null;
        state.loading = false;
        state.refreshing = false;
        inFlight = null;
      }
    }
  })();
  inFlight = refreshTask;
  return refreshTask;
}

async function poll(generation: number): Promise<void> {
  await refresh();
  if (active && generation === pollGeneration) {
    timer = setTimeout(() => void poll(generation), POLL_INTERVAL_MS);
  }
}

function startPolling(): void {
  if (active) return;
  active = true;
  const generation = ++pollGeneration;
  void poll(generation);
}

function stopPolling(): void {
  active = false;
  pollGeneration++;
  if (timer !== null) clearTimeout(timer);
  timer = null;
  controller?.abort();
  controller = null;
  requestGeneration++;
  inFlight = null;
  state.loading = false;
  state.refreshing = false;
  // Keep the selected battery and last fleet snapshot across route changes.
}

function selectBattery(id: string): void {
  if (state.batteries.some((battery) => battery.id === id)) state.selectedId = id;
}

async function registerBattery(input: FleetRegistration): Promise<void> {
  if (
    !isValidFleetId(input.id) ||
    !isValidFleetName(input.name) ||
    !/^[A-Fa-f0-9]{64}$/.test(input.device_token)
  ) {
    throw new Error('Enter a valid battery ID, name and generated device token.');
  }
  const configurationError = validateFleetConfiguration(input);
  if (configurationError) throw new Error(configurationError);
  try {
    await api.fleetRegister(input);
    await refresh(true);
  } catch (error) {
    if (error instanceof ApiError) throw new ApiError(friendlyError(error), error.status);
    throw error;
  }
}

async function removeBattery(id: string): Promise<void> {
  if (!isValidFleetId(id)) throw new Error('Invalid battery ID.');
  state.actionBusy = id + ':remove';
  try {
    await api.fleetRemove(id);
    await refresh(true);
  } catch (error) {
    throw new Error(friendlyError(error));
  } finally {
    state.actionBusy = '';
  }
}

async function runControl(id: string, action: FleetAction): Promise<void> {
  const battery = state.batteries.find((item) => item.id === id);
  if (!battery || !isValidFleetId(id)) throw new Error('Select a registered battery first.');
  if (!battery.control_enabled) throw new Error('Controls are not commissioned for this battery.');
  if (action !== 'stop' && (battery.state !== 'idle' || !battery.safe || !battery.online)) {
    throw new Error('Charge and discharge require an online, safe battery in the idle state.');
  }
  state.actionBusy = id + ':' + action;
  try {
    await api.fleetControl(id, action);
    const expectedState =
      action === 'charge' ? 'charging' : action === 'discharge' ? 'discharging' : 'idle';
    await refresh(true);
    if (state.batteries.find((item) => item.id === id)?.state !== expectedState) {
      state.error =
        'The command was accepted, but the latest fleet snapshot has not reflected it yet.';
    }
  } catch (error) {
    throw new Error(friendlyError(error));
  } finally {
    state.actionBusy = '';
  }
}

export function useFleetStore() {
  return {
    state: readonly(state),
    selected,
    refresh: () => refresh(),
    startPolling,
    stopPolling,
    selectBattery,
    registerBattery,
    removeBattery,
    runControl,
  };
}

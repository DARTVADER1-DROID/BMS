import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';

const api = vi.hoisted(() => ({
  fleetGet: vi.fn(),
  fleetControl: vi.fn(),
}));
const fleet = vi.hoisted(() => ({
  state: { selectedId: 'pack-1' },
  runControl: vi.fn(),
}));

vi.mock('../src/services/api/client', () => ({ api }));
vi.mock('../src/features/fleet/fleet-store', () => ({
  useFleetStore: () => fleet,
}));

const snapshot = {
  id: 'pack-1',
  name: 'Pack One',
  state: 'idle',
  online: true,
  safe: true,
  control_enabled: true,
  voltage: 12.4,
  current: 2.1,
  temperature: 28,
  last_seen: 12,
  last_seen_unix: 1760000000,
  cycle_count: 12,
  rated_capacity_ah: 10,
  discharge_current_sign: 1,
  accumulated_discharge_ah: 2.5,
  equivalent_full_cycles: 12.25,
  soc: 75,
  soh: 92,
  rul: 180,
  warning: '',
};

async function loadStore() {
  vi.resetModules();
  const module = await import('../src/features/dashboard/dashboard-store');
  return module.useDashboardStore();
}

describe('selected battery dashboard store', () => {
  beforeEach(() => {
    fleet.state.selectedId = 'pack-1';
    fleet.runControl.mockReset();
    fleet.runControl.mockResolvedValue(undefined);
    api.fleetGet.mockReset();
    api.fleetGet.mockResolvedValue(snapshot);
    api.fleetControl.mockReset();
    api.fleetControl.mockResolvedValue({ message: 'accepted' });
  });

  afterEach(() => {
    vi.useRealTimers();
    vi.clearAllMocks();
  });

  it('loads a battery-scoped snapshot and derives dashboard metrics', async () => {
    const store = await loadStore();
    await store.refresh();

    expect(api.fleetGet).toHaveBeenCalledWith('pack-1', expect.any(AbortSignal));
    expect(store.isLive.value).toBe(true);
    expect(store.state.batteryId).toBe('pack-1');
    expect(store.state.telemetry?.voltage).toBe(12.4);
    expect(store.state.soc).toBe(75);
    expect(store.state.soh).toBe(92);
    expect(store.state.rul).toBe(180);
    expect(store.state.cycleCount).toBe(12);
    expect(store.state.voltageHistory).toEqual([12.4]);
  });

  it('does not request global telemetry when no battery is selected', async () => {
    fleet.state.selectedId = '';
    const store = await loadStore();
    await store.refresh();

    expect(api.fleetGet).not.toHaveBeenCalled();
    expect(store.state.telemetry).toBeNull();
    expect(store.state.batteryId).toBe('');
  });

  it('preserves the last known snapshot and marks it stale on API failure', async () => {
    const store = await loadStore();
    await store.refresh();
    api.fleetGet.mockRejectedValueOnce(new Error('network unavailable'));

    await store.refresh();

    expect(store.state.telemetry?.voltage).toBe(12.4);
    expect(store.state.stale).toBe(true);
    expect(store.state.connected).toBe(false);
    expect(store.state.error).toContain('network unavailable');
  });

  it('marks offline battery readings as stale', async () => {
    api.fleetGet.mockResolvedValueOnce({ ...snapshot, online: false });
    const store = await loadStore();
    await store.refresh();

    expect(store.state.stale).toBe(true);
    expect(store.state.hardwareConnected).toBe(false);
    expect(store.state.telemetry?.voltage).toBe(12.4);
  });

  it('ignores a response for a battery that is no longer selected', async () => {
    let resolveSnapshot: ((value: typeof snapshot) => void) | undefined;
    api.fleetGet.mockImplementationOnce(
      () =>
        new Promise((resolve) => {
          resolveSnapshot = resolve;
        }),
    );
    const store = await loadStore();
    const pending = store.refresh();
    fleet.state.selectedId = 'pack-2';
    resolveSnapshot?.(snapshot);
    await pending;

    expect(store.state.batteryId).toBe('');
    expect(store.state.telemetry).toBeNull();
  });

  it('bounds telemetry history to 60 samples', async () => {
    const store = await loadStore();
    for (let index = 0; index < 65; index += 1) {
      api.fleetGet.mockResolvedValueOnce({ ...snapshot, voltage: index });
      await store.refresh();
    }
    expect(store.state.voltageHistory).toHaveLength(60);
    expect(store.state.voltageHistory[0]).toBe(5);
    expect(store.state.voltageHistory.at(-1)).toBe(64);
  });

  it('uses a one-second polling interval and stops cleanly', async () => {
    vi.useFakeTimers();
    const store = await loadStore();
    store.startPolling();
    await vi.advanceTimersByTimeAsync(0);
    expect(api.fleetGet).toHaveBeenCalledTimes(1);
    await vi.advanceTimersByTimeAsync(1000);
    expect(api.fleetGet).toHaveBeenCalledTimes(2);
    store.stopPolling();
    await vi.advanceTimersByTimeAsync(3000);
    expect(api.fleetGet).toHaveBeenCalledTimes(2);
  });

  it('targets the selected battery for commands and refreshes its snapshot', async () => {
    const store = await loadStore();
    await store.refresh();
    await expect(store.runCommand('stop')).resolves.toBe('stop command accepted');

    expect(api.fleetControl).toHaveBeenCalledWith('pack-1', 'stop');
    expect(api.fleetGet).toHaveBeenCalledTimes(2);
  });
});

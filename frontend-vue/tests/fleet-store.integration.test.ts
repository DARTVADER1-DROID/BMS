import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';

const api = vi.hoisted(() => ({
  fleetList: vi.fn(),
  fleetRegister: vi.fn(),
  fleetRemove: vi.fn(),
  fleetControl: vi.fn(),
}));

vi.mock('../src/services/api/client', () => ({
  api,
  ApiError: class ApiError extends Error {
    constructor(
      message: string,
      public readonly status: number,
    ) {
      super(message);
      this.name = 'ApiError';
    }
  },
}));

const battery = {
  id: 'pack-new',
  name: 'New Pack',
  state: 'idle',
  online: true,
  safe: true,
  control_enabled: false,
  voltage: 3.7,
  current: 0.1,
  temperature: 25,
  last_seen: 1,
  last_seen_unix: 1760000000,
  cycle_count: 0,
  rated_capacity_ah: 10,
  discharge_current_sign: 1,
  accumulated_discharge_ah: 0,
  equivalent_full_cycles: 0,
};

const registration = {
  id: 'pack-new',
  name: 'New Pack',
  device_token: 'ab'.repeat(32),
  voltage_min: 2.5,
  voltage_max: 4.3,
  current_min: -5,
  current_max: 5,
  temperature_min: 0,
  temperature_max: 60,
  soc_voltage_min: 2.5,
  soc_voltage_max: 4.2,
  rated_useful_life: 1000,
  rated_capacity_ah: 10,
  discharge_current_sign: 1 as const,
  control_enabled: false,
};

async function loadStore() {
  vi.resetModules();
  const module = await import('../src/features/fleet/fleet-store');
  return module.useFleetStore();
}

describe('fleet store authoritative refresh', () => {
  beforeEach(() => {
    api.fleetList.mockReset();
    api.fleetRegister.mockReset();
    api.fleetRemove.mockReset();
    api.fleetControl.mockReset();
    api.fleetRegister.mockResolvedValue({ message: 'registered' });
    api.fleetRemove.mockResolvedValue({ message: 'removed' });
    api.fleetControl.mockResolvedValue({ message: 'accepted' });
    api.fleetList.mockResolvedValue({ batteries: [], count: 0 });
  });

  afterEach(() => vi.clearAllMocks());

  it('aborts an old poll and ignores its stale response after registration', async () => {
    const staleRequest: {
      signal?: AbortSignal;
      resolve?: (snapshot: { batteries: (typeof battery)[]; count: number }) => void;
    } = {};
    api.fleetList.mockImplementationOnce((signal: AbortSignal) => {
      staleRequest.signal = signal;
      return new Promise((resolve) => {
        staleRequest.resolve = resolve;
      });
    });

    const store = await loadStore();
    store.startPolling();
    expect(api.fleetList).toHaveBeenCalledTimes(1);

    api.fleetList.mockResolvedValueOnce({ batteries: [battery], count: 1 });
    await store.registerBattery(registration);

    expect(staleRequest.signal?.aborted).toBe(true);
    expect(store.state.batteries.map((item) => item.id)).toEqual(['pack-new']);
    expect(store.state.selectedId).toBe('');

    staleRequest.resolve?.({ batteries: [], count: 0 });
    await Promise.resolve();
    await Promise.resolve();
    expect(store.state.batteries.map((item) => item.id)).toEqual(['pack-new']);
    store.stopPolling();
  });

  it('does not auto-select the first battery and preserves selection on route stop', async () => {
    const store = await loadStore();
    api.fleetList.mockResolvedValueOnce({ batteries: [battery], count: 1 });
    await store.refresh();

    expect(store.state.selectedId).toBe('');
    store.selectBattery('pack-new');
    store.stopPolling();

    expect(store.state.selectedId).toBe('pack-new');
    expect(store.state.batteries).toHaveLength(1);
  });

  it('forces an authoritative snapshot after unregistering a battery', async () => {
    const store = await loadStore();
    api.fleetList.mockResolvedValueOnce({ batteries: [battery], count: 1 });
    await store.refresh();
    api.fleetList.mockResolvedValueOnce({ batteries: [], count: 0 });

    await store.removeBattery('pack-new');

    expect(api.fleetRemove).toHaveBeenCalledWith('pack-new');
    expect(api.fleetList).toHaveBeenCalledTimes(2);
    expect(store.state.batteries).toEqual([]);
  });
});

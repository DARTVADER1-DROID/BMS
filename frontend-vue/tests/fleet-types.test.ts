import { describe, expect, it } from 'vitest';
import {
  createDeviceToken,
  isValidFleetId,
  isValidFleetName,
  validateFleetConfiguration,
} from '../src/features/fleet/fleet-types';

describe('fleet input contracts', () => {
  it('accepts only backend-compatible battery identifiers', () => {
    expect(isValidFleetId('rack-a.01_pack')).toBe(true);
    expect(isValidFleetId('')).toBe(false);
    expect(isValidFleetId('bad/id')).toBe(false);
    expect(isValidFleetId('x'.repeat(37))).toBe(false);
    expect(isValidFleetId('white space')).toBe(false);
  });

  it('accepts printable bounded names and rejects control characters', () => {
    expect(isValidFleetName('Rack A Pack 01')).toBe(true);
    expect(isValidFleetName('')).toBe(false);
    expect(isValidFleetName('bad\nname')).toBe(false);
    expect(isValidFleetName('x'.repeat(64))).toBe(false);
  });

  it('enforces the numeric bounds used by the C fleet registry', () => {
    const valid = {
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
    };
    expect(validateFleetConfiguration(valid)).toBe('');
    expect(validateFleetConfiguration({ ...valid, temperature_max: 301 })).not.toBe('');
    expect(validateFleetConfiguration({ ...valid, voltage_min: 4.3 })).not.toBe('');
    expect(validateFleetConfiguration({ ...valid, rated_useful_life: -1 })).not.toBe('');
    expect(validateFleetConfiguration({ ...valid, rated_capacity_ah: 0 })).not.toBe('');
    expect(validateFleetConfiguration({ ...valid, current_max: Number.NaN })).not.toBe('');
  });

  it('generates a 256-bit hexadecimal device credential from Web Crypto', () => {
    const source = {
      getRandomValues<T extends ArrayBufferView | null>(array: T): T {
        if (array) new Uint8Array(array.buffer, array.byteOffset, array.byteLength).fill(0xab);
        return array;
      },
    } as Crypto;
    const token = createDeviceToken(source);
    expect(token).toBe('ab'.repeat(32));
    expect(token).toMatch(/^[a-f0-9]{64}$/);
  });
});

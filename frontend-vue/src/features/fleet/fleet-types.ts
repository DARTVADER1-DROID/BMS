import type { FleetBatteryResponse, FleetRegistrationRequest } from '../../services/api/contracts';

export type FleetAction = 'charge' | 'discharge' | 'stop';
export type FleetBattery = FleetBatteryResponse;
export type FleetRegistration = FleetRegistrationRequest;

export function isValidFleetId(value: string): boolean {
  return value.length >= 1 && value.length <= 36 && /^[A-Za-z0-9_.-]+$/.test(value);
}

export function isValidFleetName(value: string): boolean {
  return value.length >= 1 && value.length <= 63 && /^[\x20-\x7E]+$/.test(value);
}

export function createDeviceToken(cryptoSource: Crypto = crypto): string {
  const bytes = new Uint8Array(32);
  cryptoSource.getRandomValues(bytes);
  return Array.from(bytes, (byte) => byte.toString(16).padStart(2, '0')).join('');
}

export function validateFleetConfiguration(
  input: Pick<
    FleetRegistration,
    | 'voltage_min'
    | 'voltage_max'
    | 'current_min'
    | 'current_max'
    | 'temperature_min'
    | 'temperature_max'
    | 'soc_voltage_min'
    | 'soc_voltage_max'
    | 'rated_useful_life'
    | 'rated_capacity_ah'
    | 'discharge_current_sign'
  >,
): string {
  const fields = [
    input.voltage_min,
    input.voltage_max,
    input.current_min,
    input.current_max,
    input.temperature_min,
    input.temperature_max,
    input.soc_voltage_min,
    input.soc_voltage_max,
    input.rated_useful_life,
    input.rated_capacity_ah,
    input.discharge_current_sign,
  ];
  if (!fields.every(Number.isFinite)) return 'All configuration values must be finite numbers.';
  if (
    input.voltage_min >= input.voltage_max ||
    input.current_min >= input.current_max ||
    input.temperature_min >= input.temperature_max ||
    input.soc_voltage_min >= input.soc_voltage_max
  ) {
    return 'Every minimum must be smaller than its corresponding maximum.';
  }
  if (
    input.voltage_min < -1000 ||
    input.voltage_max > 1000 ||
    input.current_min < -10000 ||
    input.current_max > 10000 ||
    input.temperature_min < -200 ||
    input.temperature_max > 300 ||
    input.soc_voltage_min < -1000 ||
    input.soc_voltage_max > 1000 ||
    input.rated_useful_life < 0 ||
    input.rated_capacity_ah <= 0 ||
    input.rated_capacity_ah > 1000000 ||
    ![1, -1].includes(input.discharge_current_sign)
  ) {
    return 'One or more values exceed the limits accepted by the BMS backend.';
  }
  return '';
}

export type FleetAction = "charge" | "discharge" | "stop";

export interface FleetBattery {
  id: string;
  name: string;
  state: string;
  online: boolean;
  safe: boolean;
  control_enabled: boolean;
  voltage: number;
  current: number;
  temperature: number;
  last_seen: number;
  cycle_count: number;
}

export interface FleetListResponse {
  batteries: FleetBattery[];
  count: number;
}

export interface FleetMutationResponse {
  error?: string;
  message?: string;
}

export interface FleetRegistration {
  id: string;
  name: string;
  device_token: string;
  voltage_min: number;
  voltage_max: number;
  current_min: number;
  current_max: number;
  temperature_min: number;
  temperature_max: number;
  soc_voltage_min: number;
  soc_voltage_max: number;
  rated_useful_life: number;
  control_enabled: boolean;
}

export function isValidFleetId(value: string): boolean {
  return value.length >= 1 && value.length <= 36 &&
    /^[A-Za-z0-9_.-]+$/.test(value);
}

export function isValidFleetName(value: string): boolean {
  return value.length >= 1 && value.length <= 63 &&
    /^[\x20-\x7E]+$/.test(value);
}

export function createDeviceToken(cryptoSource: Crypto = crypto): string {
  const bytes = new Uint8Array(32);
  cryptoSource.getRandomValues(bytes);
  return Array.from(bytes, (byte) => byte.toString(16).padStart(2, "0")).join("");
}

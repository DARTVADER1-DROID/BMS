export interface HealthResponse {
  message: string;
  implementation: string;
  control_enabled: boolean;
}
export interface TelemetryResponse {
  voltage: number;
  current: number;
  temperature: number;
  time: number;
  hardware_connection: boolean;
}
export interface StateResponse {
  state: string;
  warning_messages?: string | string[] | Record<string, string>;
}
export interface HardwareResponse {
  hardware_connection: boolean;
}
export interface SocResponse {
  s_o_c: number | null;
}
export interface SohResponse {
  s_o_h: number | null;
}
export interface RulResponse {
  r_u_l: number | null;
}
export interface ControlResponse {
  message?: string;
  state?: string;
}
export interface LoginResponse {
  authenticated: true;
  username: string;
  csrf_token: string;
}
export interface SessionResponse {
  username: string;
  csrf_token?: string;
}

export interface FleetBatteryResponse {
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
  last_seen_unix: number;
  cycle_count: number;
  rated_capacity_ah: number;
  discharge_current_sign: 1 | -1;
  accumulated_discharge_ah: number;
  equivalent_full_cycles: number;
  soc?: number | null;
  soh?: number | null;
  rul?: number | null;
  warning?: string;
}
export interface FleetListResponse {
  batteries: FleetBatteryResponse[];
  count: number;
}
export interface FleetRegistrationRequest {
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
  rated_capacity_ah: number;
  discharge_current_sign: 1 | -1;
  control_enabled: boolean;
}
export interface FleetMutationResponse {
  error?: string;
  message?: string;
}

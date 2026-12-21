import type {
  ControlResponse,
  HardwareResponse,
  HealthResponse,
  LoginResponse,
  RulResponse,
  SessionResponse,
  SocResponse,
  SohResponse,
  StateResponse,
  TelemetryResponse,
  FleetListResponse,
  FleetMutationResponse,
  FleetRegistrationRequest,
} from './contracts';

export class ApiError extends Error {
  constructor(
    message: string,
    public readonly status: number,
  ) {
    super(message);
    this.name = 'ApiError';
  }
}

export function readCsrfCookie(cookieString: string): string {
  const entry = cookieString
    .split(';')
    .map((part) => part.trim())
    .find((part) => part.startsWith('__Host-bms_csrf='));
  if (!entry) return '';
  try {
    return decodeURIComponent(entry.slice('__Host-bms_csrf='.length));
  } catch {
    return '';
  }
}

export function createApiClient(
  baseUrl: string,
  fetchImplementation: typeof fetch = fetch,
) {
  const base = baseUrl.replace(/\/$/, '');
  let csrfToken = '';

  function rememberCsrfToken(payload: unknown): void {
    if (payload && typeof payload === 'object' && 'csrf_token' in payload) {
      const candidate = (payload as { csrf_token?: unknown }).csrf_token;
      if (
        typeof candidate === 'string' &&
        /^[a-f0-9]{64}$/i.test(candidate)
      ) {
        csrfToken = candidate;
      }
    }
  }

  async function request<T>(
    path: string,
    options: RequestInit = {},
    fleetRoute = false,
  ): Promise<T> {
    const method = (options.method || 'GET').toUpperCase();
    const headers = new Headers(options.headers);
    const isLogin = path === '/auth/login';
    if (options.body && !headers.has('Content-Type')) {
      headers.set('Content-Type', 'application/json');
    }
    if (!['GET', 'HEAD', 'OPTIONS'].includes(method) && !isLogin) {
      const cookieToken =
        typeof document === 'undefined'
          ? ''
          : readCsrfCookie(document.cookie);
      const csrf = csrfToken || cookieToken;
      if (csrf) headers.set('X-CSRF-Token', csrf);
    }

    const requestUrl =
      fleetRoute && base.endsWith('/api')
        ? base.slice(0, -4) + path
        : base + path;
    const response = await fetchImplementation(requestUrl, {
      ...options,
      method,
      headers,
      credentials: 'include',
    });
    if (response.status === 401 && !isLogin) csrfToken = '';
    if (
      response.status === 401 &&
      !isLogin &&
      typeof window !== 'undefined'
    ) {
      window.dispatchEvent(new Event('bms:unauthorized'));
    }
    if (!response.ok) {
      let message = `Request failed (HTTP ${response.status})`;
      try {
        const payload = (await response.json()) as {
          error?: string;
          message?: string;
        };
        message = payload.message || payload.error || message;
      } catch {
        /* Non-JSON error response. */
      }
      throw new ApiError(message, response.status);
    }
    if (response.status === 204) return undefined as T;
    const payload = (await response.json()) as T;
    rememberCsrfToken(payload);
    return payload;
  }

  return {
    health: () => request<HealthResponse>('/health'),
    login: (username: string, password: string) =>
      request<LoginResponse>('/auth/login', {
        method: 'POST',
        body: JSON.stringify({ username, password }),
      }),
    session: () => request<SessionResponse>('/auth/me'),
    logout: async () => {
      try {
        return await request<{ authenticated: false }>('/auth/logout', {
          method: 'POST',
        });
      } finally {
        csrfToken = '';
      }
    },
    telemetry: () => request<TelemetryResponse>('/data'),
    state: () => request<StateResponse>('/state'),
    hardware: () => request<HardwareResponse>('/hardware_connection'),
    soc: () => request<SocResponse>('/s_o_c'),
    soh: () => request<SohResponse>('/s_o_h'),
    rul: () => request<RulResponse>('/r_u_l'),
    command: (name: 'charge' | 'discharge' | 'stop') =>
      request<ControlResponse>(`/${name}`, { method: 'POST' }),
    updateCycles: (count: number) =>
      request<ControlResponse>(`/cycles?count=${count}`, { method: 'POST' }),
    fleetList: (signal?: AbortSignal) =>
      request<FleetListResponse>('/api/fleet/batteries', { signal }, true),
    fleetRegister: (battery: FleetRegistrationRequest) =>
      request<FleetMutationResponse>(
        '/api/fleet/batteries',
        {
          method: 'POST',
          body: JSON.stringify(battery),
        },
        true,
      ),
    fleetRemove: (id: string) =>
      request<FleetMutationResponse>(
        `/api/fleet/batteries/${encodeURIComponent(id)}`,
        { method: 'DELETE' },
        true,
      ),
    fleetControl: (id: string, action: 'charge' | 'discharge' | 'stop') =>
      request<FleetMutationResponse>(
        `/api/fleet/batteries/${encodeURIComponent(id)}/${action}`,
        { method: 'POST' },
        true,
      ),
  };
}

const configuredBaseUrl = import.meta.env.VITE_API_BASE_URL?.trim();
export const api = createApiClient(configuredBaseUrl || '/api');

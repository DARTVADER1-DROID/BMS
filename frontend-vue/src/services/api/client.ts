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
  FleetBatteryResponse,
} from './contracts';

const CSRF_STORAGE_KEY = 'bms.csrf-token';
const CSRF_HEADER = 'X-CSRF-Token';
const CSRF_TOKEN_PATTERN = /^[a-f0-9]{64}$/i;
const TOKEN_ENDPOINT_RETRIES = 3;
const TOKEN_RETRY_BASE_DELAY_MS = 100;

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

export class ApiError extends Error {
  constructor(
    message: string,
    public readonly status: number,
    public readonly code = '',
  ) {
    super(message);
    this.name = 'ApiError';
  }
}

function getSessionStorage(): Storage | undefined {
  try {
    return typeof window === 'undefined' ? undefined : window.sessionStorage;
  } catch {
    return undefined;
  }
}

function readStoredCsrfToken(): string {
  const value = getSessionStorage()?.getItem(CSRF_STORAGE_KEY) || '';
  return CSRF_TOKEN_PATTERN.test(value) ? value : '';
}

function storeCsrfToken(token: string): void {
  if (!CSRF_TOKEN_PATTERN.test(token)) {
    throw new Error('The CSRF endpoint returned an invalid token.');
  }
  try {
    getSessionStorage()?.setItem(CSRF_STORAGE_KEY, token);
  } catch {
    throw new Error('Unable to store the CSRF token in this browser session.');
  }
}

function clearStoredCsrfToken(): void {
  try {
    getSessionStorage()?.removeItem(CSRF_STORAGE_KEY);
  } catch {
    // Storage can be unavailable in restricted browser contexts.
  }
}

function isCsrfFailure(status: number, payload: unknown): boolean {
  if (status !== 403 || !payload || typeof payload !== 'object') return false;
  const body = payload as { error?: unknown; code?: unknown };
  return body.error === 'csrf_failed' || body.code === 'csrf_failed';
}

async function responsePayload(response: Response): Promise<unknown> {
  if (response.status === 204) return undefined;
  try {
    return await response.json();
  } catch {
    return undefined;
  }
}

export function createApiClient(baseUrl: string, fetchImplementation: typeof fetch = fetch) {
  const base = baseUrl.replace(/\/$/, '');
  let csrfToken = readStoredCsrfToken();
  let csrfRefreshPromise: Promise<string> | null = null;

  function rememberCsrfToken(payload: unknown): void {
    if (!payload || typeof payload !== 'object' || !('csrf_token' in payload)) return;
    const candidate = (payload as { csrf_token?: unknown }).csrf_token;
    if (typeof candidate === 'string' && CSRF_TOKEN_PATTERN.test(candidate)) {
      csrfToken = candidate;
      storeCsrfToken(candidate);
    }
  }

  function clearCsrfToken(): void {
    csrfToken = '';
    clearStoredCsrfToken();
  }

  async function fetchCsrfToken(): Promise<string> {
    let lastError: unknown;
    for (let attempt = 0; attempt < TOKEN_ENDPOINT_RETRIES; attempt++) {
      try {
        const response = await fetchImplementation(base + '/csrf-token', {
          method: 'GET',
          credentials: 'include',
          cache: 'no-store',
          headers: { Accept: 'application/json' },
        });
        const payload = (await responsePayload(response)) as
          { csrf_token?: unknown; error?: unknown; message?: unknown } | undefined;

        if (response.ok) {
          if (
            !payload ||
            typeof payload.csrf_token !== 'string' ||
            !CSRF_TOKEN_PATTERN.test(payload.csrf_token)
          ) {
            throw new ApiError(
              'The CSRF endpoint returned an invalid token.',
              response.status,
              'invalid_csrf_token',
            );
          }
          csrfToken = payload.csrf_token;
          storeCsrfToken(csrfToken);
          return csrfToken;
        }

        const code = payload && typeof payload.error === 'string' ? payload.error : '';
        const error = new ApiError(
          payload && typeof payload.message === 'string'
            ? payload.message
            : `CSRF token request failed (HTTP ${response.status})`,
          response.status,
          code,
        );
        if (response.status === 401) clearCsrfToken();
        if (response.status < 500 && response.status !== 429) throw error;
        lastError = error;
      } catch (error) {
        if (error instanceof ApiError && error.status < 500 && error.status !== 429) {
          throw error;
        }
        lastError = error;
      }

      if (attempt + 1 < TOKEN_ENDPOINT_RETRIES) {
        await new Promise((resolve) =>
          setTimeout(resolve, TOKEN_RETRY_BASE_DELAY_MS * 2 ** attempt),
        );
      }
    }

    throw lastError instanceof Error
      ? lastError
      : new ApiError(
          'Unable to acquire a CSRF token after bounded retries.',
          0,
          'csrf_token_unavailable',
        );
  }

  function refreshCsrfToken(): Promise<string> {
    if (!csrfRefreshPromise) {
      csrfRefreshPromise = fetchCsrfToken().finally(() => {
        csrfRefreshPromise = null;
      });
    }
    return csrfRefreshPromise;
  }

  async function request<T>(
    path: string,
    options: RequestInit = {},
    fleetRoute = false,
    retryCsrf = true,
  ): Promise<T> {
    const method = (options.method || 'GET').toUpperCase();
    const headers = new Headers(options.headers);
    const isLogin = path === '/auth/login';
    const isMutation = !['GET', 'HEAD', 'OPTIONS'].includes(method);

    if (options.body && !headers.has('Content-Type')) {
      headers.set('Content-Type', 'application/json');
    }
    if (isMutation && !isLogin) {
      const cookieToken = typeof document === 'undefined' ? '' : readCsrfCookie(document.cookie);
      const token = csrfToken || readStoredCsrfToken() || cookieToken || (await refreshCsrfToken());
      headers.set(CSRF_HEADER, token);
    }

    const requestUrl = fleetRoute && base.endsWith('/api') ? base.slice(0, -4) + path : base + path;
    const response = await fetchImplementation(requestUrl, {
      ...options,
      method,
      headers,
      credentials: 'include',
    });

    if (response.status === 401 && !isLogin) {
      clearCsrfToken();
      if (typeof window !== 'undefined') {
        window.dispatchEvent(new Event('bms:unauthorized'));
      }
    }

    const payload = await responsePayload(response);
    if (!response.ok) {
      if (retryCsrf && isMutation && !isLogin && isCsrfFailure(response.status, payload)) {
        const refreshedToken = await refreshCsrfToken();
        const retryHeaders = new Headers(options.headers);
        if (options.body && !retryHeaders.has('Content-Type')) {
          retryHeaders.set('Content-Type', 'application/json');
        }
        retryHeaders.set(CSRF_HEADER, refreshedToken);
        return request<T>(path, { ...options, headers: retryHeaders }, fleetRoute, false);
      }

      const body =
        payload && typeof payload === 'object'
          ? (payload as { error?: unknown; code?: unknown; message?: unknown })
          : {};
      throw new ApiError(
        typeof body.message === 'string'
          ? body.message
          : typeof body.error === 'string'
            ? body.error
            : `Request failed (HTTP ${response.status})`,
        response.status,
        typeof body.code === 'string'
          ? body.code
          : typeof body.error === 'string'
            ? body.error
            : '',
      );
    }

    rememberCsrfToken(payload);
    return payload as T;
  }

  return {
    health: () => request<HealthResponse>('/health'),
    login: (username: string, password: string) =>
      request<LoginResponse>('/auth/login', {
        method: 'POST',
        body: JSON.stringify({ username, password }),
      }),
    session: async () => {
      const session = await request<SessionResponse>('/auth/me');
      await refreshCsrfToken();
      return session;
    },
    csrfToken: () => refreshCsrfToken(),
    logout: async () => {
      try {
        return await request<{ authenticated: false }>('/auth/logout', {
          method: 'POST',
        });
      } finally {
        clearCsrfToken();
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
    fleetGet: (id: string, signal?: AbortSignal) =>
      request<FleetBatteryResponse>(
        `/api/fleet/batteries/${encodeURIComponent(id)}`,
        { signal },
        true,
      ),
    fleetRegister: (battery: FleetRegistrationRequest) =>
      request<FleetMutationResponse>(
        '/api/fleet/batteries',
        { method: 'POST', body: JSON.stringify(battery) },
        true,
      ),
    fleetRemove: (id: string) =>
      request<FleetMutationResponse>(
        `/api/fleet/batteries/${encodeURIComponent(id)}`,
        { method: 'DELETE' },
        true,
      ),
    fleetResetCycles: (id: string) =>
      request<FleetMutationResponse>(
        `/api/fleet/batteries/${encodeURIComponent(id)}/cycles/reset`,
        { method: 'POST' },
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

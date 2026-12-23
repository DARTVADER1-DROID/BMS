import { afterEach, describe, expect, it, vi } from 'vitest';
import { ApiError, createApiClient } from '../src/services/api/client';

const TOKEN_A = 'a'.repeat(64);
const TOKEN_B = 'b'.repeat(64);

function jsonResponse(payload: unknown, status = 200): Response {
  return new Response(JSON.stringify(payload), {
    status,
    headers: { 'Content-Type': 'application/json' },
  });
}

function installSessionStorage(initial: Record<string, string> = {}) {
  const values = new Map(Object.entries(initial));
  const storage = {
    getItem: (key: string) => values.get(key) ?? null,
    setItem: (key: string, value: string) => { values.set(key, value); },
    removeItem: (key: string) => { values.delete(key); },
  };
  vi.stubGlobal('window', { sessionStorage: storage, dispatchEvent: vi.fn() });
  return values;
}

describe('CSRF lifecycle', () => {
  afterEach(() => {
    vi.unstubAllGlobals();
    vi.useRealTimers();
  });

  it('fetches a token from the dedicated endpoint and persists it for the tab session', async () => {
    const values = installSessionStorage();
    const fetchMock = vi.fn().mockImplementation((url: string) => Promise.resolve(
      url.endsWith('/auth/me')
        ? jsonResponse({ username: 'operator' })
        : jsonResponse({ csrf_token: TOKEN_A }),
    ));
    const client = createApiClient('/api', fetchMock as unknown as typeof fetch);

    await client.session();

    expect(fetchMock.mock.calls.map(([url]) => url)).toEqual(['/api/auth/me', '/api/csrf-token']);
    expect(values.get('bms.csrf-token')).toBe(TOKEN_A);
  });

  it('restores the token from sessionStorage after a client reload', async () => {
    installSessionStorage({ 'bms.csrf-token': TOKEN_A });
    const fetchMock = vi.fn().mockResolvedValue(jsonResponse({ message: 'removed' }));
    const client = createApiClient('/api', fetchMock as unknown as typeof fetch);

    await client.fleetRemove('pack-1');

    expect(fetchMock).toHaveBeenCalledTimes(1);
    expect(new Headers(fetchMock.mock.calls[0][1].headers).get('X-CSRF-Token')).toBe(TOKEN_A);
  });

  it('refreshes and retries a CSRF failure exactly once', async () => {
    const values = installSessionStorage({ 'bms.csrf-token': TOKEN_A });
    const fetchMock = vi.fn().mockImplementation((url: string, options: RequestInit) => {
      if (url.endsWith('/csrf-token')) return Promise.resolve(jsonResponse({ csrf_token: TOKEN_B }));
      if (url.endsWith('/stop')) {
        const token = new Headers(options.headers).get('X-CSRF-Token');
        return Promise.resolve(token === TOKEN_A
          ? jsonResponse({ error: 'csrf_failed' }, 403)
          : jsonResponse({ message: 'stopped' }));
      }
      return Promise.resolve(jsonResponse({}));
    });
    const client = createApiClient('/api', fetchMock as unknown as typeof fetch);

    await client.command('stop');

    expect(fetchMock.mock.calls.filter(([url]) => url.endsWith('/stop'))).toHaveLength(2);
    expect(fetchMock.mock.calls.filter(([url]) => url.endsWith('/csrf-token'))).toHaveLength(1);
    expect(values.get('bms.csrf-token')).toBe(TOKEN_B);
  });

  it('does not refresh for unrelated 403 responses', async () => {
    installSessionStorage({ 'bms.csrf-token': TOKEN_A });
    const fetchMock = vi.fn().mockResolvedValue(jsonResponse({ error: 'forbidden' }, 403));
    const client = createApiClient('/api', fetchMock as unknown as typeof fetch);

    await expect(client.command('stop')).rejects.toMatchObject({ status: 403 });
    expect(fetchMock).toHaveBeenCalledTimes(1);
  });

  it('does not retry a second CSRF failure', async () => {
    installSessionStorage({ 'bms.csrf-token': TOKEN_A });
    const fetchMock = vi.fn().mockImplementation((url: string) => Promise.resolve(
      url.endsWith('/csrf-token')
        ? jsonResponse({ csrf_token: TOKEN_B })
        : jsonResponse({ error: 'csrf_failed' }, 403),
    ));
    const client = createApiClient('/api', fetchMock as unknown as typeof fetch);

    await expect(client.command('stop')).rejects.toBeInstanceOf(ApiError);
    expect(fetchMock.mock.calls.filter(([url]) => url.endsWith('/stop'))).toHaveLength(2);
    expect(fetchMock.mock.calls.filter(([url]) => url.endsWith('/csrf-token'))).toHaveLength(1);
  });

  it('bounds transient token endpoint failures with exponential backoff', async () => {
    installSessionStorage();
    vi.useFakeTimers();
    const fetchMock = vi.fn().mockResolvedValue(jsonResponse({ error: 'temporarily_unavailable' }, 503));
    const client = createApiClient('/api', fetchMock as unknown as typeof fetch);
    const pending = expect(client.csrfToken()).rejects.toMatchObject({ status: 503 });

    await vi.advanceTimersByTimeAsync(300);
    await pending;
    expect(fetchMock).toHaveBeenCalledTimes(3);
  });

  it('shares one refresh across concurrent failed mutations', async () => {
    installSessionStorage({ 'bms.csrf-token': TOKEN_A });
    let refreshCount = 0;
    const fetchMock = vi.fn().mockImplementation(async (url: string, options: RequestInit) => {
      if (url.endsWith('/csrf-token')) {
        refreshCount++;
        await Promise.resolve();
        return jsonResponse({ csrf_token: TOKEN_B });
      }
      const token = new Headers(options.headers).get('X-CSRF-Token');
      return token === TOKEN_A
        ? jsonResponse({ error: 'csrf_failed' }, 403)
        : jsonResponse({ message: 'accepted' });
    });
    const client = createApiClient('/api', fetchMock as unknown as typeof fetch);

    await Promise.all([
      client.command('stop'),
      client.command('charge'),
      client.command('discharge'),
    ]);

    expect(refreshCount).toBe(1);
    expect(fetchMock).toHaveBeenCalledTimes(7);
  });

  it('clears the stored token after logout', async () => {
    const values = installSessionStorage({ 'bms.csrf-token': TOKEN_A });
    const fetchMock = vi.fn().mockResolvedValue(jsonResponse({ authenticated: false }));
    const client = createApiClient('/api', fetchMock as unknown as typeof fetch);

    await client.logout();

    expect(values.has('bms.csrf-token')).toBe(false);
  });
});

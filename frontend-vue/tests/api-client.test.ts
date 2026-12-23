import { describe, expect, it, vi } from "vitest";
import { ApiError, createApiClient, readCsrfCookie } from "../src/services/api/client";

describe("API client", () => {
  it("reads only the CSRF cookie and safely decodes it", () => {
    expect(readCsrfCookie("other=x; __Host-bms_csrf=abc%2F123")).toBe("abc/123");
    expect(readCsrfCookie("bms_csrf=wrong")).toBe("");
    expect(readCsrfCookie("__Host-bms_csrf=%E0%A4%A")).toBe("");
  });
  it("sends credentials and the CSRF header for state-changing requests", async () => {
    vi.stubGlobal("document", { cookie: "__Host-bms_csrf=test-token" });
    const fetchMock = vi.fn().mockResolvedValue(new Response('{"message":"accepted"}', { status: 200 }));
    const client = createApiClient("https://api.example.test/", fetchMock as unknown as typeof fetch);
    await client.command("stop");
    const [url, options] = fetchMock.mock.calls[0] as [string, RequestInit];
    expect(url).toBe("https://api.example.test/stop");
    expect(options.credentials).toBe("include");
    expect(new Headers(options.headers).get("X-CSRF-Token")).toBe("test-token");
    vi.unstubAllGlobals();
  });
  it("uses the CSRF token returned by login when the API cookie is cross-origin", async () => {
    const fetchMock = vi.fn()
      .mockResolvedValueOnce(new Response(JSON.stringify({ authenticated: true, username: "operator", csrf_token: "a".repeat(64) }), { status: 200 }))
      .mockResolvedValueOnce(new Response('{"message":"registered"}', { status: 201 }));
    const client = createApiClient("https://api.example.test/api", fetchMock as unknown as typeof fetch);
    await client.login("operator", "secret");
    await client.fleetRegister({ id: "pack-1", name: "Pack 1", device_token: "b".repeat(64), voltage_min: 2.5, voltage_max: 4.3, current_min: -5, current_max: 5, temperature_min: 0, temperature_max: 60, soc_voltage_min: 2.5, soc_voltage_max: 4.2, rated_useful_life: 1000, rated_capacity_ah: 10, discharge_current_sign: 1, control_enabled: false });
    const [url, options] = fetchMock.mock.calls[1] as [string, RequestInit];
    expect(url).toBe("https://api.example.test/api/fleet/batteries");
    expect(new Headers(options.headers).get("X-CSRF-Token")).toBe("a".repeat(64));
  });
  it("restores the CSRF token from the dedicated endpoint after session validation", async () => {
    const fetchMock = vi.fn()
      .mockResolvedValueOnce(new Response(JSON.stringify({ username: "operator" }), { status: 200 }))
      .mockResolvedValueOnce(new Response(JSON.stringify({ csrf_token: "c".repeat(64) }), { status: 200 }))
      .mockResolvedValueOnce(new Response('{"message":"accepted"}', { status: 200 }));
    const client = createApiClient("https://api.example.test/api", fetchMock as unknown as typeof fetch);
    await client.session();
    await client.fleetRemove("pack-1");
    const options = fetchMock.mock.calls[2][1] as RequestInit;
    expect(new Headers(options.headers).get("X-CSRF-Token")).toBe("c".repeat(64));
  });
  it("does not add CSRF to login requests", async () => {
    const fetchMock = vi.fn().mockResolvedValue(new Response('{"authenticated":true}', { status: 200 }));
    const client = createApiClient("/api", fetchMock as unknown as typeof fetch);
    await client.login("operator", "secret");
    const options = fetchMock.mock.calls[0][1] as RequestInit;
    expect(new Headers(options.headers).has("X-CSRF-Token")).toBe(false);
  });
  it("converts HTTP failures into typed errors", async () => {
    const fetchMock = vi.fn().mockResolvedValue(new Response('{"error":"unauthenticated"}', { status: 401 }));
    const client = createApiClient("/api", fetchMock as unknown as typeof fetch);
    await expect(client.telemetry()).rejects.toMatchObject({
      name: "ApiError", status: 401, message: "unauthenticated",
    } satisfies Partial<ApiError>);
  });
});

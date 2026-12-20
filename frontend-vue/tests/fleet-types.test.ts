import { describe, expect, it } from "vitest";
import { createDeviceToken, isValidFleetId, isValidFleetName } from "../src/features/fleet/fleet-types";

describe("fleet input contracts", () => {
  it("accepts only backend-compatible battery identifiers", () => {
    expect(isValidFleetId("rack-a.01_pack")).toBe(true);
    expect(isValidFleetId("")).toBe(false);
    expect(isValidFleetId("bad/id")).toBe(false);
    expect(isValidFleetId("x".repeat(37))).toBe(false);
    expect(isValidFleetId("white space")).toBe(false);
  });

  it("accepts printable bounded names and rejects control characters", () => {
    expect(isValidFleetName("Rack A Pack 01")).toBe(true);
    expect(isValidFleetName("")).toBe(false);
    expect(isValidFleetName("bad\nname")).toBe(false);
    expect(isValidFleetName("x".repeat(64))).toBe(false);
  });

  it("generates a 256-bit hexadecimal device credential from Web Crypto", () => {
    const source = {
      getRandomValues<T extends ArrayBufferView | null>(array: T): T {
        if (array) new Uint8Array(array.buffer, array.byteOffset, array.byteLength).fill(0xab);
        return array;
      },
    } as Crypto;
    const token = createDeviceToken(source);
    expect(token).toBe("ab".repeat(32));
    expect(token).toMatch(/^[a-f0-9]{64}$/);
  });
});

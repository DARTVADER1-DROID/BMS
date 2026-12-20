import { defineConfig, devices } from "@playwright/test";

export default defineConfig({
  testDir: "./e2e",
  fullyParallel: false,
  forbidOnly: Boolean(process.env.CI),
  retries: process.env.CI ? 1 : 0,
  workers: process.env.CI ? 1 : undefined,
  reporter: "list",
  outputDir: "/tmp/bms-playwright-results",
  use: {
    baseURL: "http://127.0.0.1:4173",
    trace: "retain-on-failure",
    screenshot: "only-on-failure",
    video: "retain-on-failure",
    ...devices["Desktop Chrome"],
  },
  webServer: {
    command: "npm run build && npm start",
    url: "http://127.0.0.1:4173/healthz",
    reuseExistingServer: !process.env.CI,
    timeout: 60_000,
    env: {
      PORT: "4173",
      BMS_API_ORIGIN:
        process.env.BMS_API_ORIGIN ??
        process.env.VITE_API_PROXY_TARGET ??
        "http://127.0.0.1:18080",
      BMS_PROXY_SHARED_SECRET:
        process.env.BMS_PROXY_SHARED_SECRET ??
        "local_test_proxy_secret_0123456789abcdef",
    },
  },
});

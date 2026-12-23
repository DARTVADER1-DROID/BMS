# BMS deployment and operations

## Production topology

| Component | Render service | Configuration |
|---|---|---|
| Vue dashboard | `bms-dashboard-app` (Node Web Service) | branch `main`, root `frontend-vue`, Node 22, same-origin API proxy, health check `/healthz` |
| Native C API | `bms-c-api` (Docker Web Service) | deployment ref `rewrite/c-backend`, Docker context `backend-c`, Dockerfile `backend-c/Dockerfile` |
| Legacy static dashboard | `bms-dashboard-vue` (Static Site) | retained during migration, but its cross-origin cookie/CSRF path is not a validated authentication fallback |

The active dashboard is [https://bms-dashboard-app.onrender.com](https://bms-dashboard-app.onrender.com). The C API is [https://bms-c-api.onrender.com](https://bms-c-api.onrender.com). Both services run in Singapore. Keep the C API at one instance: fleet registry and authentication session state are process-local.

The C API uses a deployment-only Git ref. GitHub Actions mirrors a `main` commit to `rewrite/c-backend` only after the C backend CI succeeds. Do not use that ref for feature development.

## Dashboard web service

Render configuration for `bms-dashboard-app`:

- Repository: `https://github.com/DARTVADER1-DROID/BMS`
- Branch: `main`; root directory: `frontend-vue`
- Runtime: Node.js 22; one free-plan instance in Singapore
- Build: `npm install --global npm@11 && npm install --include=dev --no-audit && npm run build`
- Start: `NODE_ENV=production npm start`
- Health check: `/healthz`
- Automatic deploy: disabled. Trigger a Render deploy of the latest `main` commit manually only after frontend CI has passed and the matching C API is live.

The build explicitly installs development dependencies because TypeScript/Vue type-checking and Vite are build-time tools. Do not set `NODE_ENV=production` as a Render build environment variable; it can cause npm to omit those dependencies. Production mode is set by the start command.

### Cross-origin CSRF regression — resolved

**Symptom:** Fleet registration/removal could return `403 csrf_failed` when the dashboard and API were served from different origins. The API's `__Host-bms_csrf` cookie is host-only and intentionally unavailable to JavaScript running on the dashboard origin. The frontend previously relied on reading that cookie and did not retain the `csrf_token` returned by the login response. After a page reload, `/auth/me` also returned no token, so the frontend could not restore the CSRF header.

**Root cause:** The browser correctly withheld access to the API-host cookie; the frontend's CSRF-token acquisition path assumed the cookie was readable from the dashboard origin. This was a token-propagation defect, not a reason to weaken cookie scope or credentialed CORS.

**Fix and current token lifecycle:**
- Authenticated `GET /csrf-token` returns the CSRF token only when both the signed session and matching session-bound CSRF cookie are valid. The dashboard proxy exposes this as `GET /api/csrf-token`.
- Login returns the initial token; application session restoration obtains it from the dedicated endpoint when it is not already present in the current tab's session storage.
- The frontend stores the 64-character hexadecimal token in `sessionStorage`, attaches it to every state-changing request, and clears it on logout or an unauthorized session response.
- The C backend derives the CSRF token from the signed session cookie using a keyed HMAC. A CSRF cookie from another session is rejected, even if its matching header is supplied.
- On an explicit `403 csrf_failed`, the central API client performs one shared refresh and retries each original mutation once. Token endpoint transient failures use bounded exponential backoff.
- The same-origin dashboard proxy forwards `X-CSRF-Token` to the API unchanged.

**Regression coverage:** API-client tests verify token use from the login response and restoration from the authenticated session response. Browser E2E tests exercise fleet registration/removal against the real C backend. The production release must keep the API and dashboard versions compatible and complete the browser acceptance checks in the release procedure below.

### Same-origin API proxy

The browser uses relative `/api` requests; do not set `VITE_API_BASE_URL` to the separate API hostname for the active Node dashboard.

- `/api/fleet/*` is forwarded to the C API unchanged.
- Other `/api/*` routes have the leading `/api` removed. For example, `/api/auth/me` is forwarded as `/auth/me`.
- Request cookies, authorization and CSRF headers are forwarded. The API's `Set-Cookie` headers are returned to the browser on the dashboard origin.
- Client-side routes fall back to `index.html`; missing asset paths remain 404 responses.
- The proxy uses a fixed API origin, HTTPS in production, a bounded request body, an upstream timeout and security response headers.

Required dashboard environment:

- `BMS_API_ORIGIN=https://bms-c-api.onrender.com`
- `BMS_PROXY_SHARED_SECRET`: a randomly generated secret of 32–128 characters, stored only in Render. It must match the C API's value.

The dashboard proxy overwrites browser-supplied proxy credentials and does not trust browser-supplied `X-Forwarded-For`. It forwards a validated edge client address as `X-BMS-Client-IP`; the C API uses that address for login rate limiting only when the accompanying `X-BMS-Proxy-Token` matches `BMS_PROXY_SHARED_SECRET` using a constant-time comparison. If the secret is rotated, update both Render services to the same new value before deploying either service. Never commit, print or log the secret.

## C backend service

The C API is a Render Docker Web Service:

- Repository: `https://github.com/DARTVADER1-DROID/BMS`
- Deployment ref: `rewrite/c-backend`
- Docker context: `backend-c`
- Dockerfile: `backend-c/Dockerfile`
- Instances: one; do not scale horizontally while session and fleet state remain in memory.

Preserve the existing configuration and secrets. Required environment includes `BMS_AUTH_USERNAME`, `BMS_AUTH_PASSWORD`, `BMS_SESSION_SECRET`, `BMS_DEVICE_TOKEN`, `BMS_PROXY_SHARED_SECRET`, and the battery-specific calibration limits. Preserve `BMS_ENABLE_CONTROL` in its safe, uncommissioned state until hardware interlocks are commissioned.

The CORS origin setting for the retained legacy static dashboard remains `https://bms-dashboard-vue.onrender.com`. The active Node dashboard calls the API server-to-server through the proxy and does not require browser CORS access to the API hostname. Do not use wildcard credentialed CORS.

## CI and release procedure

Required GitHub Actions checks before merge:

1. **Vue frontend CI** — dependency audit, formatting, type-check, unit tests, Node proxy tests and production build.
2. **C backend CI** — native build, C unit/HTTP integration tests, AddressSanitizer/UndefinedBehaviorSanitizer and HTTP smoke checks.
3. **BMS browser end-to-end tests** — Playwright against the built Node dashboard server and a real C backend. The suite covers authentication, navigation, logout, fleet registration/removal, mobile layout and commissioned-control flows.

Release sequence:

1. Require all three checks to pass on the pull request, then merge to `main`.
2. After C backend CI passes on `main`, GitHub Actions synchronizes that commit to `rewrite/c-backend`; Render auto-deploys the API.
3. Wait until the matching C API deployment is live and its health endpoint responds.
4. Manually deploy the latest `main` commit to `bms-dashboard-app`. Its Render auto-deploy setting is intentionally off, so do not assume a push deploys it.
5. Confirm the Render `/healthz` check passes. Then exercise the dashboard in a browser: sign in, refresh a direct route such as `/fleet`, verify authenticated API requests, register and remove a test battery, confirm logout revokes the session, and verify the dashboard works in a second tab.
6. On a non-energized test setup, verify device-authenticated telemetry and stop behavior. Keep charge/discharge disabled until physical contactors and independent hardware interlocks are commissioned.

The production-proxy regression suite passed in CI against the real C backend before the dashboard release. The initial production deployment was confirmed live by Render and passed its configured `/healthz` health check. Complete the real-user browser acceptance checks above before retiring the retained static dashboard.

## Rollback

Keep `bms-dashboard-vue` available during the migration. If the new dashboard fails, direct users back to the retained dashboard and redeploy the last known-good API/dashboard pair from Render deploy history as appropriate. Keep API and frontend versions compatible. Verify health, sign-in and session revocation after a rollback. Do not suspend or delete the old dashboard until the replacement has passed the full browser acceptance procedure.

## Known operational limits

- Fleet registry capacity is 32 by default and is in-memory. A backend restart clears registrations; re-register devices after restart. It is not durable fleet inventory.
- Authentication/session state is process-local. Keep one backend instance; do not horizontally scale without shared session signing and revocation state.
- Device bearer tokens are credentials. Provision each only to its matching device.
- The user interface's command gating is not a hardware safety system. Independent local protection must de-energize outputs on communication loss, watchdog expiry, sensor fault or unsafe measurements.
- SOC/SOH/RUL outputs are provisional estimates and must not be used as safety inputs.

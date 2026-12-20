# BMS deployment and operations

## Production topology

| Component | Render service | Configuration |
|---|---|---|
| Vue dashboard | `bms-dashboard` (Static Site) | branch `main`, root `frontend-vue`, publish `dist` |
| Native C API | `bms-c-api` (Web Service) | branch `main`, Docker context `backend-c`, Dockerfile `backend-c/Dockerfile` |

Both services should deploy automatically from `main`. The frontend is static; the C service owns authentication, telemetry, fleet state, and controls.

## Dashboard service

Configure the Render Static Site:

- Repository: `https://github.com/DARTVADER1-DROID/BMS`
- Branch: `main`
- Root directory: `frontend-vue`
- Build command: `npm install --no-audit && npm run build`
- Publish directory: `dist`
- Environment variable: `VITE_API_BASE_URL=https://bms-c-api.onrender.com`

Add one SPA rewrite: source `/*`, destination `/index.html`, action `Rewrite`. This is required for direct navigation to `/fleet`, `/diagnostics`, and `/cycles`.

## C backend service

Configure the Render Web Service:

- Repository: `https://github.com/DARTVADER1-DROID/BMS`
- Branch: `main`
- Runtime: Docker
- Docker context: `backend-c`
- Dockerfile: `backend-c/Dockerfile`
- Health check: `/health`
- Instances: one (the current session implementation is process-local).

Preserve the existing secrets and configuration. Required environment includes `BMS_AUTH_USERNAME`, `BMS_AUTH_PASSWORD`, `BMS_SESSION_SECRET`, `BMS_DEVICE_TOKEN`, and battery-specific calibration limits. Set `BMS_CORS_ORIGIN` to the exact dashboard origin once known. Never use a wildcard with credentialed CORS. Do not print secrets into logs or commit them.

## Release checklist

1. Require C backend CI, Vue frontend CI, and browser E2E against the real C backend to pass before merging.
2. Merge to `main`; let Render auto-deploy. Do not queue a second manual deploy if auto-deploy has started.
3. Wait for both Render deploys to become live.
4. Verify the API `/health` endpoint.
5. Open the dashboard, sign in, and test direct navigation to `/fleet`, `/diagnostics`, and `/cycles`.
6. On a non-energized test setup, verify registration/removal, device-authenticated telemetry, and stop behavior.
7. Keep charge/discharge disabled until physical contactors and independent hardware interlocks have been commissioned.

## Rollback

Use each Render service's deploy history to redeploy its previous successful version. Roll back API and dashboard as a compatible pair if their API contracts differ. Verify health and sign-in after rollback. Retain the last known-good deploy until the replacement has passed verification.

## Known operational limits

- Fleet registry capacity is 32 by default and is in-memory. A backend restart clears registrations; re-register devices after restart. It is not durable fleet inventory.
- Authentication/session state is process-local. Keep one backend instance; do not horizontally scale without shared session signing and revocation state.
- Device bearer tokens are credentials. Provision each only to its matching device.
- UI command gating is not a hardware safety system. Independent local protection must de-energize outputs on communication loss, watchdog expiry, sensor fault, or unsafe measurements.
- SOC/SOH/RUL outputs are provisional estimates and must not be used as safety inputs.

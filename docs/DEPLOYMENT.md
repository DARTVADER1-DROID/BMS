# BMS deployment and operations

## Production topology

| Component | Render service | Configuration |
|---|---|---|
| Vue dashboard | `bms-dashboard-vue` (Static Site) | branch `main`, root `frontend-vue`, publish `dist` |
| Native C API | `bms-c-api` (Web Service) | deployment ref `rewrite/c-backend`, Docker context `backend-c`, Dockerfile `backend-c/Dockerfile` |

The Vue Static Site deploys directly from `main`. The API service uses a deployment-only ref because the current Render service configuration does not expose a branch-edit operation here. GitHub Actions mirrors successful C-backend commits from `main` to that ref; Render auto-deploys it. Do not use the deployment ref for feature development.

## Dashboard service

The active Vue Static Site is `https://bms-dashboard-vue.onrender.com`:

- Repository: `https://github.com/DARTVADER1-DROID/BMS`
- Branch: `main`
- Root directory: `frontend-vue`
- Build command: `npm install --no-audit && npm run build`
- Publish directory: `dist`
- Environment variable: `VITE_API_BASE_URL=https://bms-c-api.onrender.com`

The SPA rewrite is `/* -> /index.html`; it enables direct navigation to `/fleet`, `/diagnostics`, and `/cycles`.

## C backend service

The active Render Web Service is `https://bms-c-api.onrender.com`:

- Repository: `https://github.com/DARTVADER1-DROID/BMS`
- Deployment ref: `rewrite/c-backend` (automatically synchronized from successful `main` C-backend CI)
- Runtime: Docker
- Docker context: `backend-c`
- Dockerfile: `backend-c/Dockerfile`
- Instances: one (session implementation is process-local).

Preserve existing secrets. Required environment includes `BMS_AUTH_USERNAME`, `BMS_AUTH_PASSWORD`, `BMS_SESSION_SECRET`, `BMS_DEVICE_TOKEN`, and battery-specific calibration limits. `BMS_CORS_ORIGIN` must equal `https://bms-dashboard-vue.onrender.com`. Never use a wildcard with credentialed CORS or commit/log secrets.

## Release procedure

1. Require C backend CI, Vue frontend CI, and browser E2E against the real C backend to pass before merge.
2. Merge changes into `main`.
3. The Vue Static Site auto-deploys changes under `frontend-vue/`. After a successful C backend CI run on `main`, GitHub Actions updates `rewrite/c-backend`; Render auto-deploys the API.
4. Do not trigger a second manual deploy when auto-deploy has started.
5. Wait for both Render deploys to become live and verify API `/health`.
6. Sign in and test direct navigation to `/fleet`, `/diagnostics`, and `/cycles`.
7. On a non-energized test setup, verify registration/removal, device-authenticated telemetry, and stop behavior.
8. Keep charge/discharge disabled until physical contactors and independent hardware interlocks are commissioned.

## Rollback

Use each Render service's deploy history to redeploy its previous successful version. Roll back API and dashboard as a compatible pair if their API contracts differ. Verify health and sign-in after rollback. Keep the previous static site `bms-dashboard-xvti` available until the new dashboard passes production verification; suspend it only after that point.

## Known operational limits

- Fleet registry capacity is 32 by default and is in-memory. A backend restart clears registrations; re-register devices after restart. It is not durable fleet inventory.
- Authentication/session state is process-local. Keep one backend instance; do not horizontally scale without shared session signing and revocation state.
- Device bearer tokens are credentials. Provision each only to its matching device.
- UI command gating is not a hardware safety system. Independent local protection must de-energize outputs on communication loss, watchdog expiry, sensor fault, or unsafe measurements.
- SOC/SOH/RUL outputs are provisional estimates and must not be used as safety inputs.

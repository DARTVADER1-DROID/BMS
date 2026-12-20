# BMS Vue frontend

The production frontend is a Vue 3 + TypeScript + Vite single-page application. The C backend remains separate and its HTTP API is unchanged.

## Local development

Requires Node.js 20 or newer.

```sh
cd frontend-vue
npm install
cp .env.example .env
npm run dev
```

Vite proxies requests from `/api/*` to the C API origin and strips the `/api` prefix. Override `VITE_API_PROXY_TARGET` for another backend.

## Quality checks

```sh
npm run typecheck
npm test
npm run build
npm run format:write
```

## Render Static Site

Update the existing Static Site service:

- Repository: `DARTVADER1-DROID/BMS`
- Branch: `rewrite/c-backend`
- Root directory: `frontend-vue`
- Build command: `npm install && npm run build`
- Publish directory: `dist`
- Environment: `VITE_API_BASE_URL=https://bms-c-api.onrender.com`

Add an SPA rewrite: source `/*`, destination `/index.html`, action `Rewrite`.

Set `BMS_CORS_ORIGIN` on the C backend to the exact deployed dashboard origin. Credentialed CORS must never use a wildcard origin. The current C backend already issues Secure session and CSRF cookies; the frontend sends credentials and the CSRF header for state-changing requests.

The previous standalone HTML dashboards remain in `frontend/` for rollback. Do not delete them until the new Render deployment and its workflows are verified.

## API compatibility notes

The app uses the existing endpoints: `/health`, `/auth/login`, `/auth/me`, `/auth/logout`, `/data`, `/state`, `/hardware_connection`, `/s_o_c`, `/s_o_h`, `/r_u_l`, `/charge`, `/discharge`, `/stop` and `/cycles?count=N`.

The backend exposes a cycle-count write endpoint but no read endpoint. The cycle screen therefore labels the displayed number as the last value submitted in the current browser session, not as a persisted server value.


## Fleet management

The default authenticated landing page is the fleet dashboard. It uses the C backend fleet API:

- `GET /api/fleet/batteries` for one bounded fleet snapshot every five seconds.
- `POST /api/fleet/batteries` to register a battery.
- `GET /api/fleet/batteries/{id}` is available in the API; the current dashboard uses the list snapshot for selection.
- `DELETE /api/fleet/batteries/{id}` to unregister a battery.
- `POST /api/fleet/batteries/{id}/charge|discharge|stop` for per-device control.

Fleet mutations use the existing authenticated session and CSRF cookie/header. The device bearer token is generated with Web Crypto, shown once after registration, and never written to local storage, cookies, logs, or telemetry requests. Provision it securely to the matching battery.

Charge and discharge are offered only for a selected battery that is online, safe, commissioned, and idle. The backend remains authoritative and revalidates every operation against its BMS state machine and safety interlocks. Stop remains available for a commissioned battery outside the idle state.

The fleet registry is in-memory and has a default capacity of 32. It is cleared when the C backend restarts. The frontend does not persist a copy of the fleet or device credentials.

The fleet route is lazy-loaded. While it is active, the legacy single-battery polling loop is stopped. Fleet polling is sequential (no overlapping requests), bounded to one snapshot, and stopped/aborted when the route is left. The single-battery dashboard defaults to a five-second refresh interval.

# BMS Vue dashboard

Production frontend: Vue 3 + TypeScript + Vite. The native C API is deployed separately.

## Local development

Requires Node.js 22.x and npm 10.8+.

```sh
cd frontend-vue
npm install
cp .env.example .env
npm run dev
```

Vite proxies `/api/*` to `VITE_API_PROXY_TARGET` for local development, preserving `/api/fleet/*` and stripping `/api` for legacy single-battery routes. In production, the Node server provides the same routing on the dashboard's own origin.

## Quality checks

```sh
npm run format:check
npm run typecheck
npm test
npm run test:server
npm run build
npm run test:e2e
```

The browser E2E suite runs against the built Node dashboard server and a real C backend. GitHub Actions builds and starts that backend in CI.

## Production deployment

The active Render dashboard is [bms-dashboard-app](https://bms-dashboard-app.onrender.com), a Node 22 Web Service in Singapore:

- Branch `main`; root directory `frontend-vue`.
- Build: `npm install --global npm@11 && npm install --include=dev --no-audit && npm run build`.
- Start: `NODE_ENV=production npm start`.
- Health check: `/healthz`.
- Automatic deploy is disabled. Manually deploy the latest `main` commit after frontend CI passes and the matching C API deployment is live.

Set `BMS_API_ORIGIN=https://bms-c-api.onrender.com` and `BMS_PROXY_SHARED_SECRET` in Render. The same shared secret must be configured on the C API. Never put it in source control or expose it in logs. Leave `VITE_API_BASE_URL` unset for the active dashboard; browser API calls must remain same-origin.

The Node proxy preserves the path for fleet API routes, removes the leading /api prefix from legacy routes, and forwards session/CSRF cookies. Client-side routes fall back to the dashboard shell, while missing assets return HTTP 404. See [deployment and operations](../docs/DEPLOYMENT.md) for secret rotation, release checks and rollback.

The previous `bms-dashboard-vue` Static Site remains deployed during migration, but its cross-origin cookie/CSRF path has not been validated as an authentication fallback. Do not route authenticated users there unless sign-in, registration, CSRF and logout/revocation tests pass on that path.

## Fleet management

The authenticated landing page is the fleet dashboard. Fleet mutations require the dashboard session and CSRF token. Device tokens are generated with Web Crypto, shown once, and never stored in browser storage; provision each token securely to its matching device.

Charge/discharge require online, safe, commissioned and idle state; the backend revalidates every command. Fleet registration is in-memory (capacity 32 by default) and is cleared when the C backend restarts. The fleet view is lazy-loaded and uses one sequential five-second snapshot poll; polling stops when leaving the route while the selected battery context is preserved. The Single Battery, Diagnostics and Cycle Count views all use the same Fleet selection. Single Battery polls that selected battery's snapshot every second, discards stale responses on battery changes, and never falls back to global legacy telemetry. With no selection, battery-specific metrics and controls are hidden.

## API compatibility

The legacy single-battery API remains available. The cycle screen labels its displayed cycle count as the last value submitted in the current browser session because the backend does not expose a cycle-count read endpoint.

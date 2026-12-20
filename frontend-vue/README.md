# BMS Vue dashboard

Production frontend: Vue 3 + TypeScript + Vite. The native C API is deployed separately.

## Local development

Requires Node.js 20.19+ and npm 10.8+.

```sh
cd frontend-vue
npm install
cp .env.example .env
npm run dev
```

The Vite development server proxies `/api/*` to `VITE_API_PROXY_TARGET`. It preserves `/api/fleet/*` and strips `/api` for legacy single-battery routes.

## Quality checks

```sh
npm run format:check
npm run typecheck
npm test
npm run build
npm run test:e2e
```

The browser E2E suite runs against a real C backend. GitHub Actions builds and starts that backend in CI.

## Production deployment

The intended production topology is a Render Static Site for this directory and a separate Render Web Service for the C API:

- Dashboard branch: `main`
- Dashboard root directory: `frontend-vue`
- Build: `npm install --no-audit && npm run build`
- Publish directory: `dist`
- Frontend environment: `VITE_API_BASE_URL=https://bms-c-api.onrender.com`
- API CORS: `BMS_CORS_ORIGIN` must exactly match the dashboard origin.

Configure the SPA rewrite `/* -> /index.html`. See [deployment and operations](../docs/DEPLOYMENT.md) for service configuration, release checks, and rollback.

## Fleet management

The authenticated landing page is the fleet dashboard. It uses the C fleet API for list, registration, removal, telemetry, and per-device charge/discharge/stop operations. Fleet mutations require the dashboard session and CSRF token.

Device tokens are generated with Web Crypto, shown once, and never stored in browser storage. Provision each token securely to its matching device. Charge/discharge require online, safe, commissioned, and idle state; the backend revalidates every command.

Fleet registration is in-memory (capacity 32 by default) and is cleared when the C backend restarts. The fleet view is lazy-loaded and uses one sequential five-second snapshot poll; polling stops and stale requests are aborted when leaving the route. The single-battery dashboard remains available separately.

## API compatibility

The legacy single-battery API remains available. The cycle screen labels its displayed cycle count as the last value submitted in the current browser session because the backend does not expose a cycle-count read endpoint.

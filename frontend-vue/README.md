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

Vite proxies `/api/*` to `VITE_API_PROXY_TARGET`, preserving `/api/fleet/*` and stripping `/api` for legacy single-battery routes.

## Quality checks

```sh
npm run format:check
npm run typecheck
npm test
npm run build
npm run test:e2e
```

The browser E2E suite runs against a real C backend; GitHub Actions builds and starts that backend in CI.

## Production deployment

The Vue Static Site is `bms-dashboard-vue` on Render, branch `main`, root directory `frontend-vue`, build command `npm install --no-audit && npm run build`, and publish directory `dist`. Set `VITE_API_BASE_URL=https://bms-c-api.onrender.com` and add the SPA rewrite `/* -> /index.html`.

The existing C API service deploys from the `rewrite/c-backend` deployment ref. The `deploy-backend-sync.yml` workflow mirrors a successful `main` C-backend CI commit to that ref, which triggers Render auto-deploy. Set `BMS_CORS_ORIGIN` to exactly `https://bms-dashboard-vue.onrender.com`. See [deployment and operations](../docs/DEPLOYMENT.md).

## Fleet management

The authenticated landing page is the fleet dashboard. Fleet mutations require the dashboard session and CSRF token. Device tokens are generated with Web Crypto, shown once, and never stored in browser storage; provision each token securely to its matching device.

Charge/discharge require online, safe, commissioned, and idle state; the backend revalidates every command. Fleet registration is in-memory (capacity 32 by default) and is cleared when the C backend restarts. The fleet view is lazy-loaded and uses one sequential five-second snapshot poll; polling stops and stale requests are aborted when leaving the route. The single-battery dashboard remains available separately.

## API compatibility

The legacy single-battery API remains available. The cycle screen labels its displayed cycle count as the last value submitted in the current browser session because the backend does not expose a cycle-count read endpoint.

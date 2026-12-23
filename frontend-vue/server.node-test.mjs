import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import http from 'node:http';
import { afterEach, test } from 'node:test';
import { createDashboardServer } from './server.mjs';

const runningServers = [];
const TEST_PROXY_SECRET = 'node_test_proxy_secret_0123456789abcdef';

async function listen(server) {
  await new Promise((resolve, reject) => {
    server.once('error', reject);
    server.listen(0, '127.0.0.1', resolve);
  });
  runningServers.push(server);
  return `http://127.0.0.1:${server.address().port}`;
}

afterEach(async () => {
  await Promise.all(
    runningServers.splice(0).map((server) => new Promise((resolve) => server.close(resolve))),
  );
});

function createDist() {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'bms-dashboard-'));
  fs.mkdirSync(path.join(dir, 'assets'));
  fs.writeFileSync(path.join(dir, 'index.html'), '<!doctype html><main>dashboard shell</main>');
  fs.writeFileSync(path.join(dir, 'assets', 'app.js'), 'console.log("ok")');
  return dir;
}

test('serves health, SPA routes, and immutable assets while keeping missing assets as 404', async () => {
  const distDir = createDist();
  const base = await listen(createDashboardServer({ distDir, apiOrigin: 'http://127.0.0.1:9' }));
  const health = await fetch(base + '/healthz');
  assert.equal(health.status, 200);
  assert.equal((await health.json()).status, 'ok');
  assert.equal(health.headers.get('x-content-type-options'), 'nosniff');

  const route = await fetch(base + '/fleet');
  assert.equal(route.status, 200);
  assert.match(await route.text(), /dashboard shell/);
  const asset = await fetch(base + '/assets/app.js');
  assert.equal(asset.status, 200);
  assert.match(asset.headers.get('content-type'), /javascript/);
  assert.match(asset.headers.get('cache-control'), /immutable/);
  const missing = await fetch(base + '/assets/not-built.js');
  assert.equal(missing.status, 404);
  assert.doesNotMatch(missing.headers.get('content-type') || '', /html/);
  fs.rmSync(distDir, { recursive: true, force: true });
});

test('rewrites legacy API paths and preserves fleet paths and multiple Set-Cookie headers', async () => {
  const distDir = createDist();
  const seen = [];
  const upstream = http.createServer((request, response) => {
    seen.push({
      url: request.url,
      token: request.headers['x-bms-proxy-token'],
      clientIp: request.headers['x-bms-client-ip'],
      forwardedFor: request.headers['x-forwarded-for'],
      cookie: request.headers.cookie,
    });
    request.resume();
    response.writeHead(200, {
      'Content-Type': 'application/json',
      'Set-Cookie': [
        '__Host-bms_session=one; Path=/; HttpOnly; Secure',
        '__Host-bms_csrf=two; Path=/; Secure',
      ],
    });
    response.end('{"ok":true}');
  });
  const upstreamBase = await listen(upstream);
  const base = await listen(
    createDashboardServer({
      distDir,
      apiOrigin: upstreamBase,
      proxySecret: TEST_PROXY_SECRET,
    }),
  );

  const legacy = await fetch(base + '/api/auth/login?from=test', {
    method: 'POST',
    headers: {
      'Content-Type': 'application/json',
      Cookie: 'existing=session',
      'CF-Connecting-IP': '203.0.113.9',
      'X-BMS-Proxy-Token': 'untrusted-client-value',
      'X-BMS-Client-IP': '192.0.2.123',
      'X-Forwarded-For': '198.51.100.99',
    },
    body: '{"username":"test"}',
  });
  assert.equal(legacy.status, 200);
  assert.equal(legacy.headers.getSetCookie().length, 2);
  assert.deepEqual(seen[0], {
    url: '/auth/login?from=test',
    token: TEST_PROXY_SECRET,
    clientIp: '203.0.113.9',
    forwardedFor: undefined,
    cookie: 'existing=session',
  });

  const fleet = await fetch(base + '/api/fleet/batteries');
  assert.equal(fleet.status, 200);
  assert.equal(seen[1].url, '/api/fleet/batteries');
  assert.equal(seen[1].token, TEST_PROXY_SECRET);
  assert.equal(seen[1].clientIp, undefined);
  fs.rmSync(distDir, { recursive: true, force: true });
});

test('rejects unsafe production proxy configuration', () => {
  const distDir = createDist();
  assert.throws(
    () =>
      createDashboardServer({
        distDir,
        apiOrigin: 'http://api.example.test',
        production: true,
        proxySecret: TEST_PROXY_SECRET,
      }),
    /HTTPS origin/,
  );
  assert.throws(
    () =>
      createDashboardServer({ distDir, apiOrigin: 'https://api.example.test', production: true }),
    /BMS_PROXY_SHARED_SECRET/,
  );
  fs.rmSync(distDir, { recursive: true, force: true });
});


test('forwards PUT and PATCH requests to the API upstream', async () => {
  const distDir = createDist();
  const methods = [];
  const upstream = http.createServer((request, response) => {
    methods.push(request.method);
    request.resume();
    response.writeHead(204);
    response.end();
  });
  const upstreamBase = await listen(upstream);
  const base = await listen(
    createDashboardServer({
      distDir,
      apiOrigin: upstreamBase,
      proxySecret: TEST_PROXY_SECRET,
    }),
  );

  for (const method of ['PUT', 'PATCH']) {
    const response = await fetch(base + '/api/fleet/batteries/test', { method });
    assert.equal(response.status, 204);
  }
  assert.deepEqual(methods, ['PUT', 'PATCH']);
  fs.rmSync(distDir, { recursive: true, force: true });
});

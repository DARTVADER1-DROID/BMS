import http from 'node:http';
import https from 'node:https';
import fs from 'node:fs';
import path from 'node:path';
import net from 'node:net';
import { fileURLToPath } from 'node:url';

const APP_DIR = path.dirname(fileURLToPath(import.meta.url));
const MAX_REQUEST_BYTES = 8192;
const UPSTREAM_TIMEOUT_MS = 15000;
const HOP_BY_HOP_HEADERS = new Set([
  'connection',
  'keep-alive',
  'proxy-authenticate',
  'proxy-authorization',
  'te',
  'trailer',
  'transfer-encoding',
  'upgrade',
]);
const MIME_TYPES = {
  '.css': 'text/css; charset=utf-8',
  '.html': 'text/html; charset=utf-8',
  '.ico': 'image/x-icon',
  '.jpg': 'image/jpeg',
  '.jpeg': 'image/jpeg',
  '.js': 'text/javascript; charset=utf-8',
  '.json': 'application/json; charset=utf-8',
  '.png': 'image/png',
  '.svg': 'image/svg+xml',
  '.txt': 'text/plain; charset=utf-8',
  '.wasm': 'application/wasm',
  '.webp': 'image/webp',
  '.woff': 'font/woff',
  '.woff2': 'font/woff2',
};

function securityHeaders() {
  return {
    'X-Content-Type-Options': 'nosniff',
    'X-Frame-Options': 'DENY',
    'Referrer-Policy': 'strict-origin-when-cross-origin',
    'Permissions-Policy': 'camera=(), microphone=(), geolocation=()',
    'Strict-Transport-Security': 'max-age=31536000',
  };
}

function sendText(response, status, message) {
  response.writeHead(status, {
    ...securityHeaders(),
    'Content-Type': 'text/plain; charset=utf-8',
    'Cache-Control': 'no-store',
    'Content-Length': Buffer.byteLength(message),
  });
  response.end(message);
}

function resolveApiOrigin(rawOrigin, production) {
  if (!rawOrigin) {
    if (production) throw new Error('BMS_API_ORIGIN is required in production.');
    return null;
  }
  let origin;
  try {
    origin = new URL(rawOrigin);
  } catch {
    throw new Error('BMS_API_ORIGIN must be an absolute URL.');
  }
  const localHttp =
    origin.protocol === 'http:' && ['127.0.0.1', 'localhost', '::1'].includes(origin.hostname);
  if (
    (origin.protocol !== 'https:' && !(localHttp && !production)) ||
    origin.username ||
    origin.password ||
    origin.pathname !== '/' ||
    origin.search ||
    origin.hash
  ) {
    throw new Error(
      'BMS_API_ORIGIN must be an HTTPS origin without credentials, path, query or fragment.',
    );
  }
  return origin;
}

function resolveStaticPath(root, pathname) {
  let decoded;
  try {
    decoded = decodeURIComponent(pathname);
  } catch {
    return { error: 400 };
  }
  if (decoded.includes('\0') || decoded.includes('\\')) return { error: 400 };
  if (decoded.split('/').some((segment) => segment === '.' || segment === '..')) {
    return { error: 400 };
  }
  const candidate = path.resolve(root, '.' + decoded);
  if (candidate !== root && !candidate.startsWith(root + path.sep)) return { error: 403 };
  return { candidate, decoded };
}

function proxyRequest(request, response, requestUrl, apiOrigin, proxySecret) {
  if (!apiOrigin) {
    sendText(response, 503, 'API proxy is not configured.');
    request.resume();
    return;
  }
  if (
    !['GET', 'HEAD', 'POST', 'PUT', 'PATCH', 'DELETE', 'OPTIONS'].includes(request.method || 'GET')
  ) {
    sendText(response, 405, 'Method not allowed.');
    request.resume();
    return;
  }
  const declaredLength = Number(request.headers['content-length'] || 0);
  if (Number.isFinite(declaredLength) && declaredLength > MAX_REQUEST_BYTES) {
    sendText(response, 413, 'Request body too large.');
    request.resume();
    return;
  }

  const isFleetRoute = requestUrl.pathname.startsWith('/api/fleet/');
  const apiPath = isFleetRoute ? requestUrl.pathname : requestUrl.pathname.slice(4) || '/';
  const headers = {};
  for (const name of [
    'accept',
    'authorization',
    'content-type',
    'cookie',
    'user-agent',
    'x-csrf-token',
  ]) {
    const value = request.headers[name];
    if (typeof value === 'string') headers[name] = value;
  }

  // Cloudflare overwrites CF-Connecting-IP at the dashboard edge. Copy only a
  // valid edge-supplied address into a private header authenticated to the API.
  // Never forward X-Forwarded-For or browser-supplied proxy credentials.
  const clientIp = request.headers['cf-connecting-ip'];
  if (typeof clientIp === 'string' && net.isIP(clientIp) !== 0) {
    headers['x-bms-client-ip'] = clientIp;
  }
  if (proxySecret) headers['x-bms-proxy-token'] = proxySecret;
  headers.host = apiOrigin.host;
  if (request.headers['content-length']) {
    headers['content-length'] = request.headers['content-length'];
  }

  const transport = apiOrigin.protocol === 'https:' ? https : http;
  const upstream = transport.request(
    {
      protocol: apiOrigin.protocol,
      hostname: apiOrigin.hostname,
      port: apiOrigin.port || undefined,
      method: request.method,
      path: apiPath + requestUrl.search,
      headers,
      timeout: UPSTREAM_TIMEOUT_MS,
    },
    (upstreamResponse) => {
      const responseHeaders = { ...securityHeaders() };
      for (const [name, value] of Object.entries(upstreamResponse.headers)) {
        if (value !== undefined && !HOP_BY_HOP_HEADERS.has(name.toLowerCase())) {
          responseHeaders[name] = value;
        }
      }
      response.writeHead(upstreamResponse.statusCode || 502, responseHeaders);
      upstreamResponse.pipe(response);
    },
  );

  let bodyBytes = 0;
  let tooLarge = false;
  upstream.setTimeout(UPSTREAM_TIMEOUT_MS, () =>
    upstream.destroy(new Error('API upstream timeout')),
  );
  upstream.on('error', () => {
    if (!response.headersSent && !tooLarge) {
      sendText(response, 502, 'API is temporarily unavailable.');
    } else if (!response.writableEnded) {
      response.destroy();
    }
  });
  request.on('data', (chunk) => {
    bodyBytes += chunk.length;
    if (bodyBytes > MAX_REQUEST_BYTES && !tooLarge) {
      tooLarge = true;
      request.unpipe(upstream);
      upstream.destroy();
      sendText(response, 413, 'Request body too large.');
      request.resume();
    }
  });
  response.on('close', () => {
    if (!response.writableEnded) upstream.destroy();
  });
  request.on('aborted', () => upstream.destroy());
  request.pipe(upstream);
}

export function createDashboardServer(options = {}) {
  const production = options.production ?? process.env.NODE_ENV === 'production';
  const distDir = path.resolve(options.distDir || path.join(APP_DIR, 'dist'));
  const apiOrigin = resolveApiOrigin(options.apiOrigin ?? process.env.BMS_API_ORIGIN, production);
  const proxySecret = options.proxySecret ?? process.env.BMS_PROXY_SHARED_SECRET ?? '';
  if (production && (!proxySecret || proxySecret.length < 32 || proxySecret.length > 128)) {
    throw new Error('BMS_PROXY_SHARED_SECRET must contain 32 to 128 characters in production.');
  }

  return http.createServer((request, response) => {
    let requestUrl;
    try {
      requestUrl = new URL(request.url || '/', 'http://dashboard.local');
    } catch {
      sendText(response, 400, 'Invalid request URL.');
      request.resume();
      return;
    }

    if (requestUrl.pathname === '/healthz') {
      const body = JSON.stringify({ status: 'ok', service: 'bms-dashboard' });
      response.writeHead(200, {
        ...securityHeaders(),
        'Content-Type': 'application/json; charset=utf-8',
        'Cache-Control': 'no-store',
        'Content-Length': Buffer.byteLength(body),
      });
      response.end(request.method === 'HEAD' ? undefined : body);
      return;
    }

    if (requestUrl.pathname === '/api' || requestUrl.pathname.startsWith('/api/')) {
      proxyRequest(request, response, requestUrl, apiOrigin, proxySecret);
      return;
    }
    if (request.method !== 'GET' && request.method !== 'HEAD') {
      sendText(response, 405, 'Method not allowed.');
      request.resume();
      return;
    }

    const resolved = resolveStaticPath(distDir, requestUrl.pathname);
    if (resolved.error) {
      sendText(response, resolved.error, 'Invalid path.');
      return;
    }

    let filePath = resolved.candidate;
    let stats;
    try {
      stats = fs.statSync(filePath);
      if (!stats.isFile()) stats = null;
    } catch {
      stats = null;
    }
    if (!stats) {
      if (path.extname(resolved.decoded) || resolved.decoded.startsWith('/assets/')) {
        sendText(response, 404, 'Not found.');
        return;
      }
      filePath = path.join(distDir, 'index.html');
      try {
        stats = fs.statSync(filePath);
        if (!stats.isFile()) throw new Error('index.html is not a file');
      } catch {
        sendText(response, 503, 'Dashboard build is unavailable.');
        return;
      }
    }

    const extension = path.extname(filePath).toLowerCase();
    response.writeHead(200, {
      ...securityHeaders(),
      'Content-Type': MIME_TYPES[extension] || 'application/octet-stream',
      'Content-Length': stats.size,
      'Cache-Control':
        path.basename(filePath) === 'index.html'
          ? 'no-store'
          : resolved.decoded.startsWith('/assets/')
            ? 'public, max-age=31536000, immutable'
            : 'public, max-age=300',
    });
    if (request.method === 'HEAD') response.end();
    else fs.createReadStream(filePath).pipe(response);
  });
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  const server = createDashboardServer();
  const port = Number.parseInt(process.env.PORT || '10000', 10);
  if (!Number.isInteger(port) || port < 1 || port > 65535) {
    throw new Error('PORT must be an integer between 1 and 65535.');
  }
  server.listen(port, '0.0.0.0', () => {
    process.stdout.write(`BMS dashboard listening on port ${port}\n`);
  });
  const shutdown = () => server.close(() => process.exit(0));
  process.on('SIGTERM', shutdown);
  process.on('SIGINT', shutdown);
}

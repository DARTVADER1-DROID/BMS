import { expect, test, type Page } from '@playwright/test';

const username = process.env.BMS_AUTH_USERNAME ?? 'ci_test';
const password = process.env.BMS_AUTH_PASSWORD ?? 'ci_test_password_123';
const deviceToken = process.env.BMS_DEVICE_TOKEN ?? 'ci_test_device_token';

async function signIn(page: Page): Promise<void> {
  await page.goto('/');
  await expect(page.getByRole('heading', { name: 'Welcome back' })).toBeVisible();
  await page.getByLabel('Username').fill(username);
  await page.getByLabel('Password').fill(password);
  await page.getByRole('button', { name: 'Sign in' }).click();
  await expect(page.getByRole('heading', { name: 'Fleet management' })).toBeVisible();
}

async function fillBatteryRegistration(
  page: Page,
  id: string,
  name: string,
): Promise<void> {
  await page.getByLabel('Battery ID').fill(id);
  await page.getByLabel('Display name').fill(name);
  await page.getByLabel('Rated capacity (Ah)').fill('10');
  await page.getByLabel('Discharge current polarity').selectOption('1');
}

test.beforeEach(async ({ request }) => {
  const response = await request.post('/api/update', {
    headers: { Authorization: `Bearer ${deviceToken}` },
    data: {
      voltage: 3.7,
      current: 0.1,
      temperature: 25,
      time: Math.floor(Date.now() / 1000),
      hardware_connection: true,
    },
  });
  expect(response.status(), 'test telemetry must be accepted by the real C backend').toBe(200);
});

test('protects dashboard routes and rejects invalid credentials', async ({ page }) => {
  await page.goto('/dashboard');
  await expect(page.getByRole('heading', { name: 'Welcome back' })).toBeVisible();
  await page.getByLabel('Username').fill(username);
  await page.getByLabel('Password').fill('definitely-the-wrong-password');
  await page.getByRole('button', { name: 'Sign in' }).click();
  await expect(page.getByRole('alert')).toContainText('invalid_credentials');
  await expect(page.getByRole('heading', { name: 'Welcome back' })).toBeVisible();
});

test('restores the authenticated session after reload and in a second tab', async ({ page }) => {
  await signIn(page);

  await page.goto('/fleet');
  await page.reload();
  await expect(page.getByRole('heading', { name: 'Fleet management' })).toBeVisible();

  const secondPage = await page.context().newPage();
  try {
    await secondPage.goto('/fleet');
    await expect(secondPage.getByRole('heading', { name: 'Fleet management' })).toBeVisible();
    await secondPage.reload();
    await expect(secondPage.getByRole('heading', { name: 'Fleet management' })).toBeVisible();
  } finally {
    await secondPage.close();
  }
});

test('authenticates and renders live telemetry for the Fleet-selected battery', async ({
  page,
  request,
}) => {
  await signIn(page);
  await page.getByRole('button', { name: /Register first battery/ }).click();
  await fillBatteryRegistration(page, 'e2e-single-pack', 'E2E Telemetry Pack');
  const registration = page.waitForResponse(
    (response) =>
      response.url().endsWith('/api/fleet/batteries') && response.request().method() === 'POST',
  );
  await page.getByRole('button', { name: 'Register battery', exact: true }).click();
  expect((await registration).status()).toBe(201);
  const token = await page.locator('.token-reveal code').textContent();
  expect(token).toMatch(/^[a-f0-9]{64}$/);
  await page.getByRole('button', { name: "I've saved it" }).click();
  await page.getByRole('button', { name: /E2E Telemetry Pack/ }).click();

  const telemetry = await request.post('/api/fleet/batteries/e2e-single-pack/telemetry', {
    headers: { Authorization: 'Bearer ' + token },
    data: { voltage: 3.7, current: 0.1, temperature: 25, sequence: 1 },
  });
  expect(telemetry.status()).toBe(200);

  await page.getByRole('link', { name: 'Single battery' }).click();
  await expect(page.getByText('API online')).toBeVisible();
  await expect(page.getByText('Battery online')).toBeVisible();
  await expect(page.getByText('3.700', { exact: true })).toBeVisible();
  await expect(page.getByText('0.100', { exact: true })).toBeVisible();
  await expect(page.getByText('25.00', { exact: true })).toBeVisible();

  await page.getByRole('link', { name: 'Fleet' }).click();
  page.once('dialog', (dialog) => dialog.accept());
  const removal = page.waitForResponse(
    (response) =>
      response.url().endsWith('/e2e-single-pack') && response.request().method() === 'DELETE',
  );
  await page.getByRole('button', { name: 'Unregister' }).click();
  expect((await removal).status()).toBe(200);
});

test('diagnostics and cycle views require the shared Fleet selection', async ({ page }) => {
  await signIn(page);
  await page.getByRole('link', { name: 'Diagnostics' }).click();
  await expect(page.getByRole('heading', { name: 'Diagnostics' })).toBeVisible();
  await expect(page.getByText('Select a battery from Fleet')).toBeVisible();

  await page.getByRole('link', { name: 'Cycle counter' }).click();
  await expect(page.getByRole('heading', { name: 'Equivalent full cycles' })).toBeVisible();
  await expect(page.getByText('Select a battery from Fleet')).toBeVisible();
});

test('keeps hardware control actions disabled until backend commissioning', async ({ page }) => {
  await signIn(page);
  await page.getByRole('link', { name: 'Single battery' }).click();
  await expect(page.getByText(/controls are disabled by the backend/i)).toBeVisible();
  await expect(page.getByRole('button', { name: 'Start charging' })).toBeDisabled();
  await expect(page.getByRole('button', { name: 'Start discharging' })).toBeDisabled();
  await expect(page.getByRole('button', { name: 'Stop', exact: true })).toBeDisabled();
});

test('logout revokes the old session cookie and returns to the login screen', async ({
  page,
  request,
}) => {
  await signIn(page);
  const cookies = await page.context().cookies();
  const sessionCookie = cookies.find((cookie) => cookie.name === '__Host-bms_session');
  const csrfCookie = cookies.find((cookie) => cookie.name === '__Host-bms_csrf');
  expect(sessionCookie?.value).toBeTruthy();
  expect(csrfCookie?.value).toBeTruthy();

  await page.getByRole('button', { name: 'Sign out' }).click();
  await expect(page.getByRole('heading', { name: 'Welcome back' })).toBeVisible();

  const replay = await request.get('/api/auth/me', {
    headers: {
      Cookie: `__Host-bms_session=${sessionCookie!.value}; __Host-bms_csrf=${csrfCookie!.value}`,
    },
  });
  expect(replay.status(), 'a copied session must be rejected after logout').toBe(401);
});

test('registers and removes a fleet battery without persisting its one-time token', async ({
  page,
}) => {
  await signIn(page);
  await expect(page.getByText('Your fleet is empty')).toBeVisible();
  await page.getByRole('button', { name: /Register first battery/ }).click();
  await fillBatteryRegistration(page, 'e2e-pack-01', 'E2E Test Pack');
  const registration = page.waitForResponse(
    (response) =>
      response.url().includes('/api/fleet/batteries') && response.request().method() === 'POST',
  );
  await page.getByRole('button', { name: 'Register battery', exact: true }).click();
  const response = await registration;
  expect(response.status()).toBe(201);
  await expect(page.getByText('Battery registered. Save this device token now.')).toBeVisible();
  await page.getByRole('link', { name: 'Single battery' }).click();
  await expect(page.getByRole('heading', { name: 'Fleet management' })).toBeVisible();
  await expect(page.getByRole('alert')).toContainText(
    'Finish registration and save the one-time device token',
  );
  const token = await page.locator('.token-reveal code').textContent();
  expect(token).toMatch(/^[a-f0-9]{64}$/);
  await page.getByRole('button', { name: "I've saved it" }).click();
  await expect(page.getByRole('button', { name: /E2E Test Pack/ })).toBeVisible();
  await page.getByRole('button', { name: /E2E Test Pack/ }).click();
  await expect(page.getByRole('button', { name: 'Start charging' })).toBeDisabled();
  page.once('dialog', (dialog) => dialog.accept());
  const removal = page.waitForResponse(
    (item) =>
      item.url().includes('/api/fleet/batteries/e2e-pack-01') &&
      item.request().method() === 'DELETE',
  );
  await page.getByRole('button', { name: 'Unregister' }).click();
  const removed = await removal;
  expect(removed.status()).toBe(200);
  await expect(page.getByText('Your fleet is empty')).toBeVisible();
});

test('keeps the fleet interface usable on a narrow mobile viewport', async ({ page }) => {
  await page.setViewportSize({ width: 375, height: 812 });
  await signIn(page);
  await expect(page.getByRole('heading', { name: 'Fleet management' })).toBeVisible();
  await page.getByRole('button', { name: /Register first battery/ }).click();
  await expect(page.getByLabel('Battery ID')).toBeVisible();
  const horizontalOverflow = await page.evaluate(
    () => document.documentElement.scrollWidth > window.innerWidth,
  );
  expect(horizontalOverflow, 'fleet layout must not overflow a 375px viewport').toBe(false);
});

test('sends commissioned controls and authenticated telemetry to the selected battery', async ({
  page,
  request,
}) => {
  await signIn(page);
  const initialSnapshot = page.waitForResponse(
    (response) =>
      response.url().endsWith('/api/fleet/batteries') && response.request().method() === 'GET',
  );
  await page.getByRole('button', { name: 'Refresh fleet' }).click();
  await initialSnapshot;

  const stalePack = page.getByRole('button', { name: /Control Test Pack/ });
  if (await stalePack.count()) {
    await stalePack.first().click();
    page.once('dialog', (dialog) => dialog.accept());
    const staleRemoval = page.waitForResponse(
      (response) =>
        response.url().endsWith('/e2e-control-pack') && response.request().method() === 'DELETE',
    );
    await page.getByRole('button', { name: 'Unregister' }).click();
    await staleRemoval;
  }

  const batteryId = 'e2e-control-' + Date.now().toString(36);
  await page
    .getByRole('button', { name: /Register battery/ })
    .first()
    .click();
  await fillBatteryRegistration(page, batteryId, 'Control Test Pack');
  await page.locator('.commission-check input').check();
  page.once('dialog', (dialog) => dialog.accept());
  const registration = page.waitForResponse(
    (response) =>
      response.url().endsWith('/api/fleet/batteries') && response.request().method() === 'POST',
  );
  await page.getByRole('button', { name: 'Register battery', exact: true }).click();
  expect((await registration).status()).toBe(201);
  const token = await page.locator('.token-reveal code').textContent();
  expect(token).toMatch(/^[a-f0-9]{64}$/);
  await page.getByRole('button', { name: "I've saved it" }).click();
  page.once('dialog', (dialog) => dialog.accept());
  await page.getByRole('button', { name: /Control Test Pack/ }).click();

  const telemetry = await request.post('/api/fleet/batteries/' + batteryId + '/telemetry', {
    headers: { Authorization: 'Bearer ' + token },
    data: { voltage: 3.7, current: 0.1, temperature: 25, sequence: 1 },
  });
  expect(telemetry.status()).toBe(200);
  await page.getByRole('button', { name: 'Refresh fleet' }).click();
  await expect(page.getByText('Safety OK')).toBeVisible();
  await expect(page.getByRole('button', { name: 'Start charging' })).toBeEnabled();

  page.once('dialog', (dialog) => dialog.accept());
  const charge = page.waitForResponse(
    (response) =>
      response.url().endsWith('/' + batteryId + '/charge') &&
      response.request().method() === 'POST',
  );
  await page.getByRole('button', { name: 'Start charging' }).click();
  expect((await charge).status()).toBe(200);
  await expect(page.locator('.fleet-meta > div:first-child dd')).toHaveText('charging');

  const stop = page.waitForResponse(
    (response) =>
      response.url().endsWith('/' + batteryId + '/stop') && response.request().method() === 'POST',
  );
  await page.getByRole('button', { name: 'Stop', exact: true }).click();
  expect((await stop).status()).toBe(200);
  await expect(page.locator('.fleet-meta > div:first-child dd')).toHaveText('idle');

  page.once('dialog', (dialog) => dialog.accept());
  const removal = page.waitForResponse(
    (response) =>
      response.url().endsWith('/' + batteryId) && response.request().method() === 'DELETE',
  );
  await page.getByRole('button', { name: 'Unregister' }).click();
  expect((await removal).status()).toBe(200);
});

<script setup lang="ts">
import { computed, onMounted, onUnmounted, ref } from 'vue';
import { onBeforeRouteLeave } from 'vue-router';
import { ApiError } from '../../services/api/client';
import { useFleetStore } from './fleet-store';
import {
  createDeviceToken,
  isValidFleetId,
  isValidFleetName,
  validateFleetConfiguration,
} from './fleet-types';
import type { FleetRegistration } from './fleet-types';

const fleet = useFleetStore();
const state = fleet.state;
const selected = fleet.selected;
const showForm = ref(false);
const generatedToken = ref('');
const tokenMessage = ref('Battery registered. Save this device token now.');
const tokenDescription = ref(
  'This secret is shown only once and is not stored in browser storage. Provision it securely to the matching device.',
);
const tokenAcknowledged = ref(false);
const copied = ref(false);
const formBusy = ref(false);
const formError = ref('');
const actionError = ref('');
const id = ref('');
const name = ref('');
const voltageMin = ref('2.5');
const voltageMax = ref('4.3');
const currentMin = ref('-5');
const currentMax = ref('5');
const temperatureMin = ref('0');
const temperatureMax = ref('60');
const socVoltageMin = ref('2.5');
const socVoltageMax = ref('4.2');
const ratedUsefulLife = ref('1000');
const ratedCapacityAh = ref('');
const dischargeCurrentSign = ref('');
const controlEnabled = ref(false);

const canCharge = computed(() =>
  Boolean(
    selected.value &&
    selected.value.control_enabled &&
    selected.value.safe &&
    selected.value.online &&
    selected.value.state === 'idle',
  ),
);
const canStop = computed(() =>
  Boolean(selected.value && selected.value.control_enabled && selected.value.state !== 'idle'),
);
const selectedBusy = computed(() => state.actionBusy !== '');

function guardPageUnload(event: BeforeUnloadEvent): void {
  if (formBusy.value || generatedToken.value) {
    event.preventDefault();
    event.returnValue = '';
  }
}
onMounted(() => {
  fleet.startPolling();
  window.addEventListener('beforeunload', guardPageUnload);
});
onUnmounted(() => {
  fleet.stopPolling();
  window.removeEventListener('beforeunload', guardPageUnload);
});
onBeforeRouteLeave(() => {
  if (formBusy.value || (generatedToken.value && !tokenAcknowledged.value)) {
    formError.value =
      'Finish registration and save the one-time device token before leaving this page.';
    return false;
  }
  return true;
});

function numberValue(value: string): number {
  return Number(value);
}
function validateForm(): string {
  if (!isValidFleetId(id.value.trim()))
    return 'ID must be 1–36 characters using letters, numbers, dot, dash or underscore.';
  if (!isValidFleetName(name.value.trim())) return 'Name must be 1–63 printable ASCII characters.';
  return validateFleetConfiguration({
    voltage_min: numberValue(voltageMin.value),
    voltage_max: numberValue(voltageMax.value),
    current_min: numberValue(currentMin.value),
    current_max: numberValue(currentMax.value),
    temperature_min: numberValue(temperatureMin.value),
    temperature_max: numberValue(temperatureMax.value),
    soc_voltage_min: numberValue(socVoltageMin.value),
    soc_voltage_max: numberValue(socVoltageMax.value),
    rated_useful_life: numberValue(ratedUsefulLife.value),
    rated_capacity_ah: numberValue(ratedCapacityAh.value),
    discharge_current_sign: numberValue(dischargeCurrentSign.value) as 1 | -1,
  });
}

async function submitRegistration(): Promise<void> {
  if (formBusy.value) return;
  formError.value = validateForm();
  if (formError.value) return;
  if (!globalThis.crypto?.getRandomValues) {
    formError.value = 'A secure browser context is required to generate device credentials.';
    return;
  }
  if (
    controlEnabled.value &&
    !window.confirm(
      'Confirm that contactors, wiring and independent hardware safety interlocks have been commissioned for this battery.',
    )
  )
    return;
  formBusy.value = true;
  generatedToken.value = '';
  tokenAcknowledged.value = false;
  copied.value = false;
  let token = '';
  try {
    token = createDeviceToken();
    const registration: FleetRegistration = {
      id: id.value.trim(),
      name: name.value.trim(),
      device_token: token,
      voltage_min: numberValue(voltageMin.value),
      voltage_max: numberValue(voltageMax.value),
      current_min: numberValue(currentMin.value),
      current_max: numberValue(currentMax.value),
      temperature_min: numberValue(temperatureMin.value),
      temperature_max: numberValue(temperatureMax.value),
      soc_voltage_min: numberValue(socVoltageMin.value),
      soc_voltage_max: numberValue(socVoltageMax.value),
      rated_useful_life: numberValue(ratedUsefulLife.value),
      rated_capacity_ah: numberValue(ratedCapacityAh.value),
      discharge_current_sign: numberValue(dischargeCurrentSign.value) as 1 | -1,
      control_enabled: controlEnabled.value,
    };
    await fleet.registerBattery(registration);
    generatedToken.value = token;
    tokenMessage.value = 'Battery registered. Save this device token now.';
    tokenDescription.value =
      'This secret is shown only once and is not stored in browser storage. Provision it securely to the matching device.';
    id.value = '';
    name.value = '';
    dischargeCurrentSign.value = '';
    controlEnabled.value = false;
    formError.value = '';
  } catch (error) {
    formError.value = error instanceof Error ? error.message : 'Battery registration failed.';
    if (token && !(error instanceof ApiError && error.status < 500)) {
      generatedToken.value = token;
      tokenMessage.value =
        'Registration outcome is uncertain. Preserve this token before continuing.';
      tokenDescription.value =
        'The connection failed before a definitive response. Refresh the fleet: if this battery appears, provision this token. If it does not, retry registration. The backend cannot reveal this token again.';
    }
  } finally {
    formBusy.value = false;
  }
}

async function copyToken(): Promise<void> {
  if (!generatedToken.value || !navigator.clipboard?.writeText) {
    formError.value = 'Clipboard access is unavailable. Select and copy the token manually.';
    return;
  }
  try {
    await navigator.clipboard.writeText(generatedToken.value);
    copied.value = true;
  } catch {
    formError.value = 'Clipboard access was denied. Select and copy the token manually.';
  }
}

function closeRegistration(): void {
  tokenAcknowledged.value = true;
  showForm.value = false;
  generatedToken.value = '';
  formError.value = '';
}
async function removeSelected(): Promise<void> {
  const battery = selected.value;
  if (
    !battery ||
    !window.confirm('Permanently unregister ' + battery.name + ' (' + battery.id + ')?')
  )
    return;
  actionError.value = '';
  try {
    await fleet.removeBattery(battery.id);
  } catch (error) {
    actionError.value = error instanceof Error ? error.message : 'Unable to remove battery.';
  }
}
function selectBattery(id: string): void {
  if (id === state.selectedId) return;
  const next = state.batteries.find((battery) => battery.id === id);
  if (!next) return;
  const current = selected.value;
  if (
    current &&
    !window.confirm(
      'Switch the active battery from ' +
        current.name +
        ' (' +
        current.id +
        ') to ' +
        next.name +
        ' (' +
        next.id +
        ')?',
    )
  ) {
    return;
  }
  fleet.selectBattery(id);
}
async function sendControl(action: 'charge' | 'discharge' | 'stop'): Promise<void> {
  if (!selected.value) return;
  if (
    action !== 'stop' &&
    !window.confirm('Send ' + action + ' command to ' + selected.value.name + '?')
  )
    return;
  actionError.value = '';
  try {
    await fleet.runControl(selected.value.id, action);
  } catch (error) {
    actionError.value = error instanceof Error ? error.message : 'The command was rejected.';
  }
}
function metric(value: number, digits = 2): string {
  return Number.isFinite(value) ? value.toFixed(digits) : '—';
}
function stateTone(battery: { online: boolean; safe: boolean }): string {
  if (!battery.online) return 'status-bad';
  return battery.safe ? 'status-ok' : 'status-warn';
}
</script>

<template>
  <section class="page-heading fleet-heading">
    <div>
      <p class="eyebrow">MULTI-PACK OPERATIONS</p>
      <h1>Fleet management</h1>
      <p class="muted">Monitor and operate registered battery packs independently.</p>
    </div>
    <div class="fleet-heading-actions">
      <span class="status-pill"><i></i>{{ state.batteries.length }} registered</span>
      <button
        class="button button-secondary"
        type="button"
        :disabled="state.refreshing"
        @click="fleet.refresh"
      >
        {{ state.refreshing ? 'Refreshing…' : 'Refresh fleet' }}
      </button>
      <button
        class="button button-primary"
        type="button"
        @click="
          showForm = !showForm;
          formError = '';
          generatedToken = '';
        "
        :disabled="Boolean(generatedToken)"
      >
        {{ showForm ? 'Close form' : '＋ Register battery' }}
      </button>
    </div>
  </section>

  <p v-if="state.error" class="notice notice-error" role="alert">{{ state.error }}</p>
  <p v-if="actionError" class="notice notice-error" role="alert">{{ actionError }}</p>
  <p class="notice notice-warn">
    Fleet registrations are held in backend memory and are cleared when the server restarts. Keep a
    secure provisioning record outside this dashboard.
  </p>

  <section v-if="showForm" class="panel fleet-register-panel">
    <div class="panel-heading">
      <div>
        <p class="eyebrow">DEVICE PROVISIONING</p>
        <h2>Register a battery</h2>
      </div>
      <button
        class="button button-quiet"
        type="button"
        @click="closeRegistration"
        :disabled="Boolean(generatedToken)"
      >
        Close
      </button>
    </div>
    <div v-if="generatedToken" class="token-reveal" role="status">
      <strong>{{ tokenMessage }}</strong>
      <p>{{ tokenDescription }}</p>
      <p v-if="formError" class="form-error" role="alert">{{ formError }}</p>
      <code>{{ generatedToken }}</code>
      <div class="token-actions">
        <button class="button button-secondary" type="button" @click="copyToken">
          {{ copied ? 'Copied' : 'Copy token' }}
        </button>
        <button class="button button-primary" type="button" @click="closeRegistration">
          I've saved it
        </button>
      </div>
    </div>
    <form v-else class="fleet-form" @submit.prevent="submitRegistration">
      <div class="fleet-form-grid">
        <label
          >Battery ID<input
            v-model.trim="id"
            maxlength="36"
            autocomplete="off"
            required
            placeholder="rack-a-pack-01"
        /></label>
        <label
          >Display name<input
            v-model.trim="name"
            maxlength="63"
            autocomplete="off"
            required
            placeholder="Rack A · Pack 01"
        /></label>
        <label
          >Voltage minimum (V)<input v-model="voltageMin" type="number" step="any" required
        /></label>
        <label
          >Voltage maximum (V)<input v-model="voltageMax" type="number" step="any" required
        /></label>
        <label
          >Current minimum (A)<input v-model="currentMin" type="number" step="any" required
        /></label>
        <label
          >Current maximum (A)<input v-model="currentMax" type="number" step="any" required
        /></label>
        <label
          >Temperature minimum (°C)<input
            v-model="temperatureMin"
            type="number"
            step="any"
            required
        /></label>
        <label
          >Temperature maximum (°C)<input
            v-model="temperatureMax"
            type="number"
            step="any"
            required
        /></label>
        <label
          >SOC voltage minimum (V)<input v-model="socVoltageMin" type="number" step="any" required
        /></label>
        <label
          >SOC voltage maximum (V)<input v-model="socVoltageMax" type="number" step="any" required
        /></label>
        <label
          >Rated capacity (Ah)<input
            v-model="ratedCapacityAh"
            type="number"
            min="0.001"
            max="1000000"
            step="any"
            required
        /></label>
        <label>
          Discharge current polarity
          <select v-model="dischargeCurrentSign" required>
            <option disabled value="">Select after sensor calibration</option>
            <option value="1">Positive current means discharge</option>
            <option value="-1">Negative current means discharge</option>
          </select>
        </label>
        <label
          >Rated useful life (cycles)<input
            v-model="ratedUsefulLife"
            type="number"
            min="0"
            max="9007199254740991"
            step="1"
            required
        /></label>
      </div>
      <label class="commission-check">
        <input v-model="controlEnabled" type="checkbox" />
        <span
          ><strong>Commission remote controls</strong
          ><small
            >Leave disabled until physical wiring, contactors and hardware interlocks have been
            verified.</small
          ></span
        >
      </label>
      <p class="muted small">
        A unique 256-bit device token is generated locally using the browser cryptographic random
        generator. The backend stores only its SHA-256 digest.
      </p>
      <p v-if="formError" class="form-error" role="alert">{{ formError }}</p>
      <button class="button button-primary" type="submit" :disabled="formBusy">
        {{ formBusy ? 'Registering…' : 'Register battery' }}
      </button>
    </form>
  </section>

  <section v-if="state.loading" class="panel fleet-empty" aria-live="polite">
    Loading fleet snapshot…
  </section>
  <section v-else-if="state.error && state.batteries.length === 0" class="panel fleet-empty">
    <p class="eyebrow">FLEET UNAVAILABLE</p>
    <h2>Unable to load fleet data</h2>
    <p class="muted">
      The fleet endpoint did not return a valid snapshot. Check the connection and retry.
    </p>
    <button class="button button-secondary" type="button" @click="fleet.refresh">Retry</button>
  </section>
  <section v-else-if="state.batteries.length === 0" class="panel fleet-empty">
    <p class="eyebrow">NO REGISTERED PACKS</p>
    <h2>Your fleet is empty</h2>
    <p class="muted">Register a battery to begin receiving its authenticated telemetry.</p>
    <button class="button button-primary" type="button" @click="showForm = true">
      Register first battery
    </button>
  </section>
  <section v-else class="fleet-layout">
    <div class="fleet-list panel">
      <div class="panel-heading">
        <div>
          <p class="eyebrow">REGISTERED DEVICES</p>
          <h2>Battery fleet</h2>
        </div>
        <span class="count-tag">{{ state.batteries.length }}</span>
      </div>
      <button
        v-for="battery in state.batteries"
        :key="battery.id"
        class="fleet-device"
        :class="{ 'fleet-device-active': state.selectedId === battery.id }"
        type="button"
        :aria-pressed="state.selectedId === battery.id"
        @click="selectBattery(battery.id)"
      >
        <span class="fleet-device-main"
          ><strong>{{ battery.name }}</strong
          ><small>{{ battery.id }}</small></span
        >
        <span class="fleet-device-status" :class="stateTone(battery)">{{
          battery.online ? (battery.safe ? 'Online · Safe' : 'Online · Unsafe') : 'Offline'
        }}</span>
        <span class="fleet-device-state">{{ battery.state }}</span>
      </button>
    </div>

    <article v-if="selected" class="panel fleet-detail">
      <div class="panel-heading fleet-detail-heading">
        <div>
          <p class="eyebrow">SELECTED BATTERY</p>
          <h2>{{ selected.name }}</h2>
          <p class="muted small">{{ selected.id }}</p>
        </div>
        <button
          class="button button-quiet"
          type="button"
          :disabled="state.actionBusy !== ''"
          @click="removeSelected"
        >
          Unregister
        </button>
      </div>
      <div class="fleet-status-row">
        <span class="status-pill" :class="selected.online ? 'status-ok' : 'status-bad'"
          ><i></i>{{ selected.online ? 'Online' : 'Offline' }}</span
        >
        <span class="status-pill" :class="selected.safe ? 'status-ok' : 'status-warn'"
          ><i></i>{{ selected.safe ? 'Safety OK' : 'Safety interlock' }}</span
        >
        <span class="status-pill" :class="selected.control_enabled ? 'status-ok' : 'status-warn'"
          ><i></i
          >{{ selected.control_enabled ? 'Controls commissioned' : 'Controls disabled' }}</span
        >
      </div>
      <div class="fleet-metrics">
        <div>
          <span>Voltage</span
          ><strong
            >{{ metric(selected.online ? selected.voltage : Number.NaN, 3) }}
            <small>V</small></strong
          >
        </div>
        <div>
          <span>Current</span
          ><strong
            >{{ metric(selected.online ? selected.current : Number.NaN, 3) }}
            <small>A</small></strong
          >
        </div>
        <div>
          <span>Temperature</span
          ><strong
            >{{ metric(selected.online ? selected.temperature : Number.NaN, 2) }}
            <small>°C</small></strong
          >
        </div>
        <div>
          <span>Equivalent full cycles</span
          ><strong>{{ metric(selected.equivalent_full_cycles, 3) }}</strong>
        </div>
        <div>
          <span>Partial discharged Ah</span
          ><strong>{{ metric(selected.accumulated_discharge_ah, 4) }} <small>Ah</small></strong>
        </div>
      </div>
      <dl class="details-list fleet-meta">
        <div>
          <dt>Operating state</dt>
          <dd>{{ selected.state }}</dd>
        </div>
        <div>
          <dt>Hardware heartbeat</dt>
          <dd>{{ selected.online ? 'Currently online' : 'No active heartbeat' }}</dd>
        </div>
        <div>
          <dt>Rated capacity</dt>
          <dd>{{ metric(selected.rated_capacity_ah, 3) }} Ah</dd>
        </div>
        <div>
          <dt>Discharge polarity</dt>
          <dd>
            {{ selected.discharge_current_sign === 1 ? 'Positive current' : 'Negative current' }}
          </dd>
        </div>
        <div>
          <dt>Remote control</dt>
          <dd>{{ selected.control_enabled ? 'Commissioned' : 'Not commissioned' }}</dd>
        </div>
      </dl>
      <div class="fleet-controls">
        <p class="eyebrow">BATTERY OPERATIONS</p>
        <div class="control-grid">
          <button
            class="button button-charge"
            type="button"
            :disabled="!canCharge || selectedBusy"
            @click="sendControl('charge')"
          >
            Start charging
          </button>
          <button
            class="button button-discharge"
            type="button"
            :disabled="!canCharge || selectedBusy"
            @click="sendControl('discharge')"
          >
            Start discharging
          </button>
          <button
            class="button button-stop"
            type="button"
            :disabled="!canStop || selectedBusy"
            @click="sendControl('stop')"
          >
            Stop
          </button>
        </div>
        <p v-if="!selected.control_enabled" class="muted small">
          Remote controls are disabled for this battery until it is commissioned.
        </p>
        <p v-else-if="!selected.online || !selected.safe" class="muted small">
          Charge and discharge are blocked until the battery is online and the backend reports a
          safe condition. Stop remains available.
        </p>
        <p v-else class="muted small">
          Commands are sent to this battery ID only and validated again by the backend BMS state
          machine.
        </p>
      </div>
    </article>
  </section>
  <p v-if="state.lastUpdated" class="fleet-updated muted small">
    Fleet snapshot refreshed {{ state.lastUpdated.toLocaleTimeString() }} · auto-refresh every 5
    seconds
  </p>
</template>

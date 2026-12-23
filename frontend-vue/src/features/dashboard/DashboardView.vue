<script setup lang="ts">
import { computed } from 'vue';
import MetricCard from '../../components/MetricCard.vue';
import TelemetryChart from '../../components/TelemetryChart.vue';
import { formatMetric } from './telemetry';
import { useDashboardStore } from './dashboard-store';
import { useFleetStore } from '../fleet/fleet-store';

const { state, runCommand } = useDashboardStore();
const fleet = useFleetStore();
const selectedId = computed(() => fleet.state.selectedId);
const contextReady = computed(
  () => selectedId.value !== '' && state.batteryId === selectedId.value,
);
const canStart = computed(
  () =>
    contextReady.value &&
    state.connected &&
    !state.stale &&
    state.controlEnabled &&
    state.hardwareConnected &&
    state.safe &&
    state.batteryState === 'idle',
);
const canStop = computed(
  () =>
    contextReady.value && state.connected && state.controlEnabled && state.batteryState !== 'idle',
);
const stateClass = computed(() => state.batteryState.toLowerCase().replace(/[^a-z0-9-]/g, ''));

async function command(name: 'charge' | 'discharge' | 'stop'): Promise<void> {
  try {
    await runCommand(name);
  } catch (error) {
    window.alert(error instanceof Error ? error.message : 'Command failed');
  }
}
</script>

<template>
  <section class="page-heading">
    <div>
      <p class="eyebrow">LIVE MONITORING</p>
      <h1>Single battery</h1>
      <p class="muted">
        {{
          contextReady
            ? state.batteryName + ' · ' + state.batteryId
            : 'Battery-specific monitoring from the Fleet selection.'
        }}
      </p>
    </div>
    <div v-if="contextReady" class="status-stack">
      <span class="status-pill" :class="state.connected ? 'status-ok' : 'status-bad'">
        <i></i>{{ state.connected ? 'API online' : 'API unavailable' }}
      </span>
      <span class="status-pill" :class="state.hardwareConnected ? 'status-ok' : 'status-warn'">
        <i></i>{{ state.hardwareConnected ? 'Battery online' : 'Battery offline' }}
      </span>
    </div>
  </section>

  <section v-if="!selectedId" class="panel fleet-empty">
    <p class="eyebrow">NO BATTERY SELECTED</p>
    <h2>Select a battery from Fleet</h2>
    <p class="muted">
      Battery measurements and controls are hidden until a Fleet battery is selected.
    </p>
    <RouterLink class="button button-primary" to="/fleet">Open Fleet</RouterLink>
  </section>
  <section v-else-if="!contextReady" class="panel fleet-empty" aria-live="polite">
    <p class="eyebrow">LOADING BATTERY CONTEXT</p>
    <h2>Loading {{ selectedId }}</h2>
    <p class="muted">
      Previous battery readings are hidden while the selected battery snapshot loads.
    </p>
  </section>

  <template v-else>
    <p v-if="state.error" class="notice notice-error" role="alert">{{ state.error }}</p>
    <p v-if="state.stale" class="notice notice-warn" role="status">
      OFFLINE / STALE — Showing the last known readings for this battery. Last snapshot retrieved by
      this dashboard: {{ state.lastUpdated?.toLocaleTimeString() ?? 'unknown' }}. Hardware controls
      are disabled except an eligible stop command.
    </p>
    <p v-if="!state.controlEnabled" class="notice notice-warn">
      Battery controls are disabled by the backend until this battery is commissioned.
    </p>

    <section class="metric-grid" aria-label="Selected battery metrics">
      <MetricCard
        label="Voltage"
        :value="formatMetric(state.telemetry?.voltage, 3)"
        unit="V"
        tone="green"
        hint="Selected battery"
      />
      <MetricCard
        label="Current"
        :value="formatMetric(state.telemetry?.current, 3)"
        unit="A"
        tone="amber"
        hint="Selected battery"
      />
      <MetricCard
        label="Temperature"
        :value="formatMetric(state.telemetry?.temperature, 2)"
        unit="°C"
        tone="pink"
        hint="Selected battery"
      />
      <MetricCard
        label="State of charge"
        :value="formatMetric(state.soc, 1)"
        unit="%"
        tone="blue"
        hint="Backend estimate"
      />
      <MetricCard
        label="State of health"
        :value="formatMetric(state.soh, 1)"
        unit="%"
        tone="green"
        hint="Existing backend estimate"
      />
      <MetricCard
        label="Remaining life"
        :value="formatMetric(state.rul, 0)"
        unit="cycles"
        tone="amber"
        hint="Existing backend estimate"
      />
    </section>

    <section class="section-heading">
      <div>
        <p class="eyebrow">SIGNAL HISTORY</p>
        <h2>Recent telemetry</h2>
      </div>
      <span class="muted small">Refreshes every 1 second</span>
    </section>
    <section class="chart-grid">
      <TelemetryChart title="Voltage" unit="V" :values="state.voltageHistory" stroke="#49e2a4" />
      <TelemetryChart title="Current" unit="A" :values="state.currentHistory" stroke="#f5bd55" />
      <TelemetryChart
        title="Temperature"
        unit="°C"
        :values="state.temperatureHistory"
        stroke="#f27b93"
      />
    </section>

    <section class="lower-grid">
      <article class="panel">
        <div class="panel-heading">
          <div>
            <p class="eyebrow">OPERATIONS</p>
            <h2>Battery controls</h2>
          </div>
          <span class="state-tag" :class="stateClass">{{ state.batteryState }}</span>
        </div>
        <div class="control-grid">
          <button class="button button-charge" :disabled="!canStart" @click="command('charge')">
            Start charging
          </button>
          <button
            class="button button-discharge"
            :disabled="!canStart"
            @click="command('discharge')"
          >
            Start discharging
          </button>
          <button class="button button-stop" :disabled="!canStop" @click="command('stop')">
            Stop
          </button>
        </div>
        <p class="muted small">
          Commands target {{ state.batteryId }} and are revalidated by the C backend.
        </p>
      </article>
      <article class="panel">
        <div class="panel-heading">
          <div>
            <p class="eyebrow">FAULT MONITOR</p>
            <h2>Active warnings</h2>
          </div>
          <span class="count-tag">{{ state.warnings.length }}</span>
        </div>
        <ul v-if="state.warnings.length" class="warning-list">
          <li v-for="warning in state.warnings" :key="warning">{{ warning }}</li>
        </ul>
        <p v-else class="empty-state">No active warnings reported for this battery.</p>
      </article>
    </section>
  </template>
</template>

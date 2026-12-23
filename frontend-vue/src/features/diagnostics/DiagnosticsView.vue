<script setup lang="ts">
import { computed } from 'vue';
import MetricCard from '../../components/MetricCard.vue';
import { formatMetric } from '../dashboard/telemetry';
import { useDashboardStore } from '../dashboard/dashboard-store';
import { useFleetStore } from '../fleet/fleet-store';

const { state, refresh } = useDashboardStore();
const fleet = useFleetStore();
const selectedId = computed(() => fleet.state.selectedId);
const contextReady = computed(
  () => selectedId.value !== '' && state.batteryId === selectedId.value,
);
</script>

<template>
  <section class="page-heading">
    <div>
      <p class="eyebrow">BATTERY ANALYTICS</p>
      <h1>Diagnostics</h1>
      <p class="muted">Battery-scoped health estimates, connectivity and diagnostic readiness.</p>
    </div>
    <button class="button button-secondary" :disabled="!contextReady" @click="refresh">
      Refresh now
    </button>
  </section>

  <section v-if="!selectedId" class="panel fleet-empty">
    <p class="eyebrow">NO BATTERY SELECTED</p>
    <h2>Select a battery from Fleet</h2>
    <p class="muted">Diagnostic information is isolated to the active Fleet selection.</p>
    <RouterLink class="button button-primary" to="/fleet">Open Fleet</RouterLink>
  </section>
  <section v-else-if="!contextReady" class="panel fleet-empty" aria-live="polite">
    Loading diagnostics for {{ selectedId }}…
  </section>

  <template v-else>
    <p v-if="state.error" class="notice notice-error" role="alert">{{ state.error }}</p>
    <p v-if="state.stale" class="notice notice-warn" role="status">
      The selected battery is offline or its latest snapshot is stale. No physical diagnostic can be
      safely started from stale telemetry.
    </p>
    <section class="metric-grid metric-grid-three">
      <MetricCard
        label="State of charge"
        :value="formatMetric(state.soc, 1)"
        unit="%"
        tone="blue"
      />
      <MetricCard
        label="State of health"
        :value="formatMetric(state.soh, 1)"
        unit="%"
        tone="green"
      />
      <MetricCard
        label="Remaining useful life"
        :value="formatMetric(state.rul, 0)"
        unit="cycles"
        tone="amber"
      />
    </section>

    <section class="lower-grid">
      <article class="panel">
        <p class="eyebrow">CONNECTION</p>
        <h2>{{ state.batteryName }} · {{ state.batteryId }}</h2>
        <dl class="details-list">
          <div>
            <dt>Backend API</dt>
            <dd :class="state.connected ? 'text-good' : 'text-bad'">
              {{ state.connected ? 'Online' : 'Offline' }}
            </dd>
          </div>
          <div>
            <dt>Hardware</dt>
            <dd :class="state.hardwareConnected ? 'text-good' : 'text-warn'">
              {{ state.hardwareConnected ? 'Connected' : 'Disconnected' }}
            </dd>
          </div>
          <div>
            <dt>Operating state</dt>
            <dd>{{ state.batteryState }}</dd>
          </div>
          <div>
            <dt>Control commissioning</dt>
            <dd>{{ state.controlEnabled ? 'Enabled' : 'Disabled' }}</dd>
          </div>
          <div>
            <dt>Safety state</dt>
            <dd>{{ state.safe ? 'Safe' : 'Unsafe / unknown' }}</dd>
          </div>
        </dl>
      </article>
      <article class="panel">
        <p class="eyebrow">DIAGNOSTIC EXECUTION</p>
        <h2>Manual battery test</h2>
        <p class="notice notice-warn">
          Not yet executable: the current C backend contains diagnostic calculation code, but no
          hardware load-driver interface or verified actuator-shutdown feedback is connected to the
          Fleet battery. Starting a software-only test would falsely imply a physical test.
        </p>
        <p class="muted small">
          The start action will remain unavailable until a hardware adapter, per-battery operation
          lock, safe abort verification and sample acquisition path are implemented and tested.
        </p>
      </article>
      <article class="panel">
        <p class="eyebrow">SAFETY</p>
        <h2>Warning log</h2>
        <ul v-if="state.warnings.length" class="warning-list">
          <li v-for="warning in state.warnings" :key="warning">{{ warning }}</li>
        </ul>
        <p v-else class="empty-state">No active warnings reported for this battery.</p>
      </article>
    </section>
  </template>
</template>

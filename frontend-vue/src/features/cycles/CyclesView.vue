<script setup lang="ts">
import { computed, ref } from 'vue';
import MetricCard from '../../components/MetricCard.vue';
import { api } from '../../services/api/client';
import { useDashboardStore } from '../dashboard/dashboard-store';
import { useFleetStore } from '../fleet/fleet-store';

const { state, refresh } = useDashboardStore();
const fleet = useFleetStore();
const selectedId = computed(() => fleet.state.selectedId);
const contextReady = computed(
  () => selectedId.value !== '' && state.batteryId === selectedId.value,
);
const resetBusy = ref(false);
const message = ref('');
const error = ref('');

function metric(value: number, digits = 3): string {
  return Number.isFinite(value) ? value.toFixed(digits) : '—';
}

async function resetCycles(): Promise<void> {
  if (!contextReady.value || resetBusy.value) return;
  if (
    !window.confirm(
      'Reset the cycle count for ' +
        state.batteryName +
        ' (' +
        state.batteryId +
        ')? The previous count and partial Ah will be written to the audit log.',
    )
  )
    return;

  resetBusy.value = true;
  message.value = '';
  error.value = '';
  try {
    await api.fleetResetCycles(state.batteryId);
    await refresh();
    message.value = 'Cycle count reset successfully. The previous value remains in the audit log.';
  } catch (reason) {
    error.value =
      reason instanceof Error && reason.message === 'admin_required'
        ? 'Only the account configured in BMS_ADMIN_USERNAME can reset cycle counts.'
        : reason instanceof Error
          ? reason.message
          : 'Cycle count reset failed.';
  } finally {
    resetBusy.value = false;
  }
}
</script>

<template>
  <section class="page-heading">
    <div>
      <p class="eyebrow">BATTERY LIFECYCLE</p>
      <h1>Equivalent full cycles</h1>
      <p class="muted">
        Automatically calculated from valid per-battery discharge-current samples.
      </p>
    </div>
  </section>

  <section v-if="!selectedId" class="panel fleet-empty">
    <p class="eyebrow">NO BATTERY SELECTED</p>
    <h2>Select a battery from Fleet</h2>
    <p class="muted">Cycle measurements are isolated to the active Fleet battery.</p>
    <RouterLink class="button button-primary" to="/fleet">Open Fleet</RouterLink>
  </section>
  <section v-else-if="!contextReady" class="panel fleet-empty" aria-live="polite">
    Loading cycle data for {{ selectedId }}…
  </section>

  <template v-else>
    <p v-if="state.stale" class="notice notice-warn" role="status">
      Battery telemetry is offline or stale. Cycle accumulation is paused until valid current
      samples resume. Previously accumulated capacity is preserved.
    </p>
    <p v-if="state.error" class="notice notice-error" role="alert">{{ state.error }}</p>
    <p v-if="message" class="notice notice-success" role="status">{{ message }}</p>
    <p v-if="error" class="notice notice-error" role="alert">{{ error }}</p>

    <section class="metric-grid metric-grid-three">
      <MetricCard
        label="Equivalent full cycles"
        :value="metric(state.equivalentFullCycles, 3)"
        unit="EFC"
        tone="blue"
      />
      <MetricCard
        label="Completed cycles"
        :value="state.cycleCount.toLocaleString()"
        unit="cycles"
        tone="green"
      />
      <MetricCard
        label="Partial discharged Ah"
        :value="metric(state.accumulatedDischargeAh, 4)"
        unit="Ah"
        tone="amber"
      />
    </section>

    <section class="lower-grid">
      <article class="panel">
        <p class="eyebrow">SELECTED BATTERY</p>
        <h2>{{ state.batteryName }}</h2>
        <dl class="details-list">
          <div>
            <dt>Battery ID</dt>
            <dd>{{ state.batteryId }}</dd>
          </div>
          <div>
            <dt>Rated capacity</dt>
            <dd>{{ metric(state.ratedCapacityAh, 3) }} Ah</dd>
          </div>
          <div>
            <dt>Fractional progress</dt>
            <dd>
              {{ metric(state.accumulatedDischargeAh, 4) }} /
              {{ metric(state.ratedCapacityAh, 3) }} Ah
            </dd>
          </div>
          <div>
            <dt>Hardware status</dt>
            <dd>{{ state.hardwareConnected ? 'Online' : 'Offline' }}</dd>
          </div>
        </dl>
        <button
          class="button button-secondary"
          type="button"
          :disabled="resetBusy"
          @click="resetCycles"
        >
          {{ resetBusy ? 'Resetting…' : 'Admin: reset cycle count' }}
        </button>
        <p class="muted small">
          Reset requires the account configured as BMS_ADMIN_USERNAME. The C backend verifies this
          independently and records the previous count and partial Ah in cycle-audit.jsonl.
        </p>
      </article>
      <article class="panel">
        <p class="eyebrow">CALCULATION</p>
        <h2>How EFC is measured</h2>
        <p class="muted">
          The backend applies the registered sensor polarity, then integrates valid discharge-current samples over elapsed time.
          Charging current is excluded. Each rated-capacity Ah of accumulated discharge advances the
          completed cycle count by one.
        </p>
        <p class="muted small">
          Missing, invalid, duplicate or excessively delayed samples are not interpolated. The
          incomplete Ah remainder is retained and persisted per battery.
        </p>
      </article>
    </section>
  </template>
</template>

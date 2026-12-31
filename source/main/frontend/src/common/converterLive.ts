import { ref } from 'vue';
import { api } from '@/utils/api';
import type { ConverterConfig, ConverterStatus } from '@/common/converter';

// Shared "live" state of the flexem2modbus converter for the sidebar and the pages.
// The converter API is the source of truth (GET /api/status, GET /api/config);
// App.vue polls it globally while authenticated so the sidebar is live on every page,
// and Monitor.vue / Converter.vue also publish what they receive.
const status = ref<ConverterStatus | null>(null);
const config = ref<ConverterConfig | null>(null);
let intervalId: ReturnType<typeof setInterval> | null = null;
let inFlight = false;

const CONVERTER_LIVE_POLL_MS = 5000;

const isConverterStatus = (value: unknown): value is ConverterStatus => {
  const candidate = value as Partial<ConverterStatus> | null | undefined;
  return !!candidate
    && typeof candidate === 'object'
    && (typeof candidate.plc_alive === 'boolean' || typeof candidate.status_word === 'number');
};

const isConverterConfig = (value: unknown): value is ConverterConfig => {
  const candidate = value as Partial<ConverterConfig> | null | undefined;
  return !!candidate
    && typeof candidate === 'object'
    && typeof candidate.flexem_baud === 'number'
    && typeof candidate.flexem_parity === 'number'
    && typeof candidate.flexem_stop === 'number';
};

export const useConverterLive = () => {
  const poll = async () => {
    if (inFlight) {
      return;
    }
    inFlight = true;
    try {
      const [nextStatus, nextConfig] = await Promise.all([
        api<ConverterStatus>('api/status'),
        api<ConverterConfig>('api/config'),
      ]);
      status.value = isConverterStatus(nextStatus) ? nextStatus : null;
      config.value = isConverterConfig(nextConfig) ? nextConfig : null;
    } catch {
      status.value = null;
    } finally {
      inFlight = false;
    }
  };

  const startPolling = async () => {
    if (intervalId) {
      return;
    }
    intervalId = setInterval(() => {
      if (document.visibilityState === 'visible') {
        void poll();
      }
    }, CONVERTER_LIVE_POLL_MS);
    await poll();
  };

  const stopPolling = () => {
    if (intervalId) {
      clearInterval(intervalId);
      intervalId = null;
    }
  };

  return { status, config, poll, startPolling, stopPolling };
};

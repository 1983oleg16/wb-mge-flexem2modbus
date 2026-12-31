import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { api } from '@/utils/api';
import { useConverterLive } from '@/common/converterLive';
import type { ConverterConfig, ConverterStatus } from '@/common/converter';

vi.mock('@/utils/api', () => ({ api: vi.fn() }));

const STATUS = {
  alarms: [],
  co2_pct: 0.08,
  env_temp: 21.2,
  chamber_temp: 37,
  setpoint_temp: 37,
  setpoint_co2: 5,
  status_word: 0x0001,
  last_error: 0,
  poll_fail: 0,
  sec_since: 0,
  uptime: 1,
  version: 260,
  door_open: false,
  stale: false,
  plc_alive: true,
} as ConverterStatus;

const CONFIG = {
  flexem_baud: 9600,
  flexem_parity: 0,
  flexem_stop: 1,
} as ConverterConfig;

const answerByUrl = () => {
  vi.mocked(api).mockImplementation(((url: string) => Promise.resolve(
    url === 'api/status' ? STATUS : CONFIG,
  )) as never);
};

describe('converterLive', () => {
  const live = useConverterLive();

  beforeEach(() => {
    vi.mocked(api).mockReset();
    live.status.value = null;
    live.config.value = null;
  });

  afterEach(() => {
    live.stopPolling();
    vi.useRealTimers();
    vi.unstubAllGlobals();
  });

  it('publishes the converter status and line settings from the API', async () => {
    answerByUrl();
    await live.poll();
    expect(live.status.value).toEqual(STATUS);
    expect(live.config.value).toEqual(CONFIG);
    expect(api).toHaveBeenCalledWith('api/status');
    expect(api).toHaveBeenCalledWith('api/config');
  });

  it('drops foreign shapes instead of rendering them', async () => {
    vi.mocked(api).mockResolvedValue({} as never);
    await live.poll();
    expect(live.status.value).toBeNull();
    expect(live.config.value).toBeNull();
  });

  it('a network error clears the PLC state', async () => {
    answerByUrl();
    await live.poll();
    vi.mocked(api).mockRejectedValue(new Error('timeout'));
    await live.poll();
    expect(live.status.value).toBeNull();
  });

  it('polls every 5 seconds while started and stops on stopPolling', async () => {
    vi.useFakeTimers();
    vi.stubGlobal('document', { visibilityState: 'visible' });
    answerByUrl();

    await live.startPolling();
    expect(vi.mocked(api)).toHaveBeenCalledTimes(2);

    await vi.advanceTimersByTimeAsync(5000);
    expect(vi.mocked(api)).toHaveBeenCalledTimes(4);

    live.stopPolling();
    await vi.advanceTimersByTimeAsync(15000);
    expect(vi.mocked(api)).toHaveBeenCalledTimes(4);
  });
});

/**
 * Integration tests for Monitor.vue (the converter monitor).
 *
 * MON-I-001 - a healthy /api/status is decoded: validity, three readings, setpoints, door, 16 alarm
 *             names in plc_monitor_v2.py order and the diagnostics line.
 * MON-I-002 - active alarms are highlighted and counted ("N из 16").
 * MON-I-003 - plc_alive=false, stale=true or status_word bit 7 make the data invalid and name the
 *             reason; the open door is shown as such.
 * MON-I-004 - one request per second, never overlapping, and a request still in flight at unmount
 *             does not touch the component and no further poll is scheduled.
 * MON-I-005 - a network error shows the offline marker and the next good poll clears it.
 * MON-I-006 - sec_since sentinels and the version sentinel render as a dash; the error code is
 *             explained.
 */

import { describe, it, expect, vi, beforeEach, afterEach } from 'vitest';
import { mount, flushPromises } from '@vue/test-utils';
import { ref, shallowRef } from 'vue';
import { createI18n } from 'vue-i18n';
import { createRouter, createMemoryHistory, matchedRouteKey } from 'vue-router';
import { messages } from '@/i18n/messages';
import { api } from '@/utils/api';
import type { ConverterStatus } from '@/common/converter';

const makeStatus = (overrides: Partial<ConverterStatus> = {}): ConverterStatus => ({
  alarms: new Array(16).fill(false),
  co2_pct: 5,
  env_temp: 24.5,
  chamber_temp: 36.24,
  setpoint_temp: 39.5,
  setpoint_co2: 5.5,
  status_word: 0x0001,
  last_error: 0,
  poll_fail: 2,
  sec_since: 3,
  uptime: 3661,
  version: 0x0104,
  door_open: false,
  stale: false,
  plc_alive: true,
  ...overrides,
});

const infoRef = ref({
  rs485_1: { is_busy: false, error_percentage: 0, server_connections_count: 0, port_mode: 'disabled', cache_enabled: false },
  rs485_2: { is_busy: false, error_percentage: 0, server_connections_count: 0, port_mode: 'disabled', cache_enabled: false },
});
const settingsRef = ref({
  hostname: 'wb-mge',
  rs485_1: { baudrate: 9600, parity: 'none', stopbits: '1', tx_disabled: false },
  rs485_2: { baudrate: 9600, parity: 'none', stopbits: '1', tx_disabled: false },
});

vi.mock('@/common/info', () => ({
  useInfo: () => ({ info: infoRef, fetchInfo: vi.fn().mockResolvedValue(undefined), startPolling: vi.fn(), stopPolling: vi.fn() }),
}));

vi.mock('@/common/settings', () => ({
  SettingsRefreshError: class SettingsRefreshError extends Error {},
  useSettings: () => ({
    data: settingsRef,
    initData: settingsRef,
    isChanged: () => false,
    isLoading: ref(false),
    partialRefresh: vi.fn(),
    updateSettings: vi.fn(),
    refresh: vi.fn(),
  }),
}));

vi.mock('@/utils/api', () => ({
  api: vi.fn(),
}));

vi.mock('@unhead/vue', () => ({
  injectHead: () => ({}),
  useHead: vi.fn(),
  createUnhead: vi.fn(() => ({})),
  headSymbol: Symbol('head'),
}));

const i18n = createI18n({ legacy: false, locale: 'ru', messages, missingWarn: false, fallbackWarn: false });

const makeRouter = () => createRouter({
  history: createMemoryHistory(),
  routes: [
    { path: '/', component: { template: '<div/>' } },
    { path: '/logout', component: { template: '<div/>' } },
  ],
});

const mountMonitor = async () => {
  const { default: Monitor } = await import('@/views/Monitor.vue');
  const router = makeRouter();
  await router.push('/');
  await router.isReady();
  const wrapper = mount(Monitor, {
    global: {
      plugins: [i18n, router],
      provide: { [matchedRouteKey as symbol]: shallowRef({ leaveGuards: new Set(), updateGuards: new Set() }) },
    },
  });
  await flushPromises();
  return wrapper;
};

const text = (wrapper: { find: (s: string) => { exists: () => boolean; text: () => string } }, selector: string) => {
  const node = wrapper.find(selector);
  return node.exists() ? node.text().replace(/\s+/g, ' ').trim() : '';
};

const ALARM_NAMES = [
  'Авария двери',
  'Перегрев нагревателя двери',
  'Пустой баллон CO₂',
  'Ресурс УФ-лампы',
  'Неисправность датчика CO₂',
  'Неисправность датчика температуры камеры',
  'Неисправность датчика перегрева',
  'Неисправность датчика температуры среды',
  'Обрыв нагревателя основной цепи',
  'Обрыв нагревателя двери',
  'Обрыв нижнего нагревателя',
  'Температура камеры выше верхнего предела',
  'Перегрев камеры',
  'Температура камеры ниже нижнего предела',
  'Низкий уровень CO₂',
  'Высокий уровень CO₂',
];

beforeEach(() => {
  vi.mocked(api).mockReset().mockResolvedValue(makeStatus());
});

afterEach(() => {
  vi.useRealTimers();
});

describe('Monitor.vue', () => {
  it('MON-I-001: decodes a healthy status into readings, setpoints, door, alarms and diagnostics', async () => {
    vi.mocked(api).mockResolvedValue(makeStatus({
      co2_pct: 5.25,
      chamber_temp: 36.24,
      env_temp: 24.5,
      setpoint_temp: 39.5,
      setpoint_co2: 5.5,
    }));
    const wrapper = await mountMonitor();

    expect(vi.mocked(api)).toHaveBeenCalledWith('api/status');
    expect(wrapper.find('[data-test="validity"]').classes()).toContain('monitor-validityOk');
    expect(text(wrapper, '[data-test="validity"]')).toContain('Данные достоверны');
    expect(wrapper.find('[data-test="offline"]').exists()).toBe(false);

    expect(text(wrapper, '[data-test="co2"]')).toBe('5.25');
    expect(text(wrapper, '[data-test="chamber-temp"]')).toBe('36.2');
    expect(text(wrapper, '[data-test="env-temp"]')).toBe('24.5');
    expect(text(wrapper, '[data-test="setpoint-temp"]')).toBe('39.5');
    expect(text(wrapper, '[data-test="setpoint-co2"]')).toBe('5.5');
    expect(text(wrapper, '[data-test="door"]')).toBe('Закрыта');

    const names = wrapper.findAll('[data-test="alarm"]').map((node) => node.text().replace(/\s+/g, ' ').trim());
    expect(names).toEqual(ALARM_NAMES);
    expect(text(wrapper, '[data-test="alarms-summary"]')).toBe('0 из 16');

    expect(text(wrapper, '[data-test="last-error"]')).toBe('0 — нет');
    expect(text(wrapper, '[data-test="uptime"]')).toBe('01:01:01');
    expect(text(wrapper, '[data-test="poll-fail"]')).toBe('2');
    expect(text(wrapper, '[data-test="status-word"]')).toBe('0x0001');
    expect(text(wrapper, '[data-test="status-bits"]')).toBe('PLC подключён');
    expect(text(wrapper, '[data-test="version"]')).toBe('1.4');
    expect(text(wrapper, '[data-test="sec-since"]')).toBe('3 с');

    wrapper.unmount();
  });

  it('MON-I-002: active alarms are highlighted and counted', async () => {
    const alarms = new Array(16).fill(false);
    alarms[0] = true;
    alarms[10] = true;
    alarms[15] = true;
    vi.mocked(api).mockResolvedValue(makeStatus({ alarms }));
    const wrapper = await mountMonitor();

    const active = wrapper.findAll('.monitor-alarmActive');
    expect(active).toHaveLength(3);
    expect(active.map((node) => node.text().replace(/\s+/g, ' ').trim())).toEqual([
      'Авария двери', 'Обрыв нижнего нагревателя', 'Высокий уровень CO₂',
    ]);
    expect(text(wrapper, '[data-test="alarms-summary"]')).toBe('3 из 16');

    wrapper.unmount();
  });

  it('MON-I-003: invalid data names the reason and the open door is shown', async () => {
    vi.mocked(api).mockResolvedValue(makeStatus({ plc_alive: false, door_open: true }));
    let wrapper = await mountMonitor();
    expect(wrapper.find('[data-test="validity"]').classes()).toContain('monitor-validityBad');
    expect(text(wrapper, '[data-test="validity"]')).toContain('Данные недостоверны');
    expect(text(wrapper, '[data-test="validity"]')).toContain('нет связи с ПЛК');
    expect(text(wrapper, '[data-test="door"]')).toBe('Открыта');
    expect(wrapper.find('.monitor-door-stateOpen').exists()).toBe(true);
    wrapper.unmount();

    vi.mocked(api).mockResolvedValue(makeStatus({ stale: true }));
    wrapper = await mountMonitor();
    expect(text(wrapper, '[data-test="validity"]')).toContain('данные устарели');
    wrapper.unmount();

    vi.mocked(api).mockResolvedValue(makeStatus({ status_word: 0x0080 }));
    wrapper = await mountMonitor();
    expect(text(wrapper, '[data-test="validity"]')).toContain('status_word: данные недостоверны');
    wrapper.unmount();
  });

  it('MON-I-004: polls every second, skips a tick while a request is in flight and stops on unmount', async () => {
    vi.useFakeTimers();
    let resolveFirst: (value: ConverterStatus) => void = () => {};
    const pending = new Promise<ConverterStatus>((resolve) => {
      resolveFirst = resolve;
    });
    vi.mocked(api).mockReturnValueOnce(pending as never).mockResolvedValue(makeStatus());

    const wrapper = await mountMonitor();
    expect(vi.mocked(api)).toHaveBeenCalledTimes(1);

    // Three ticks pass while the first request is still unanswered: no new request is sent.
    await vi.advanceTimersByTimeAsync(3000);
    expect(vi.mocked(api)).toHaveBeenCalledTimes(1);

    resolveFirst(makeStatus());
    await flushPromises();
    expect(vi.mocked(api)).toHaveBeenCalledTimes(1);

    await vi.advanceTimersByTimeAsync(1000);
    await flushPromises();
    expect(vi.mocked(api)).toHaveBeenCalledTimes(2);

    wrapper.unmount();
    await vi.advanceTimersByTimeAsync(5000);
    expect(vi.mocked(api)).toHaveBeenCalledTimes(2);
  });

  it('MON-I-005: a network error shows the offline marker and the next good poll clears it', async () => {
    vi.useFakeTimers();
    vi.mocked(api).mockRejectedValueOnce(new Error('timeout')).mockResolvedValue(makeStatus());
    const wrapper = await mountMonitor();

    expect(wrapper.find('[data-test="offline"]').exists()).toBe(true);
    expect(text(wrapper, '[data-test="offline"]')).toBe('Нет связи с устройством');
    expect(wrapper.find('[data-test="validity"]').classes()).toContain('monitor-validityBad');
    expect(text(wrapper, '[data-test="co2"]')).toBe('—');

    await vi.advanceTimersByTimeAsync(1000);
    await flushPromises();

    expect(wrapper.find('[data-test="offline"]').exists()).toBe(false);
    expect(text(wrapper, '[data-test="validity"]')).toContain('Данные достоверны');
    expect(text(wrapper, '[data-test="co2"]')).toBe('5.00');

    wrapper.unmount();
  });

  it('MON-I-006: sentinels render as a dash and an unknown error code is reported as such', async () => {
    vi.mocked(api).mockResolvedValue(makeStatus({
      sec_since: 0xffffffff,
      version: 0xffff,
      last_error: 4,
      status_word: 0x0009,
    }));
    let wrapper = await mountMonitor();

    expect(text(wrapper, '[data-test="sec-since"]')).toBe('—');
    expect(text(wrapper, '[data-test="version"]')).toBe('—');
    expect(text(wrapper, '[data-test="last-error"]')).toBe('4 — переполнение');
    expect(text(wrapper, '[data-test="status-bits"]')).toBe('PLC подключён, ошибка КС/кадра');
    wrapper.unmount();

    vi.mocked(api).mockResolvedValue(makeStatus({ sec_since: 0xffff, version: 0, last_error: 9 }));
    wrapper = await mountMonitor();
    expect(text(wrapper, '[data-test="sec-since"]')).toBe('—');
    expect(text(wrapper, '[data-test="version"]')).toBe('—');
    expect(text(wrapper, '[data-test="last-error"]')).toBe('9 — неизвестный код');
    wrapper.unmount();
  });

  it('MON-I-007: the sidebar shows the converter PLC state published by the live poll', async () => {
    const wrapper = await mountMonitor();
    const port = wrapper.find('.sb-port');
    expect(port.exists()).toBe(true);
    expect(port.text()).toContain('Конвертер');
    expect(port.text()).toContain('ПЛК подключён');
    wrapper.unmount();

    vi.mocked(api).mockResolvedValue(makeStatus({
      plc_alive: false,
      stale: true,
      status_word: 0x0086,
      last_error: 1,
    }));
    const offlineWrapper = await mountMonitor();
    const offlinePort = offlineWrapper.find('.sb-port');
    expect(offlinePort.text()).toContain('Нет связи с ПЛК');
    expect(offlinePort.text()).not.toContain('ПЛК подключён');
    offlineWrapper.unmount();
  });
});

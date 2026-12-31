/**
 * Integration tests for SerialPorts.vue: both RS-485 lines are edited on the
 * converter's /api/config (flexem_* for RS-485-1, rtu_* for RS-485-2), while the
 * terminator and failsafe bias switches stay in the stock /settings.
 *
 * SP-I-001 - both cards load their line parameters from GET /api/config; data bits are
 *            fixed at 8, the dead stock controls are gone and both Save buttons wait.
 * SP-I-002 - editing the RTU line enables only its own Save; POST /api/config carries
 *            just that line's three keys and the card shows the saved state.
 * SP-I-003 - toggling terminator/failsafe on RS-485-1 saves only the stock settings group.
 * SP-I-004 - a failed GET shows the retry state and the retry loads the lines.
 */

import { describe, it, expect, vi, beforeEach } from 'vitest';
import { mount, flushPromises } from '@vue/test-utils';
import { ref, shallowRef } from 'vue';
import { createI18n } from 'vue-i18n';
import { createRouter, createMemoryHistory, matchedRouteKey } from 'vue-router';
import { messages } from '@/i18n/messages';
import { api } from '@/utils/api';
import type { ConverterConfig } from '@/common/converter';

const makeConfig = (overrides: Partial<ConverterConfig> = {}): ConverterConfig => ({
  flexem_baud: 9600,
  flexem_parity: 0,
  flexem_stop: 1,
  flexem_poll_ms: 1000,
  flexem_timeout_ms: 300,
  flexem_retries: 3,
  flexem_grace_ms: 5000,
  modbus_slave_id: 1,
  modbus_tcp_port: 1502,
  modbus_tcp_clients: 4,
  modbus_addr_shift: 0,
  modbus_undefined_policy: 0,
  modbus_word_order: 0,
  modbus_reg_co2: 25,
  modbus_reg_temp_env: 35,
  modbus_reg_temp_chamber: 37,
  modbus_reg_setpoint_temp: 39,
  modbus_reg_setpoint_co2: 41,
  modbus_coil_base: 2301,
  modbus_diag_base: 100,
  alarm_polarity: 0,
  rtu_baud: 9600,
  rtu_parity: 0,
  rtu_stop: 1,
  ...overrides,
});

const makeRs = (overrides: Record<string, unknown> = {}) => ({
  term: false,
  fail_safe: false,
  tx_disabled: false,
  baudrate: 9600,
  stopbits: '1',
  parity: 'none',
  databits: '8',
  bridge: { mode: 'disabled', ip: '', port: 0, modbus: false },
  ...overrides,
});

const settingsRef = ref<any>(null);
const initialRef = ref<any>(null);
const resetSettings = () => {
  settingsRef.value = {
    hostname: 'wb-mge',
    io_bus: false,
    rs485_1: makeRs({ term: true }),
    rs485_2: makeRs(),
  };
  initialRef.value = JSON.parse(JSON.stringify(settingsRef.value));
};
resetSettings();

const updateSettings = vi.fn(async (json: Record<string, unknown>) => {
  for (const key of Object.keys(json)) {
    initialRef.value[key] = JSON.parse(JSON.stringify(settingsRef.value[key]));
  }
  return { success: true };
});

const liveStatus = ref<any>({ plc_alive: true, stale: false, status_word: 1 });
const liveConfig = ref<ConverterConfig | null>(null);
const infoRef = ref({});
const infoMock = { info: infoRef, fetchInfo: vi.fn().mockResolvedValue(undefined), startPolling: vi.fn(), stopPolling: vi.fn() };

vi.mock('@/common/info', () => ({ useInfo: () => infoMock }));

vi.mock('@/common/converterLive', () => ({
  useConverterLive: () => ({
    status: liveStatus,
    config: liveConfig,
    poll: vi.fn(),
    startPolling: vi.fn(),
    stopPolling: vi.fn(),
  }),
}));

vi.mock('@/common/settings', () => ({
  SettingsRefreshError: class SettingsRefreshError extends Error {},
  useSettings: () => ({
    data: settingsRef,
    initData: initialRef,
    isChanged: (fields: string[]) => fields.some((field) =>
      JSON.stringify(settingsRef.value?.[field]) !== JSON.stringify(initialRef.value?.[field])),
    isLoading: ref(false),
    partialRefresh: vi.fn(),
    updateSettings,
    refresh: vi.fn(),
  }),
}));

vi.mock('@/utils/api', () => ({
  ApiError: class ApiError extends Error {},
  api: vi.fn(),
}));

vi.mock('@unhead/vue', () => ({
  injectHead: () => ({}),
  useHead: vi.fn(),
  createUnhead: vi.fn(() => ({})),
  headSymbol: Symbol('head'),
}));

const i18n = createI18n({ legacy: false, locale: 'ru', messages, missingWarn: false, fallbackWarn: false });

const page = { template: '<div/>' };
const makeRouter = () => createRouter({
  history: createMemoryHistory(),
  routes: [
    { path: '/', name: 'monitor', component: page },
    { path: '/converter', name: 'converter', component: page },
    { path: '/settings', name: 'settings', component: page },
    { path: '/logout', component: page },
  ],
});

const mountPage = async () => {
  const { default: SerialPorts } = await import('@/views/SerialPorts.vue');
  const router = makeRouter();
  await router.push('/settings');
  await router.isReady();
  const wrapper = mount(SerialPorts, {
    global: {
      plugins: [i18n, router],
      provide: { [matchedRouteKey as symbol]: shallowRef({ leaveGuards: new Set(), updateGuards: new Set() }) },
    },
  });
  await flushPromises();
  return wrapper;
};

const valueOf = (wrapper: { find: (s: string) => { element: Element } }, selector: string) =>
  (wrapper.find(selector).element as HTMLSelectElement | HTMLInputElement).value;

const portCard = (wrapper: { find: (s: string) => any }, port: string) =>
  wrapper.find(`[data-test="port-${port}"]`);

beforeEach(() => {
  resetSettings();
  updateSettings.mockClear();
  liveStatus.value = { plc_alive: true, stale: false, status_word: 1 };
  liveConfig.value = null;
  vi.mocked(api).mockReset().mockResolvedValue(makeConfig() as never);
});

describe('SerialPorts.vue', () => {
  it('SP-I-001: loads both lines from /api/config, fixes data bits at 8 and drops dead stock controls', async () => {
    vi.mocked(api).mockResolvedValue(makeConfig({
      flexem_baud: 19200, flexem_parity: 1, flexem_stop: 2,
      rtu_baud: 57600, rtu_parity: 2, rtu_stop: 2,
    }) as never);
    const wrapper = await mountPage();

    expect(vi.mocked(api)).toHaveBeenCalledWith('api/config');
    expect(wrapper.text()).toContain('Последовательные порты');
    expect(wrapper.text()).toContain('Обе линии RS-485 настраиваются здесь');

    const p1 = portCard(wrapper, 'rs485_1');
    const p2 = portCard(wrapper, 'rs485_2');
    expect(valueOf(p1, '[data-test="line-baud"]')).toBe('19200');
    expect(valueOf(p1, '[data-test="line-parity"]')).toBe('1');
    expect(valueOf(p1, '[data-test="line-stop"]')).toBe('2');
    expect(valueOf(p2, '[data-test="line-baud"]')).toBe('57600');
    expect(valueOf(p2, '[data-test="line-parity"]')).toBe('2');
    expect(valueOf(p2, '[data-test="line-stop"]')).toBe('2');

    expect(p1.find('[data-test="line-databits"]').text()).toBe('8 · фиксировано');
    expect(p2.find('[data-test="line-databits"]').text()).toBe('8 · фиксировано');
    expect(p1.find('[data-test="line-databits"]').element.tagName).not.toBe('SELECT');

    // The stock port mode, baud rate and TX-disable controls are no longer rendered.
    expect(p1.find('[data-test="port-mode-locked"]').exists()).toBe(false);
    expect(wrapper.find('#rs485_1-tx_disabled').exists()).toBe(false);
    expect(wrapper.find('#rs485_2-tx_disabled').exists()).toBe(false);
    expect(wrapper.findAll('[data-test="line-baud"]')).toHaveLength(2);

    // Terminator/failsafe still read the stock settings.
    expect((p1.find('[data-test="line-term"] input').element as HTMLInputElement).checked).toBe(true);
    expect((p2.find('[data-test="line-term"] input').element as HTMLInputElement).checked).toBe(false);

    expect(p1.find('[data-test="line-save"]').attributes()).toHaveProperty('disabled');
    expect(p2.find('[data-test="line-save"]').attributes()).toHaveProperty('disabled');

    expect(wrapper.find('[data-test="modbus-summary"]').text()).toContain('Адрес слейва 1');
    expect(wrapper.find('[data-test="modbus-summary"]').text()).toContain('TCP-порт 1502');
    expect(wrapper.find('[data-test="plc-status"]').text()).toContain('ПЛК подключён');

    wrapper.unmount();
  });

  it('SP-I-002: editing the RTU line posts only that line’s three keys and disables its Save afterwards', async () => {
    vi.mocked(api).mockImplementation(async (url: string, options?: { method?: string; json?: ConverterConfig }) => {
      if (url === 'api/config' && options?.method === 'POST') {
        return { ...makeConfig(), ...options.json } as never;
      }
      return makeConfig() as never;
    });
    const wrapper = await mountPage();

    const p1 = portCard(wrapper, 'rs485_1');
    const p2 = portCard(wrapper, 'rs485_2');
    await p2.find('[data-test="line-baud"]').setValue('19200');
    await p2.find('[data-test="line-parity"]').setValue('1');
    await p2.find('[data-test="line-stop"]').setValue('2');

    expect(p1.find('[data-test="line-save"]').attributes()).toHaveProperty('disabled');
    expect(p2.find('[data-test="line-save"]').attributes()).not.toHaveProperty('disabled');

    await p2.find('[data-test="line-save"]').trigger('click');
    await flushPromises();

    const post = vi.mocked(api).mock.calls.find((call) => call[1] && (call[1] as { method?: string }).method === 'POST');
    expect(post).toBeDefined();
    expect(post![0]).toBe('api/config');
    expect((post![1] as { json: ConverterConfig }).json).toEqual({
      rtu_baud: 19200,
      rtu_parity: 1,
      rtu_stop: 2,
    });
    expect(updateSettings).not.toHaveBeenCalled();
    expect(p2.find('[data-test="line-save"]').attributes()).toHaveProperty('disabled');
    expect(wrapper.text()).toContain('Параметры линии сохранены и применены');
    expect(valueOf(p2, '[data-test="line-baud"]')).toBe('19200');

    wrapper.unmount();
  });

  it('SP-I-003: toggling the RS-485-1 terminator saves only the stock settings group', async () => {
    const wrapper = await mountPage();

    const p1 = portCard(wrapper, 'rs485_1');
    const term = p1.find('[data-test="line-term"] input');
    expect((term.element as HTMLInputElement).checked).toBe(true);
    await term.setValue(false);

    expect(p1.find('[data-test="line-save"]').attributes()).not.toHaveProperty('disabled');
    await p1.find('[data-test="line-save"]').trigger('click');
    await flushPromises();

    expect(vi.mocked(api).mock.calls.some((call) => call[1] && (call[1] as { method?: string }).method === 'POST')).toBe(false);
    expect(updateSettings).toHaveBeenCalledTimes(1);
    const payload = updateSettings.mock.calls[0][0] as { rs485_1: { term: boolean; fail_safe: boolean } };
    expect(payload.rs485_1.term).toBe(false);
    expect(payload.rs485_1.fail_safe).toBe(false);
    expect(Object.keys(payload)).toEqual(['rs485_1']);
    expect(p1.find('[data-test="line-save"]').attributes()).toHaveProperty('disabled');

    wrapper.unmount();
  });

  it('SP-I-004: a failed GET shows the retry state and the retry loads the lines', async () => {
    vi.mocked(api)
      .mockRejectedValueOnce(new Error('connection_error'))
      .mockResolvedValue(makeConfig({ rtu_baud: 38400 }) as never);
    const wrapper = await mountPage();

    expect(wrapper.find('[data-test="config-load-error"]').exists()).toBe(true);
    expect(wrapper.text()).toContain('Не удалось загрузить параметры линий конвертера');
    const p2 = portCard(wrapper, 'rs485_2');
    expect((p2.find('[data-test="line-baud"]').element as HTMLSelectElement).disabled).toBe(true);
    expect(p2.find('[data-test="line-save"]').attributes()).toHaveProperty('disabled');

    await wrapper.find('[data-test="config-retry"]').trigger('click');
    await flushPromises();

    expect(wrapper.find('[data-test="config-load-error"]').exists()).toBe(false);
    expect((p2.find('[data-test="line-baud"]').element as HTMLSelectElement).disabled).toBe(false);
    expect(valueOf(p2, '[data-test="line-baud"]')).toBe('38400');

    wrapper.unmount();
  });
});

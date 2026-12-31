/**
 * Integration tests for Converter.vue (GET/POST /api/config, POST /api/reset).
 *
 * CONV-I-001 - all 18 converter-form parameters load from GET /api/config with Russian labels, enum dropdowns and
 *              the min/max ranges of config.h; Save is disabled until something changes.
 * CONV-I-002 - editing a number and an enum enables Save; POST carries the whole config and the form
 *              follows the configuration the server answers with.
 * CONV-I-003 - a 400 invalid_config names the rejected field; a network failure shows a generic
 *              message; the form keeps the typed values for another try.
 * CONV-I-004 - reset asks for confirmation, posts /api/reset and reloads the defaults from GET.
 * CONV-I-005 - a failed GET shows the retry state and the retry loads the form.
 */

import { describe, it, expect, vi, beforeEach, afterEach } from 'vitest';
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

const { ApiErrorMock } = vi.hoisted(() => ({
  ApiErrorMock: class ApiError extends Error {
    readonly deviceError?: string;

    constructor(deviceError?: string) {
      super(deviceError ?? 'request_rejected');
      this.name = 'ApiError';
      this.deviceError = deviceError;
    }
  },
}));

vi.mock('@/utils/api', () => ({
  ApiError: ApiErrorMock,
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
    { path: '/converter', component: { template: '<div/>' } },
    { path: '/settings', name: 'settings', component: { template: '<div/>' } },
    { path: '/logout', component: { template: '<div/>' } },
  ],
});

const mountConverter = async () => {
  const { default: Converter } = await import('@/views/Converter.vue');
  const router = makeRouter();
  await router.push('/converter');
  await router.isReady();
  const wrapper = mount(Converter, {
    global: {
      plugins: [i18n, router],
      provide: { [matchedRouteKey as symbol]: shallowRef({ leaveGuards: new Set(), updateGuards: new Set() }) },
    },
  });
  await flushPromises();
  return wrapper;
};

const fieldText = (wrapper: { find: (s: string) => { exists: () => boolean; text: () => string } }, selector: string) => {
  const node = wrapper.find(selector);
  return node.exists() ? node.text().replace(/\s+/g, ' ').trim() : '';
};

const valueOf = (wrapper: { find: (s: string) => { element: Element } }, selector: string) =>
  (wrapper.find(selector).element as HTMLInputElement | HTMLSelectElement).value;

const saveButton = (wrapper: { find: (s: string) => { attributes: (n: string) => string | undefined; exists: () => boolean; trigger: (e: string) => Promise<void> } }) =>
  wrapper.find('[data-test="save"]');

beforeEach(() => {
  vi.mocked(api).mockReset().mockResolvedValue(makeConfig());
});

afterEach(() => {
  vi.unstubAllGlobals();
});

describe('Converter.vue', () => {
  it('CONV-I-001: loads all 18 parameters with labels, dropdowns and ranges; Save waits for a change', async () => {
    const wrapper = await mountConverter();

    expect(vi.mocked(api)).toHaveBeenCalledWith('api/config');
    expect(wrapper.text()).toContain('Настройки конвертера');
    expect(wrapper.text()).toContain('Связь с ПЛК Flexem');
    expect(wrapper.text()).toContain('Modbus-сервер');
    expect(wrapper.text()).toContain('Карта регистров');
    expect(wrapper.text()).toContain('Аварии');
    expect(wrapper.text()).toContain('Параметры линий RS-485-1 и RS-485-2');
    expect(wrapper.text()).toContain('Настроить линии');

    const fields = wrapper.findAll('[data-test^="cfg-"]');
    expect(fields).toHaveLength(18);
    expect(wrapper.find('[data-test="cfg-flexem_baud"]').exists()).toBe(false);
    expect(wrapper.find('[data-test="cfg-flexem_parity"]').exists()).toBe(false);
    expect(wrapper.find('[data-test="cfg-flexem_stop"]').exists()).toBe(false);
    expect(wrapper.find('[data-test="cfg-rtu_baud"]').exists()).toBe(false);
    expect(valueOf(wrapper, '[data-test="cfg-flexem_poll_ms"]')).toBe('1000');
    expect(valueOf(wrapper, '[data-test="cfg-alarm_polarity"]')).toBe('0');
    expect(valueOf(wrapper, '[data-test="cfg-modbus_tcp_port"]')).toBe('1502');
    expect(wrapper.text()).toContain('Период опроса, мс');
    expect(wrapper.text()).toContain('Первый адрес аварий (катушки)');

    expect(wrapper.find('[data-test="cfg-flexem_poll_ms"]').attributes('min')).toBe('200');
    expect(wrapper.find('[data-test="cfg-modbus_slave_id"]').attributes('max')).toBe('247');

    const policy = wrapper.find('[data-test="cfg-modbus_undefined_policy"]');
    expect(policy.findAll('option').map((option) => option.text().trim())).toEqual([
      'strict — 0x02 на незаданные адреса', 'zeros — нули для незаданных адресов',
    ]);
    const shift = wrapper.find('[data-test="cfg-modbus_addr_shift"]');
    expect(shift.findAll('option').map((option) => option.text().trim())).toEqual(['0 — без сдвига', '−1 — адрес на 1 меньше']);
    const order = wrapper.find('[data-test="cfg-modbus_word_order"]');
    expect(order.findAll('option').map((option) => option.text().trim())).toEqual([
      'ABCD (старшее слово первым)', 'CDAB (младшее слово первым)',
    ]);
    const polarity = wrapper.find('[data-test="cfg-alarm_polarity"]');
    expect(polarity.findAll('option').map((option) => option.text().trim())).toEqual([
      'normal (1 = авария)', 'inverted (0 = авария)',
    ]);

    expect(saveButton(wrapper).attributes()).toHaveProperty('disabled');

    wrapper.unmount();
  });

  it('CONV-I-002: saving posts the whole config (including line fields) and takes the answer as the new form state', async () => {
    vi.mocked(api).mockImplementation(async (url: string, options?: { method?: string; json?: ConverterConfig }) => {
      if (url === 'api/config' && options?.method === 'POST') {
        return { ...options.json, flexem_poll_ms: 2000 } as never;
      }
      return makeConfig() as never;
    });
    const wrapper = await mountConverter();

    await wrapper.find('[data-test="cfg-flexem_poll_ms"]').setValue('2000');
    await wrapper.find('[data-test="cfg-alarm_polarity"]').setValue('1');
    expect(saveButton(wrapper).attributes()).not.toHaveProperty('disabled');

    await saveButton(wrapper).trigger('click');
    await flushPromises();

    const post = vi.mocked(api).mock.calls.find((call) => call[1] && (call[1] as { method?: string }).method === 'POST');
    expect(post).toBeDefined();
    expect(post![0]).toBe('api/config');
    const payload = (post![1] as { json: ConverterConfig }).json;
    expect(Object.keys(payload)).toHaveLength(24);
    expect(payload).toMatchObject({
      flexem_baud: 9600,
      flexem_parity: 0,
      flexem_poll_ms: 2000,
      modbus_slave_id: 1,
      alarm_polarity: 1,
      rtu_baud: 9600,
      rtu_parity: 0,
      rtu_stop: 1,
    });

    expect(wrapper.find('[data-test="save-error"]').exists()).toBe(false);
    expect(valueOf(wrapper, '[data-test="cfg-flexem_poll_ms"]')).toBe('2000');
    expect(saveButton(wrapper).attributes()).toHaveProperty('disabled');
    expect(wrapper.text()).toContain('Настройки конвертера сохранены');

    wrapper.unmount();
  });

  it('CONV-I-003: a rejected field and a network failure are shown and the typed value stays', async () => {
    const wrapper = await mountConverter();

    vi.mocked(api).mockImplementation(async (url: string, options?: { method?: string }) => {
      if (url === 'api/config' && options?.method === 'POST') {
        throw { response: { status: 400, json: async () => ({ error: 'invalid_config', field_code: 3, field: 'flexem_poll_ms' }) } };
      }
      return makeConfig() as never;
    });

    await wrapper.find('[data-test="cfg-flexem_poll_ms"]').setValue('150');
    await saveButton(wrapper).trigger('click');
    await flushPromises();

    expect(fieldText(wrapper, '[data-test="save-error"]')).toBe('Сервер отклонил параметр: Период опроса, мс');
    expect(valueOf(wrapper, '[data-test="cfg-flexem_poll_ms"]')).toBe('150');
    expect(saveButton(wrapper).attributes()).not.toHaveProperty('disabled');

    vi.mocked(api).mockRejectedValue(new Error('connection_error'));
    await saveButton(wrapper).trigger('click');
    await flushPromises();

    expect(fieldText(wrapper, '[data-test="save-error"]')).toBe('Не удалось сохранить настройки конвертера: нет связи с устройством');
    expect(valueOf(wrapper, '[data-test="cfg-flexem_poll_ms"]')).toBe('150');

    wrapper.unmount();
  });

  it('CONV-I-004: reset asks for confirmation, posts /api/reset and reloads the defaults', async () => {
    const confirmMock = vi.fn(() => true);
    vi.stubGlobal('confirm', confirmMock);
    const getCount = vi.fn();
    vi.mocked(api).mockImplementation(async (url: string, options?: { method?: string }) => {
      if (url === 'api/reset' && options?.method === 'POST') {
        return { ok: true } as never;
      }
      getCount();
      if (getCount.mock.calls.length === 1) {
        return makeConfig({ modbus_slave_id: 5 }) as never;
      }
      return makeConfig() as never;
    });

    const wrapper = await mountConverter();
    expect(valueOf(wrapper, '[data-test="cfg-modbus_slave_id"]')).toBe('5');

    confirmMock.mockReturnValueOnce(false);
    await wrapper.find('[data-test="reset"]').trigger('click');
    await flushPromises();
    expect(vi.mocked(api).mock.calls.some((call) => call[0] === 'api/reset')).toBe(false);
    expect(getCount).toHaveBeenCalledTimes(1);

    await wrapper.find('[data-test="reset"]').trigger('click');
    await flushPromises();

    expect(confirmMock).toHaveBeenCalledTimes(2);
    expect(vi.mocked(api)).toHaveBeenCalledWith('api/reset', { method: 'POST' });
    expect(getCount).toHaveBeenCalledTimes(2);
    expect(valueOf(wrapper, '[data-test="cfg-modbus_slave_id"]')).toBe('1');
    expect(wrapper.text()).toContain('Настройки конвертера сброшены к значениям по умолчанию');

    wrapper.unmount();
  });

  it('CONV-I-005: a failed load shows the retry state and the retry loads the form', async () => {
    vi.mocked(api)
      .mockRejectedValueOnce(new Error('connection_error'))
      .mockResolvedValue(makeConfig() as never);
    const wrapper = await mountConverter();

    expect(wrapper.find('[data-test="load-error"]').exists()).toBe(true);
    expect(wrapper.text()).toContain('Не удалось загрузить настройки конвертера');
    expect(wrapper.findAll('[data-test^="cfg-"]')).toHaveLength(0);
    expect(saveButton(wrapper).attributes()).toHaveProperty('disabled');

    await wrapper.find('[data-test="retry"]').trigger('click');
    await flushPromises();

    expect(wrapper.find('[data-test="load-error"]').exists()).toBe(false);
    expect(wrapper.findAll('[data-test^="cfg-"]')).toHaveLength(18);
    expect(valueOf(wrapper, '[data-test="cfg-flexem_poll_ms"]')).toBe('1000');

    wrapper.unmount();
  });
});

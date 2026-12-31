/**
 * Integration tests for System.vue. The channel update was removed from the converter fork (the
 * stock channel would flash the factory firmware over ours), so the firmware card only offers
 * "Install from file" and the reboot button. The remaining tests cover the stock device name,
 * web interface credentials and maintenance cards.
 *
 * SYS-I-001 - no update channel selector, no "update to last version" button, no manifest fetch.
 * SYS-I-002 - the manual install still posts to /update and reports a 409 conflict.
 * SYS-I-013 - export/import and the factory reset row are still on the page.
 * SYS-I-015..023 - allowed names, hostname validation, password/current password rules, rename.
 */

import { describe, it, expect, vi, beforeEach, afterEach } from 'vitest';
import { mount, flushPromises } from '@vue/test-utils';
import { ref, shallowRef } from 'vue';
import { createI18n } from 'vue-i18n';
import { createRouter, createMemoryHistory, matchedRouteKey } from 'vue-router';
import { useFirmware } from '@/common/firmware';
import { messages } from '@/i18n/messages';
import { passwordSet } from '@/common/session';
import { api } from '@/utils/api';
import type { Info, Settings } from '@/common/types';

// Enough of /info and /settings for the page and the sidebar to render.
const makeInfo = (firmware: string, signature = 'mge_v3'): Partial<Info> => ({
  firmware,
  signature,
  serial_num: 1,
  heap_free: 1024,
  heap_min_free: 512,
  heap_total: 4096,
  psram_available: false,
  psram_size_kb: 0,
  system_voltage: 12,
  rs485_1: { is_busy: false, error_percentage: 0, server_connections_count: 0, port_mode: 'disabled', cache_enabled: false },
  rs485_2: { is_busy: false, error_percentage: 0, server_connections_count: 0, port_mode: 'disabled', cache_enabled: false },
});

const makeRs = () => ({
  baudrate: 9600 as const,
  parity: 'none' as const,
  stopbits: '1' as const,
  databits: '8' as const,
  term: false,
  fail_safe: false,
  tx_disabled: false,
  bridge: { mode: 'server' as const, ip: '', port: 502, modbus: true },
});

const makeSettings = (): Partial<Settings> => ({
  update_channel: 'stable',
  hostname: 'wb-mge',
  login: 'admin',
  web_port: 80,
  allowed_hosts: 'mge.lab.example',
  vout: true,
  rs485_1: makeRs(),
  rs485_2: makeRs(),
});

const infoRef = ref<Partial<Info>>(makeInfo('1.0.0'));
const settingsRef = ref<Partial<Settings>>(makeSettings());
const savedSettingsRef = ref<Partial<Settings>>(makeSettings());
const updateSettingsMock = vi.fn();
const isChangedMock = vi.fn<(fields: string[]) => boolean>(() => false);
const partialRefreshMock = vi.fn();
const showAlertMock = vi.fn();

vi.mock('@/common/info', () => ({
  useInfo: () => ({ info: infoRef, fetchInfo: vi.fn().mockResolvedValue(undefined), startPolling: vi.fn(), stopPolling: vi.fn() }),
}));

// Declared through vi.hoisted so the mock factory (which is hoisted above the imports) and the test
// bodies share one class: instanceof is what tells a refused save from a failed read-back.
const { SettingsRefreshErrorMock } = vi.hoisted(() => ({
  SettingsRefreshErrorMock: class SettingsRefreshError extends Error {},
}));

vi.mock('@/common/settings', () => ({
  SettingsRefreshError: SettingsRefreshErrorMock,
  useSettings: () => ({
    data: settingsRef,
    initData: savedSettingsRef,
    isChanged: (fields: string[]) => isChangedMock(fields),
    isLoading: ref(false),
    partialRefresh: partialRefreshMock,
    updateSettings: updateSettingsMock,
    refresh: vi.fn(),
  }),
}));

vi.mock('@/common/alert', () => ({
  useAlerts: () => ({ alerts: [], showAlert: showAlertMock }),
}));

vi.mock('@/utils/api', () => ({
  api: vi.fn().mockResolvedValue({}),
}));

// @/i18n reads localStorage at module scope, which happy-dom does not provide here.
vi.mock('@/i18n', () => ({
  changeLang: vi.fn(),
  languages: { en: 'English', ru: 'Русский', kk: 'Қазақша', it: 'Italiano', de: 'Deutsch' },
}));

vi.mock('@unhead/vue', () => ({
  injectHead: () => ({}),
  useHead: vi.fn(),
  createUnhead: vi.fn(() => ({})),
  headSymbol: Symbol('head'),
}));

const i18n = createI18n({ legacy: false, locale: 'en', messages, missingWarn: false, fallbackWarn: false });

const makeRouter = () => createRouter({
  history: createMemoryHistory(),
  routes: [
    { path: '/', component: { template: '<div/>' } },
    { path: '/logout', component: { template: '<div/>' } },
    { path: '/system', component: { template: '<div/>' } },
  ],
});

const mountSystem = async () => {
  const { default: System } = await import('@/views/System.vue');
  const router = makeRouter();
  await router.push('/system');
  await router.isReady();
  const wrapper = mount(System, {
    global: {
      plugins: [i18n, router],
      provide: { [matchedRouteKey as symbol]: shallowRef({ leaveGuards: new Set(), updateGuards: new Set() }) },
    },
  });
  await flushPromises();
  return wrapper;
};

beforeEach(() => {
  infoRef.value = makeInfo('1.0.0');
  settingsRef.value = makeSettings();
  savedSettingsRef.value = makeSettings();
  updateSettingsMock.mockReset().mockResolvedValue(undefined);
  isChangedMock.mockReset().mockImplementation(() => false);
  partialRefreshMock.mockReset().mockResolvedValue(undefined);
  showAlertMock.mockReset();
  vi.mocked(api).mockReset().mockResolvedValue({});
  useFirmware().isUpdating.value = false;
  passwordSet.value = true;
});

afterEach(() => {
  vi.unstubAllGlobals();
});

describe('System.vue - firmware card', () => {
  it('SYS-I-001: offers no channel selector, no channel update button and no manifest download', async () => {
    const fetchSpy = vi.fn();
    vi.stubGlobal('fetch', fetchSpy);
    const wrapper = await mountSystem();

    expect(wrapper.find('#update_channel').exists()).toBe(false);
    expect(wrapper.text()).not.toContain('Update to last version on channel');
    expect(wrapper.text()).not.toContain('Update channel');
    expect(fetchSpy).not.toHaveBeenCalled();
    // The local-file OTA stays, and so does the current version row.
    expect(wrapper.text()).toContain('Install from file');
    expect(wrapper.text()).toContain('1.0.0');

    wrapper.unmount();
  });

  it('SYS-I-002: the manual install posts to /update and reports a 409 as a conflict', async () => {
    const wrapper = await mountSystem();

    vi.mocked(api).mockImplementation(async (path: string) => {
      if (path === 'update') {
        throw Object.assign(new Error('http_error'), { response: { status: 409 } });
      }
      return {} as never;
    });

    const fileInput = wrapper.find('input[type="file"]');
    Object.defineProperty(fileInput.element, 'files', {
      value: [new File([new Uint8Array([0xe9])], 'firmware.bin')],
      configurable: true,
    });
    await fileInput.trigger('change');
    const uploadButton = wrapper.findAll('.fileUpload-wrapper button').at(-1);
    await uploadButton!.trigger('click');
    await flushPromises();

    expect(vi.mocked(api)).toHaveBeenCalledWith('update', expect.objectContaining({ method: 'POST' }));
    expect(showAlertMock).toHaveBeenCalledWith(
      'An update is already running, the device will reboot shortly',
      expect.objectContaining({ type: 'error' }),
    );
    expect(showAlertMock).not.toHaveBeenCalledWith('Firmware update error', expect.anything());

    wrapper.unmount();
  });

  it('SYS-I-013: export, import and factory reset stay on the page', async () => {
    const wrapper = await mountSystem();

    expect(wrapper.text()).toContain('Download settings');
    expect(wrapper.text()).toContain('Upload settings');
    expect(wrapper.text()).toContain('Factory reset');
    expect(wrapper.text()).toContain('Reboot device');

    wrapper.unmount();
  });
});

describe('System.vue - allowed names', () => {
  it('SYS-I-015: the device name card shows the allowed names with a pattern the firmware accepts', async () => {
    const wrapper = await mountSystem();

    const input = wrapper.find('#allowed_hosts');
    expect(input.exists()).toBe(true);
    expect((input.element as HTMLInputElement).value).toBe('mge.lab.example');
    expect(input.attributes('maxlength')).toBe('63');
    const pattern = new RegExp(`^(?:${input.attributes('pattern')})$`, 'v');
    for (const value of ['', 'mge', 'mge.lab.example', 'a.example, b-1.example', ' a.example,b.example ']) {
      expect(pattern.test(value), value).toBe(true);
    }
    for (const value of ['bad name!', 'mge..example', '-mge.example', 'mge-.example', 'mge.example.',
      'mge_1.example', 'http://mge.example', 'mge.example:8080', '[::1]']) {
      expect(pattern.test(value), value).toBe(false);
    }
    expect(wrapper.text()).toContain('Allowed names');

    wrapper.unmount();
  });

  it('SYS-I-019: the hostname field takes what the firmware accepts and explains the rest', async () => {
    const wrapper = await mountSystem();

    const input = wrapper.find('#hostname');
    expect(input.attributes('maxlength')).toBe('31');
    expect(input.attributes('required')).toBeDefined();
    const pattern = new RegExp(`^(?:${input.attributes('pattern')})$`, 'v');
    for (const value of ['mge', 'WB-MGE-1', 'a'.repeat(31)]) {
      expect(pattern.test(value), value).toBe(true);
    }
    for (const value of ['mge.lab', 'mge_1', 'mge 1', 'мге']) {
      expect(pattern.test(value), value).toBe(false);
    }

    const element = input.element as HTMLInputElement;
    element.value = 'mge.lab';
    await input.trigger('input');
    expect(element.validationMessage).toBe('Use only Latin letters, numbers and hyphens');

    wrapper.unmount();
  });

  it('SYS-I-017: a new password needs the current one, and both are sent', async () => {
    const wrapper = await mountSystem();

    const password = wrapper.find('#new-password').element as HTMLInputElement;
    expect(password.value).toBe('');
    expect(password.required).toBe(false);
    expect(wrapper.find('#current-password').exists()).toBe(false);
    expect(wrapper.find('.sidebar-logout').exists()).toBe(true);

    await wrapper.find('#new-password').setValue('operator12');
    expect(wrapper.find('#current-password').exists()).toBe(true);
    expect((wrapper.find('#current-password').element as HTMLInputElement).required).toBe(true);

    await wrapper.find('#current-password').setValue('old-password');
    await wrapper.find('#new-password').element.closest('form')!.dispatchEvent(new Event('submit'));
    await flushPromises();

    expect(updateSettingsMock).toHaveBeenCalledWith({
      login: 'admin',
      web_port: 80,
      pass: 'operator12',
      current_pass: 'old-password',
    });

    wrapper.unmount();
  });

  it('SYS-I-018: saving only the port sends no password', async () => {
    settingsRef.value = { ...makeSettings(), web_port: 8080 };
    isChangedMock.mockImplementation((fields: string[]) => fields.includes('web_port'));
    const wrapper = await mountSystem();

    expect(wrapper.find('#current-password').exists()).toBe(false);
    await wrapper.find('#new-password').element.closest('form')!.dispatchEvent(new Event('submit'));
    await flushPromises();

    expect(updateSettingsMock).toHaveBeenCalledWith({ login: 'admin', web_port: 8080 });

    wrapper.unmount();
  });

  it('SYS-I-020: without a password the first one needs no current password', async () => {
    passwordSet.value = false;
    const wrapper = await mountSystem();

    expect(wrapper.find('.sidebar-logout').exists()).toBe(false);

    await wrapper.find('#new-password').setValue('operator12');
    expect(wrapper.find('#current-password').exists()).toBe(false);

    await wrapper.find('#new-password').element.closest('form')!.dispatchEvent(new Event('submit'));
    await flushPromises();

    expect(updateSettingsMock).toHaveBeenCalledWith({ login: 'admin', web_port: 80, pass: 'operator12' });
    expect(passwordSet.value).toBe(true);

    wrapper.unmount();
  });

  it('SYS-I-021: a refused credentials change keeps the typed current password for another try', async () => {
    updateSettingsMock.mockRejectedValueOnce(new Error('Current password is wrong'));
    const wrapper = await mountSystem();

    await wrapper.find('#new-password').setValue('operator12');
    await wrapper.find('#current-password').setValue('mistyped-pass');
    await wrapper.find('#new-password').element.closest('form')!.dispatchEvent(new Event('submit'));
    await flushPromises();

    expect((wrapper.find('#current-password').element as HTMLInputElement).value).toBe('mistyped-pass');
    expect(passwordSet.value).toBe(true);

    wrapper.unmount();
  });

  it('SYS-I-022: a first password counts as set when the device took it, even unread back', async () => {
    passwordSet.value = false;
    updateSettingsMock
      .mockRejectedValueOnce(new Error('Password must differ from the login'))
      .mockRejectedValueOnce(new SettingsRefreshErrorMock('connection_error'));
    const wrapper = await mountSystem();
    const form = wrapper.find('#new-password').element.closest('form')!;

    await wrapper.find('#new-password').setValue('operator12');
    await form.dispatchEvent(new Event('submit'));
    await flushPromises();
    expect(passwordSet.value).toBe(false);

    await form.dispatchEvent(new Event('submit'));
    await flushPromises();
    expect(passwordSet.value).toBe(true);

    wrapper.unmount();
  });

  it('SYS-I-023: a page opened by the old name follows the rename, others stay', async () => {
    const assign = vi.fn();
    const stubLocation = (href: string) => {
      const url = new URL(href);
      vi.stubGlobal('location', { href, hostname: url.hostname, assign, reload: vi.fn() });
    };
    const wrapper = await mountSystem();
    const form = wrapper.find('#hostname').element.closest('form')!;
    await wrapper.find('#hostname').setValue('mge-hall');

    stubLocation('http://wb-mge.local/system');
    await form.dispatchEvent(new Event('submit'));
    await flushPromises();
    expect(assign).toHaveBeenCalledWith('http://mge-hall.local/system');

    assign.mockClear();
    stubLocation('http://wb-mge.local/system');
    updateSettingsMock.mockRejectedValueOnce(new SettingsRefreshErrorMock('connection_error'));
    await form.dispatchEvent(new Event('submit'));
    await flushPromises();
    expect(assign).toHaveBeenCalledWith('http://mge-hall.local/system');

    assign.mockClear();
    stubLocation('http://192.168.0.7/system');
    await form.dispatchEvent(new Event('submit'));
    await flushPromises();
    expect(assign).not.toHaveBeenCalled();

    stubLocation('http://wb-mge.local/system');
    updateSettingsMock.mockRejectedValueOnce(new Error('Invalid hostname'));
    await form.dispatchEvent(new Event('submit'));
    await flushPromises();
    expect(assign).not.toHaveBeenCalled();

    wrapper.unmount();
  });

  it('SYS-I-016: saving the device name card sends the allowed names along with the hostname', async () => {
    const wrapper = await mountSystem();

    await wrapper.find('#allowed_hosts').setValue('mge.lab.example, other.example');
    await wrapper.find('#hostname').element.closest('form')!.dispatchEvent(new Event('submit'));
    await flushPromises();

    expect(updateSettingsMock).toHaveBeenCalledWith({
      hostname: 'wb-mge',
      allowed_hosts: 'mge.lab.example, other.example',
    });

    wrapper.unmount();
  });
});

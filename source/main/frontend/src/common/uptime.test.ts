import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { ref } from 'vue';
import { api } from '@/utils/api';
import { isReconnecting, useUptime } from '@/common/uptime';

const mocks = vi.hoisted(() => ({
  push: vi.fn(),
  route: { value: { name: 'login' } },
}));

vi.mock('vue-router', () => ({
  useRouter: () => ({ push: mocks.push }),
  useRoute: () => mocks.route.value,
}));
vi.mock('@/common/firmware', () => ({
  useFirmware: () => ({ isUpdating: ref(false) }),
}));
vi.mock('@/utils/api', () => ({ api: vi.fn() }));

describe('useUptime', () => {
  const { startPolling, stopPolling } = useUptime();

  beforeEach(() => {
    vi.mocked(api).mockReset();
    mocks.push.mockReset();
    mocks.push.mockResolvedValue(undefined);
    mocks.route.value = { name: 'login' };
    isReconnecting.value = false;
  });

  afterEach(() => {
    stopPolling();
  });

  it('leaves the login page through the root path, not a removed route name', async () => {
    vi.mocked(api).mockResolvedValue({} as never);
    await startPolling();
    expect(mocks.push).toHaveBeenCalledWith({ path: '/' });
    expect(isReconnecting.value).toBe(false);
  });

  it('does not take a router failure for a lost connection', async () => {
    vi.mocked(api).mockResolvedValue({} as never);
    mocks.push.mockRejectedValue(new Error('No match for {"name":"dashboard"}'));
    await startPolling();
    expect(isReconnecting.value).toBe(false);
  });

  it('raises the banner on a failed poll and sends 401 to the login page quietly', async () => {
    vi.mocked(api).mockRejectedValue(new Error('timeout'));
    await startPolling();
    expect(isReconnecting.value).toBe(true);
    expect(mocks.push).not.toHaveBeenCalled();

    stopPolling();
    vi.mocked(api).mockRejectedValue(new Error('unauthorized'));
    await startPolling();
    expect(isReconnecting.value).toBe(false);
    expect(mocks.push).toHaveBeenCalledWith({ name: 'login' });
  });
});

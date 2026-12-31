import { ref } from 'vue';
import { useRouter, useRoute } from 'vue-router';
import { useFirmware } from '@/common/firmware';
import type { Uptime } from '@/common/types';
import { api } from '@/utils/api';

let intervalId: ReturnType<typeof setInterval> | null = null;
const uptime = ref<Uptime | null>(null);
// Exported as a ref, not only through useUptime(): the firmware update flow has to raise the
// reconnect overlay from an async continuation, where the composable's injection context is gone.
export const isReconnecting = ref(false);

export const useUptime = () => {
  const router = useRouter();
  const route = useRoute();
  const { isUpdating } = useFirmware();

  const checkUptime = async () => {
    try {
      uptime.value = await api<Uptime>('uptime', { priority: 'low' });
      isReconnecting.value = false;
    } catch (err: any) {
      if (err.message === 'unauthorized') {
        isReconnecting.value = false;
        // Navigation is outside the connection check: a router failure is not a link loss.
        try {
          await router.push({ name: 'login' });
        } catch {
          // The guard/router decides where the app can go; the link itself is fine.
        }
      } else {
        isReconnecting.value = true;
      }
      return;
    }

    // The device answered, so the link is alive. The landing page is the root path: the guard
    // sends an unauthenticated user to /login and keeps the password offer on /login when needed.
    if (route.name === 'login') {
      try {
        await router.push({ path: '/' });
      } catch {
        // Never turn a navigation problem (e.g. a guard's data load) into the reconnect overlay.
      }
    }
  };

  const startPolling = async () => {
    if (intervalId) return;

    await checkUptime();

    intervalId = setInterval(() => {
      if (document.visibilityState === 'visible' && !isUpdating.value) {
        checkUptime();
      }
    }, 10000);
  };

  const stopPolling = () => {
    if (intervalId) {
      clearInterval(intervalId);
      intervalId = null;
    }
  };

  return {
    uptime,
    isReconnecting,
    startPolling,
    stopPolling,
  };
};

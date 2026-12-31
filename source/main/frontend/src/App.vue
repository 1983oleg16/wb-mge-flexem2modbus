<template>
  <PageProgress />
  <RouterView v-slot="{ Component }">
    <template v-if="Component">
      <Suspense>
        <component :is="Component"></component>
      </Suspense>
    </template>
  </RouterView>
  <ReconnectModal v-if="isReconnecting" />
</template>

<script setup lang="ts">
import { watch } from 'vue';
import PageProgress from '@/components/PageProgress.vue';
import ReconnectModal from '@/components/ReconnectModal.vue';
import { useUptime } from '@/common/uptime';
import { useInfo } from '@/common/info';
import { hasSession } from '@/common/session';
import { useConverterLive } from '@/common/converterLive';

const { isReconnecting, startPolling: startUptimePolling, stopPolling: stopUptimePolling } = useUptime();
// Poll /uptime, /info and the converter state globally so the Sidebar stays live,
// but only while authenticated so the login screen does not churn out 401s.
const { startPolling: startInfoPolling, stopPolling: stopInfoPolling } = useInfo();
const { startPolling: startConverterPolling, stopPolling: stopConverterPolling } = useConverterLive();

watch(hasSession, (authed) => {
  if (authed) {
    startUptimePolling();
    startInfoPolling();
    void startConverterPolling();
  } else {
    stopUptimePolling();
    stopInfoPolling();
    stopConverterPolling();
    // Without a session the uptime poll is stopped, so nothing else would ever lower the banner.
    isReconnecting.value = false;
  }
}, { immediate: true });
</script>

import { createRouter, createWebHashHistory } from 'vue-router';
import { useInfo } from '@/common/info';
import { hasSession } from '@/common/session';
import { useSettings } from '@/common/settings';
import type { LogoutResponse } from '@/common/types';
import Converter from '@/views/Converter.vue';
import Login from '@/views/Login.vue';
import Monitor from '@/views/Monitor.vue';
import Network from '@/views/Network.vue';
import SerialPorts from '@/views/SerialPorts.vue';
import System from '@/views/System.vue';
import { api } from '@/utils/api';
import { checkSession } from './checkSession';

const loadPageData = async () => {
  const { fetchInfo } = useInfo();
  const { refresh } = useSettings();
  await Promise.all([
    fetchInfo(),
    refresh(),
  ]);
};

// The converter fork keeps only the monitor, the converter settings and the stock pages the
// converter still needs. The stock overview and Modbus tools stay in the repo but are not routed.
const router = createRouter({
  history: createWebHashHistory(),
  routes: [
    {
      path: '/',
      name: 'monitor',
      component: Monitor,
      meta: { requiresAuth: true, menuName: 'monitor', menuGroup: 'overview', menuIcon: 'gauge' },
      beforeEnter: [checkSession, loadPageData],
    },
    {
      path: '/converter',
      name: 'converter',
      component: Converter,
      meta: { requiresAuth: true, menuName: 'converter', menuGroup: 'configuration', menuIcon: 'settings' },
      beforeEnter: [checkSession, loadPageData],
    },
    {
      path: '/network',
      name: 'network',
      component: Network,
      meta: { requiresAuth: true, menuName: 'network', menuGroup: 'configuration', menuIcon: 'network' },
      beforeEnter: [checkSession, loadPageData],
    },
    {
      path: '/settings',
      name: 'settings',
      component: SerialPorts,
      meta: { requiresAuth: true, menuName: 'serial_ports', menuGroup: 'configuration', menuIcon: 'sliders' },
      beforeEnter: [checkSession, loadPageData],
    },
    {
      path: '/system',
      name: 'system',
      component: System,
      meta: { requiresAuth: true, menuName: 'system', menuGroup: 'configuration', menuIcon: 'cpu' },
      beforeEnter: [checkSession, loadPageData],
    },
    {
      path: '/login',
      name: 'login',
      component: Login,
      beforeEnter: [checkSession],
    },
    {
      path: '/logout',
      redirect: () => {
        api<LogoutResponse>('logout', { method: 'POST' });
        hasSession.value = false;
        return { path: '/login' };
      },
    },
  ],
});

export default router;

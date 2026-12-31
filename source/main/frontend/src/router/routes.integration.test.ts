/**
 * The converter fork routes: monitor as the landing page, converter settings, the three stock pages
 * the converter still needs. The stock overview and every Modbus tool page are gone from the menu
 * and from the router (their .vue files stay in the repo unused).
 */

import { describe, it, expect, vi } from 'vitest';

vi.mock('@/utils/api', () => ({ api: vi.fn(), ApiError: class ApiError extends Error {} }));

vi.mock('@unhead/vue', () => ({
  injectHead: () => ({}),
  useHead: vi.fn(),
  createUnhead: vi.fn(() => ({})),
  headSymbol: Symbol('head'),
}));

describe('router menu', () => {
  it('exposes monitor, converter and the stock pages only', async () => {
    const { default: router } = await import('@/router');

    const menu = router.options.routes
      .filter((route) => route.meta?.menuName)
      .map((route) => ({
        path: route.path,
        menuName: route.meta!.menuName,
        menuGroup: route.meta!.menuGroup,
        menuIcon: route.meta!.menuIcon,
      }));

    expect(menu).toEqual([
      { path: '/', menuName: 'monitor', menuGroup: 'overview', menuIcon: 'gauge' },
      { path: '/converter', menuName: 'converter', menuGroup: 'configuration', menuIcon: 'settings' },
      { path: '/network', menuName: 'network', menuGroup: 'configuration', menuIcon: 'network' },
      { path: '/settings', menuName: 'serial_ports', menuGroup: 'configuration', menuIcon: 'sliders' },
      { path: '/system', menuName: 'system', menuGroup: 'configuration', menuIcon: 'cpu' },
    ]);

    for (const name of ['dashboard', 'tcp_gateway', 'sniffer', 'repeater', 'register_map']) {
      expect(router.hasRoute(name), name).toBe(false);
    }
    expect(router.hasRoute('settings')).toBe(true);
    expect(router.getRoutes().some((route) => route.path === '/converter')).toBe(true);
    expect(router.getRoutes().some((route) => route.path === '/')).toBe(true);
  });
});

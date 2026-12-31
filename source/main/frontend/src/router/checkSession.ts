import type { NavigationGuardReturn, RouteLocation } from 'vue-router';
import { passwordOfferPending, useSession } from '@/common/session';

// The monitor is the landing page: it is what the login page falls back to when no other page
// was requested. "dashboard" is the name the stock overview used to carry in this query.
const DEFAULT_MENU = 'monitor';
const LEGACY_DEFAULT_MENUS = ['dashboard', 'monitor'];

// Brings the user back to the page they asked for once they are through the login page.
const redirectQuery = (to: RouteLocation) =>
  (to.meta.menuName && to.meta.menuName !== DEFAULT_MENU ? { redirect: to.meta.menuName as string } : undefined);

export const checkSession = async (to: RouteLocation): Promise<NavigationGuardReturn> => {
  const session = await useSession();

  // The login page offers to set a password, until the user sets one or declines.
  if (session && passwordOfferPending.value) {
    if (to.path === '/login') {
      return;
    }
    return { path: '/login', query: redirectQuery(to) };
  }

  if (to.path === '/login' && session) {
    const redirect = to.query.redirect as string | undefined;
    return { path: redirect && !LEGACY_DEFAULT_MENUS.includes(redirect) ? redirect : '' };
  }

  if (to.meta.requiresAuth && !session) {
    return { path: '/login', query: redirectQuery(to) };
  }
};

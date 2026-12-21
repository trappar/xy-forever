// The app's routes (TanStack Router), Home (/), Install (/install/, one page: #283; the
// earlier per-stage links /install/<stage>/ lead to it) and Manage (/manage/ the OP-XY itself, /manage/firmware/,
// /manage/content/, /manage/files/, /manage/mods/: #457; /manage/settings/: #516), always with a trailing slash so that each is a directory index on
// static hosting. The links of the earlier pages (/connect/, /device/, /mods/, /files/) lead to their Manage pages.
// ?sim=PORT is kept across navigation; Files has its folder in ?dir=. Components load lazily: vite.config.ts reads the paths it
// emits from this router in Node (staticPaths).
import {
  createRootRoute,
  createRoute,
  createRouter,
  lazyRouteComponent,
  redirect,
  retainSearchParams,
  rootRouteId,
} from '@tanstack/react-router';
import { remembered, useConnection } from './connection.ts';
import { modsOn } from './flags.ts';

/** ?sim=PORT: the device simulator on 127.0.0.1:PORT through the dev server's relay (development and tests). */
export interface AppSearch {
  sim?: string;
  [key: string]: unknown;
}

const root = createRootRoute({
  validateSearch: (search: Record<string, unknown>): AppSearch => {
    const { sim, ...rest } = search;
    return sim === undefined || sim === null || sim === '' ? rest : { ...rest, sim: String(sim) };
  },
  search: { middlewares: [retainSearchParams(['sim'])] },
  beforeLoad: ({ location }) => {
    // an uninstall in progress keeps the Device page
    if (useConnection.getState().uninstalling && !location.pathname.endsWith('/manage/'))
      throw redirect({ to: '/manage/' });
  },
  component: lazyRouteComponent(() => import('./shell.tsx'), 'AppShell'),
});

/** The site's first load only: a browser that connected before skips Home for Manage (its OP-XY, or the wait for it).
 * Every later visit to Home (the logo, after Disconnect) shows it. */
let entry = true;
const home = createRoute({
  getParentRoute: () => root,
  path: '/',
  beforeLoad: () => {
    if (entry && remembered()) throw redirect({ to: '/manage/', replace: true });
  },
  component: lazyRouteComponent(() => import('./pages/home.tsx')),
});
/** Manage: its pages need a connection; without one it shows Connect in their place (pages/manage.tsx). */
const manage = createRoute({
  getParentRoute: () => root,
  path: 'manage',
  component: lazyRouteComponent(() => import('./pages/manage.tsx')),
});
const device = createRoute({
  getParentRoute: () => manage,
  path: '/',
  staticData: { title: 'Device' },
  component: lazyRouteComponent(() => import('./pages/device.tsx')),
});
/** #393: with mods off (flags.ts) the page's links lead to the Device page. */
const mods = createRoute({
  getParentRoute: () => manage,
  path: 'mods',
  staticData: { title: 'Mods' },
  beforeLoad: () => {
    if (!modsOn()) throw redirect({ to: '/manage/', replace: true });
  },
  component: lazyRouteComponent(() => import('./pages/mods.tsx')),
});
/** Files: ?dir= the folder shown, by its storage's name ("system/content/dlc", "user/projects"; none: both storages),
 * so that a link, a reload and back and forward land on it. */
export interface FilesSearch {
  dir?: string;
}
const files = createRoute({
  getParentRoute: () => manage,
  path: 'files',
  staticData: { title: 'Files' },
  validateSearch: (search: Record<string, unknown>): FilesSearch => {
    const dir = typeof search['dir'] === 'string' ? search['dir'].replace(/^\/+|\/+$/g, '') : '';
    return dir ? { dir } : {};
  },
  component: lazyRouteComponent(() => import('./pages/files.tsx')),
});
const firmware = createRoute({
  getParentRoute: () => manage,
  path: 'firmware',
  staticData: { title: 'Firmware' },
  component: lazyRouteComponent(() => import('./pages/firmware.tsx')),
});
const content = createRoute({
  getParentRoute: () => manage,
  path: 'content',
  staticData: { title: 'Content' },
  component: lazyRouteComponent(() => import('./pages/content.tsx')),
});
const settings = createRoute({
  getParentRoute: () => manage,
  path: 'settings',
  staticData: { title: 'Settings' },
  component: lazyRouteComponent(() => import('./pages/settings.tsx')),
});
/** The earlier pages' links (bookmarks, the README of a release) lead to their Manage pages. */
const moved = (path: string, to: '/manage/' | '/manage/mods/' | '/manage/files/') =>
  createRoute({
    getParentRoute: () => root,
    path,
    beforeLoad: () => {
      throw redirect({ to, replace: true });
    },
  });
const install = createRoute({ getParentRoute: () => root, path: 'install' });
const installIndex = createRoute({
  getParentRoute: () => install,
  path: '/',
  staticData: { title: 'Install' },
  component: lazyRouteComponent(() => import('./pages/install.tsx')),
});
/** The earlier install flow had a path per stage (#178): each leads to the one Install page, and the static build
 * still emits them so that old links work on static hosting. */
const EARLIER_STAGES =
  'boot menu enable refresh-open refresh-return confirm menu-help computer open-dev-menu start-transfer check-stock close-field-kit transfer exit-transfer write-os write-result write-help start mtp-help format-drive format-upload stop'.split(
    ' ',
  );
const installStage = createRoute({
  getParentRoute: () => install,
  path: '$stage',
  beforeLoad: () => {
    throw redirect({ to: '/install/', replace: true });
  },
});

const routeTree = root.addChildren([
  home,
  install.addChildren([installIndex, installStage]),
  manage.addChildren([device, firmware, content, files, mods, settings]),
  moved('connect', '/manage/'),
  moved('device', '/manage/'),
  moved('mods', '/manage/mods/'),
  moved('files', '/manage/files/'),
]);

export const router = createRouter({
  routeTree,
  basepath: import.meta.env?.BASE_URL ?? '/', // no import.meta.env when Node reads staticPaths
  trailingSlash: 'always',
  defaultPreload: false,
});

router.subscribe('onResolved', () => {
  entry = false;
  const { matches } = router.state;
  // no route but the root: an address the site does not have (its Page not found)
  const title =
    matches.at(-1)?.routeId === rootRouteId
      ? 'Page not found'
      : matches.findLast((m) => m.staticData.title)?.staticData.title;
  document.title = title ? `${title} · XY Forever` : 'XY Forever';
});

declare module '@tanstack/react-router' {
  interface Register {
    router: typeof router;
  }
  /** A page's name in the browser's tab, before " · XY Forever" (none: the site's name alone). */
  interface StaticDataRouteOption {
    title?: string;
  }
}

/** The paths the static build emits an index.html for: every route, each earlier install stage. */
export function staticPaths(): string[] {
  const paths = Object.keys(router.routesByPath).flatMap((full) => {
    const path = full.replace(/^\/|\/$/g, '');
    return path.includes('$stage') ? EARLIER_STAGES.map((stage) => path.replace('$stage', stage)) : [path];
  });
  return [...new Set(paths)].filter((path) => path !== '');
}

/** The simulator's port from ?sim, or null for Web Serial. */
export function simPort(): string | null {
  const { sim } = router.state.location.search;
  return typeof sim === 'string' ? sim : null;
}

/** Goes to an app path ('/', '/install', '/manage/mods'); the query is kept. */
export function navigatePath(path: string, options: { replace?: boolean } = {}): void {
  void router.navigate({
    to: (path.endsWith('/') ? path : path + '/') as '/' | '/install/' | '/manage/' | '/manage/mods/' | '/manage/files/',
    replace: options.replace ?? false,
  });
}

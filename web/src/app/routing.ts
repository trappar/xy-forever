// The app's routes (TanStack Router), Home (/), Install (/install/), the tutorial (/tutorial/) and Manage (/manage/ the OP-XY itself,
// /manage/firmware/, /manage/sound-packs/, /manage/mods/, /manage/files/, /manage/settings/), always with a
// trailing slash so that each is a directory index on static hosting. ?sim=PORT and ?from=NAME (app/from.ts) are kept
// across navigation; Files has its folder in ?dir=. Search values stay plain strings (no JSON: ?sim=7391, never
// ?sim=%227391%22). Components load
// lazily: vite.config.ts reads the paths it emits from this router in Node (staticPaths).
import {
  createRootRoute,
  createRoute,
  createRouter,
  lazyRouteComponent,
  redirect,
  retainSearchParams,
  rootRouteId,
  stringifySearchWith,
} from '@tanstack/react-router';
// relative, the imports here without @/: Node reads this file (staticPaths), and Node has no @/ alias
import { useConnection } from '../link/connection.ts';
import { siteOf } from './from.ts';

/** ?sim=PORT: the device simulator on 127.0.0.1:PORT through the dev server's relay (development and tests). */
export interface AppSearch {
  sim?: string;
  /** The site that sent the visitor here (app/from.ts); a name it does not list is dropped. */
  from?: string;
  [key: string]: unknown;
}

const root = createRootRoute({
  validateSearch: (search: Record<string, unknown>): AppSearch => {
    const { sim, from, ...rest } = search;
    return {
      ...rest,
      ...(typeof sim === 'string' && sim !== '' ? { sim } : {}),
      ...(typeof from === 'string' && siteOf(from) ? { from } : {}),
    };
  },
  search: { middlewares: [retainSearchParams(['sim', 'from'])] },
  beforeLoad: ({ location }) => {
    // an uninstall in progress keeps the Device page
    if (useConnection.getState().uninstalling && !location.pathname.endsWith('/manage/'))
      throw redirect({ to: '/manage/' });
  },
  component: lazyRouteComponent(() => import('@/app/shell.tsx'), 'AppShell'),
});

/** Home: an OP-XY that answers by itself (a browser that connected before) leads on to Manage. */
const home = createRoute({
  getParentRoute: () => root,
  path: '/',
  component: lazyRouteComponent(() => import('@/pages/home.tsx')),
});
/** Manage: its pages need a connection; without one it sends the visitor Home (pages/manage.tsx). */
const manage = createRoute({
  getParentRoute: () => root,
  path: 'manage',
  component: lazyRouteComponent(() => import('@/pages/manage.tsx')),
});
const device = createRoute({
  getParentRoute: () => manage,
  path: '/',
  staticData: { title: 'Device' },
  component: lazyRouteComponent(() => import('@/pages/device.tsx')),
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
  component: lazyRouteComponent(() => import('@/pages/files.tsx')),
});
const firmware = createRoute({
  getParentRoute: () => manage,
  path: 'firmware',
  staticData: { title: 'Firmware' },
  component: lazyRouteComponent(() => import('@/pages/firmware.tsx')),
});
const soundPacks = createRoute({
  getParentRoute: () => manage,
  path: 'sound-packs',
  staticData: { title: 'Sound packs' },
  component: lazyRouteComponent(() => import('@/pages/sound-packs.tsx')),
});
/** The Sound packs page's old address, which bookmarks and links still have. */
const oldSoundPacks = createRoute({
  getParentRoute: () => manage,
  path: 'content',
  beforeLoad: () => {
    throw redirect({ to: '/manage/sound-packs/', replace: true });
  },
});
const mods = createRoute({
  getParentRoute: () => manage,
  path: 'mods',
  staticData: { title: 'Mods' },
  component: lazyRouteComponent(() => import('@/pages/mods.tsx')),
});
const settings = createRoute({
  getParentRoute: () => manage,
  path: 'settings',
  staticData: { title: 'Settings' },
  component: lazyRouteComponent(() => import('@/pages/settings.tsx')),
});
const install = createRoute({ getParentRoute: () => root, path: 'install' });
const installIndex = createRoute({
  getParentRoute: () => install,
  path: '/',
  staticData: { title: 'Install' },
  component: lazyRouteComponent(() => import('@/pages/install.tsx')),
});
/** The tutorial: its address is on the OP-XY's screen. */
const tutorial = createRoute({
  getParentRoute: () => root,
  path: 'tutorial',
  staticData: { title: 'Tutorial' },
  component: lazyRouteComponent(() => import('@/pages/tutorial.tsx')),
});
const routeTree = root.addChildren([
  home,
  install.addChildren([installIndex]),
  tutorial,
  manage.addChildren([device, firmware, soundPacks, oldSoundPacks, mods, files, settings]),
]);

export const router = createRouter({
  routeTree,
  basepath: import.meta.env?.BASE_URL ?? '/', // no import.meta.env when Node reads staticPaths
  trailingSlash: 'always',
  defaultPreload: false,
  parseSearch: (text) => Object.fromEntries(new URLSearchParams(text)), // every value a string: ?sim=7391 stays text
  stringifySearch: stringifySearchWith(String),
});

// to another page, back and forward too: the connect dialog closes
router.subscribe('onBeforeNavigate', ({ pathChanged }) => {
  if (pathChanged) useConnection.setState({ connecting: null });
});

router.subscribe('onResolved', () => {
  const { matches } = router.state;
  // no route but the root: an address the site does not have (its Page not found)
  const title =
    matches.at(-1)?.routeId === rootRouteId
      ? 'Page not found'
      : matches.findLast((m) => m.staticData.title)?.staticData.title;
  document.title = title ? `${title} · XY Forever` : 'XY Forever: a firmware manager for the OP-XY'; // Home: index.html's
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

/** The paths the static build emits an index.html for: every route. */
export function staticPaths(): string[] {
  const paths = Object.keys(router.routesByPath).map((full) => full.replace(/^\/|\/$/g, ''));
  return [...new Set(paths)].filter((path) => path !== '');
}

/** The simulator's port from ?sim, or null for Web Serial. */
export function simPort(): string | null {
  const { sim } = router.state.location.search;
  return typeof sim === 'string' ? sim : null;
}

/** The visitor was sent here by another site, and goes back there (app/from.ts). */
export const sentHere = (): boolean => siteOf(router.state.location.search.from) !== undefined;

/** Goes to an app path ('/', '/install', '/manage/files'); the query is kept. */
export function navigatePath(path: string, options: { replace?: boolean } = {}): void {
  void router.navigate({
    to: (path.endsWith('/') ? path : path + '/') as '/' | '/install/' | '/manage/' | '/manage/files/',
    replace: options.replace ?? false,
  });
}

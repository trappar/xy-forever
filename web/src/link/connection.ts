// The app's state outside React: the XY Forever connection and what the shell shows about it. Nothing here opens or
// closes the port (device.ts does, from a click), and the store survives a Vite hot update, so neither StrictMode's
// double effects nor HMR touch the link.
import type { Client } from 'xy-forever';
import { create } from 'zustand';

interface Connection {
  client: Client | null;
  /** The connected OP-XY's XY Forever is older than this site (DeviceInfo.outdated): Manage offers only its update. */
  outdated: boolean;
  /** The install handed over: the "XY Forever is installed" dialog shows until closed. */
  installed: boolean;
  /** That install's tutorial was done, not skipped: the dialog says so. */
  practiced: boolean;
  /** Its last step too: XY Forever was opened with PLAY, so the dialog does not say how. */
  reopened: boolean;
  /** A visitor another site sent here (app/from.ts) can go back: XY Forever was there already, or is updated. */
  ready: 'found' | 'updated' | null;
  /** An uninstall runs: the app stays on the Device page. */
  uninstalling: boolean;
  /** The OS an uninstall restored (stock OS 1.2.1, or the previous OS without a verified stock copy): the app says
   * so until the next connection. null: none. */
  restoredOs: string | null;
  /** Another tab or app has the OP-XY's port (the last look or click: device.ts openDevice). */
  inUse: boolean;
  /** Uninstalls since this page was loaded: an install page already there starts over at each (pages/install.tsx). */
  uninstalls: number;
  /** The Install page's current step, once it shows: its header offers the OP-XY only at the first. */
  installStep: number | null;
  /** The owner disconnected: no look without a click (detect.ts) until the next connection or a reload. */
  held: boolean;
  /** The header's Connect device click: a look for a granted OP-XY, then the connect dialog. Here, not in the header:
   * a page that was still loading at the click brings its own header. Going to another page ends it (routing.ts). */
  connecting: 'looking' | 'asking' | null;
  /** The Manage address that sent a visitor without a connection Home: connecting leads back to it (detect.ts). */
  next: string | null;
}

const store = () =>
  create<Connection>(() => ({
    client: null,
    outdated: false,
    installed: false,
    practiced: false,
    reopened: false,
    ready: null,
    uninstalling: false,
    restoredOs: null,
    uninstalls: 0,
    inUse: false,
    installStep: null,
    held: false,
    connecting: null,
    next: null,
  }));
export const useConnection: ReturnType<typeof store> = import.meta.hot?.data.connection ?? store();
if (import.meta.hot) import.meta.hot.data.connection = useConnection;

/** This browser connected to XY Forever before (Web Serial: Chrome keeps the port's grant): the header says so. */
const GRANT = 'xyf.granted';
export function remembered(): boolean {
  try {
    return localStorage.getItem(GRANT) === '1';
  } catch {
    return false; // private mode
  }
}
export function remember(): void {
  try {
    localStorage.setItem(GRANT, '1');
  } catch {
    /* private mode: the live grant only */
  }
}

/** How often a page that asks for the OP-XY looks again while another tab or app has it: its closing is no event. */
export const IN_USE_MS = 2000;

/** What the Install page keeps in sessionStorage for a reload (install/checklist.ts). */
export const INSTALL_KEPT = 'xyf.install';
/** The step of the tutorial's page, kept the same way (tutorial/page.ts). */
export const TUTORIAL_KEPT = 'xyf.tutorial';
/** The install is over, or undone: the next one in this tab starts at step 1. */
export function forgetInstall(): void {
  try {
    sessionStorage.removeItem(INSTALL_KEPT);
  } catch {
    /* private mode: nothing kept */
  }
}
/** XY Forever was uninstalled. restoredOs: the OS the OP-XY runs now, when the owner saw it start. */
export function uninstalled(restoredOs: string | null): void {
  forgetInstall();
  useConnection.setState(({ uninstalls }) => ({
    client: null,
    installed: false,
    restoredOs,
    uninstalls: uninstalls + 1,
  }));
}

/** After a port appears, the looks: at once (a look says hello until XY Forever answers, about 0.2 s after its port),
 * then again for one that takes longer. */
export const AFTER_PORT_MS = [0, 500, 2000, 5000];

// Install switches to Manage by itself when XY Forever answers on a
// port this browser was given (on load, or when a port appears), and stays where it is when nothing answers. The
// install checklist and the app's finder (link/detect.ts) run as they do in the page; the router's navigation and
// the port's opening are stand-ins.
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { XyfError } from 'xy-forever';
import type { Client } from 'xy-forever';
import { STOCK_121 } from '@/install/checks.ts';
import { ENTRY } from '@/install/finish.ts';
import { installFlow } from '@/install/checklist.ts';
import type { InstallDeps } from '@/install/checklist.ts';

const app = vi.hoisted(() => ({ paths: [] as string[], answering: null as unknown, opens: 0, sent: false }));
vi.mock('@/app/routing.ts', () => ({
  navigatePath: (path: string) => app.paths.push(path),
  sentHere: () => app.sent,
  simPort: () => '7341', // a port to look on (the simulator's stand-in)
}));
vi.mock('@/link/device.ts', async (actual) => ({
  ...(await actual<typeof import('@/link/device.ts')>()),
  openDevice: async () => {
    app.opens++;
    if (!app.answering) throw new XyfError('disconnected', 'no granted XY Forever port answered');
    return app.answering;
  },
}));
const { useConnection } = await import('@/link/connection.ts');
const { disconnect } = await import('@/link/device.ts');
const { findDevice, openManage, toManage, watchForDevice } = await import('@/link/detect.ts');

const INFO: Record<string, string> = { type: 'firmware', name: 'OP-XY', version: '1.2.1', sha256: STOCK_121.sha256 };
/** XY Forever as its setup leaves it: no job, the stock entry in the library and the default. */
function installed(outdated = false): Client {
  const fake = {
    info: { outdated, version: '0.1.0', image: 'abcd1234', serial: 'X1', hello: { answers: () => false } },
    connected: true,
    onAsk: () => {},
    close: async () => {
      fake.connected = false;
    },
    call: async () => {
      throw new XyfError('not_found', 'job.status: not found', { command: 'job.status', status: 3 });
    },
    libraryEntry: async (entry: string) => {
      if (entry !== ENTRY) throw new XyfError('not_found', 'no such file', { command: 'file.read', status: 3 });
      return INFO;
    },
    readState: async () => ({ default: ENTRY }),
    readFile: async () => {
      throw new XyfError('not_found', 'no such file', { command: 'file.read', status: 3 });
    },
  };
  return fake as unknown as Client;
}

/** sessionStorage in Node: what the page keeps for a reload (the copy done, after an install). */
const kept = new Map<string, string>();
vi.stubGlobal('sessionStorage', {
  getItem: (key: string) => kept.get(key) ?? null,
  setItem: (key: string, value: string) => kept.set(key, value),
});

/** The Install page's checklist with the app's finder and hand-over (pages/install.tsx). */
function deps(): InstallDeps {
  return {
    midi: null,
    usb: null,
    computer: 'windows',
    serial: true,
    connect: async () => {
      throw new Error('no click in these tests');
    },
    find: async () => {
      const found = await findDevice();
      return found && { client: found, close: () => found.close() };
    },
    handoff: (lease, done) => toManage(lease?.client ?? null, done),
    release: { schema: 1, version: '0.1.0', image: 'abcd1234', sha256: 'a'.repeat(64), bytes: 1 },
    canary: async () => null,
  };
}
function install(more: Partial<InstallDeps> = {}) {
  const flow = installFlow({ ...deps(), ...more });
  flow.setShown(true);
  return flow;
}

beforeEach(() => {
  vi.useFakeTimers();
  app.paths = [];
  app.answering = null;
  app.opens = 0;
  app.sent = false;
  kept.clear();
  useConnection.setState({ client: null, installed: false, ready: null, held: false });
});
afterEach(() => {
  vi.useRealTimers();
});

describe('Install', () => {
  it('switches to Manage when XY Forever answers on load', async () => {
    const device = (app.answering = installed());
    install();
    await vi.waitFor(() => expect(app.paths).toEqual(['/manage']));
    expect(useConnection.getState()).toMatchObject({ client: device, installed: false });
  });
  it('an XY Forever older than the site: Manage, which offers its update, not a page that cannot read it', async () => {
    app.answering = installed(true);
    install();
    await vi.waitFor(() => expect(app.paths).toEqual(['/manage']));
    expect(useConnection.getState()).toMatchObject({ outdated: true, installed: false, ready: null });
  });
  it('a visitor from another site stays, with the way back; an older XY Forever is updated first', async () => {
    app.sent = true;
    app.answering = installed();
    install();
    await vi.waitFor(() => expect(useConnection.getState()).toMatchObject({ ready: 'found', installed: false }));
    expect(app.paths).toEqual([]);
    useConnection.setState({ client: null, ready: null });
    app.answering = installed(true);
    install();
    await vi.waitFor(() => expect(app.paths).toEqual(['/manage']));
    expect(useConnection.getState().ready).toBe(null);
  });
  it('stays on Install when nothing answers', async () => {
    const flow = install();
    await findDevice(); // after the page's look
    expect(app.opens).toBe(2);
    expect(app.paths).toEqual([]);
    expect(flow.view.getState().current).toBe(1);
    expect(useConnection.getState().client).toBeNull();
  });
  it('switches when XY Forever answers after a port appears', async () => {
    const events = new EventTarget();
    install({ onPort: (listener) => events.addEventListener('connect', listener) });
    await findDevice();
    expect(app.paths).toEqual([]);
    app.answering = installed(); // switched on holding PLAY
    events.dispatchEvent(new Event('connect'));
    await vi.advanceTimersByTimeAsync(0);
    await vi.waitFor(() => expect(app.paths).toEqual(['/manage']));
  });
  it('after an install, Install stays with the installed notice; Manage device leads on', async () => {
    kept.set('xyf.install', JSON.stringify({ copied: true })); // the copy done, before a reload
    const device = (app.answering = installed());
    install();
    await vi.waitFor(() => expect(useConnection.getState()).toMatchObject({ client: device, installed: true }));
    expect(app.paths).toEqual([]);
    openManage();
    expect(app.paths).toEqual(['/manage']);
  });
});

describe('Home and Manage without a connection', () => {
  it('takes XY Forever when it answers as the page shows', async () => {
    const device = (app.answering = installed());
    const stop = watchForDevice(new EventTarget());
    await findDevice();
    expect(useConnection.getState().client).toBe(device);
    stop();
  });
  it('stays on Connect when nothing answers, then takes XY Forever when a port appears', async () => {
    const events = new EventTarget();
    const stop = watchForDevice(events);
    await findDevice();
    expect(useConnection.getState().client).toBeNull();
    const device = (app.answering = installed());
    events.dispatchEvent(new Event('connect'));
    await vi.advanceTimersByTimeAsync(0);
    await findDevice();
    expect(useConnection.getState().client).toBe(device);
    stop();
  });
  it('never reconnects by itself after the owner disconnects', async () => {
    useConnection.setState({ client: (app.answering = installed()) });
    await disconnect();
    const stop = watchForDevice(new EventTarget());
    await findDevice();
    expect(app.opens).toBe(0);
    expect(useConnection.getState().client).toBeNull();
    stop();
  });
});

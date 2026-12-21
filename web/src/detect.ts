// Finding XY Forever without a click (#316). When an OP-XY this browser was given before (a
// granted Web Serial port: never the chooser) or the simulator answers as XY Forever, the app takes the connection
// and switches to Manage. Install looks through its checklist (install/checklist.ts: on load, when a port
// appears), which also follows XY Forever's first setup, then calls toManage; Home and the header's connect dialog
// look when they appear and when a port appears (watchForDevice), then enterManage. One look at a time, so two never open two links on one OP-XY;
// none while a device call runs, or after the owner disconnected (until the next connection or a reload).
import { useEffect } from 'react';
import type { Client, SerialConnectOptions } from 'xy-forever';
import { useConnection } from './connection.ts';
import { adopt, canConnect, deviceBusy, openDevice } from './device.ts';
import { modsOn } from './flags.ts';
import { navigatePath, router } from './routing.ts';

/** After a port appears, the looks: it may answer only after a moment. */
const AFTER_PORT_MS = [500, 2000, 5000];

let last: Promise<unknown> = Promise.resolve();

/** Makes what answered the app's connection: a connect, as the Connect click's. */
function take(found: Client): void {
  adopt(found);
}

/** XY Forever on a granted port (or the simulator), else null: none answers, the app holds a connection, a device call
 * runs, or the owner disconnected. */
export function findDevice(filters?: SerialConnectOptions['filters']): Promise<Client | null> {
  const look = last.then(async () => {
    const { client, held } = useConnection.getState();
    if (client || held || deviceBusy() || !canConnect()) return null;
    try {
      return await openDevice({ timeoutMs: 5_000, choose: false, filters });
    } catch {
      return null; // nothing answered
    }
  });
  last = look;
  return look;
}

/** XY Forever answered while Install showed: the app takes the connection, then Manage; right after an install
 * (installed), the Install page shows every step done and the "installed" dialog, whose Open Device leads on. */
export function toManage(found: Client, installed: boolean): void {
  if (useConnection.getState().client !== found) take(found);
  if (installed) useConnection.setState({ installed: true });
  else navigatePath('/manage');
}

/** The connection last led to Manage: a connection leads there once (Home and the connect dialog both ask). */
let entered: Client | null = null;

/** A connection made from Home or the header: on to Manage, or back to the Manage page that sent the visitor Home
 * (next). Once per connection. */
export function enterManage(): void {
  const { client, next } = useConnection.getState();
  if (!client || client === entered) return;
  entered = client;
  useConnection.setState({ next: null });
  if (next) void router.navigate({ href: next, replace: true }); // in place of Home's entry, as if never left
  else navigatePath('/manage');
}

/** The installed dialog's Open Device: Manage's Mods page while mods are on (#393), else Device. */
export function openManage(): void {
  navigatePath(modsOn() ? '/manage/mods' : '/manage');
}

/** Home and the connect dialog listen only while mounted. */
export function useDeviceDiscovery(): void {
  useEffect(() => watchForDevice((navigator as Navigator & { serial?: EventTarget }).serial), []);
}

/** Without a connection: looks now and whenever a port appears, and takes XY Forever when it answers. Returns
 * the stop. */
export function watchForDevice(serial: EventTarget | null | undefined): () => void {
  let live = true;
  const timers: ReturnType<typeof setTimeout>[] = [];
  const look = async (): Promise<void> => {
    if (!live) return;
    const found = await findDevice();
    if (!found) return;
    if (live && !useConnection.getState().client) take(found);
    else await found.close().catch(() => {});
  };
  const appeared = (): void => {
    for (const ms of AFTER_PORT_MS) timers.push(setTimeout(() => void look(), ms));
  };
  void look();
  serial?.addEventListener('connect', appeared);
  return () => {
    live = false;
    serial?.removeEventListener('connect', appeared);
    timers.forEach(clearTimeout);
  };
}

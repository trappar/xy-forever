// Finding XY Forever without a click. When an OP-XY this browser was given before (a
// granted Web Serial port: never the chooser) or the simulator answers as XY Forever, the app takes the connection
// and switches to Manage. Install looks through its checklist (install/checklist.ts: on load, when a port
// appears), which also follows XY Forever's first setup, then calls toManage; Home and the header's connect dialog
// look when they appear and when a port appears (watchForDevice), then enterManage. One look at a time, so two never open two links on one OP-XY;
// none while a device call runs, or after the owner disconnected (until the next connection or a reload).
import { useEffect } from 'react';
import type { Client, SerialConnectOptions } from 'xy-forever';
import { AFTER_PORT_MS, IN_USE_MS, useConnection } from '@/link/connection.ts';
import { adopt, canConnect, deviceBusy, openDevice } from '@/link/device.ts';
import { navigatePath, router, sentHere } from '@/app/routing.ts';
import type { LessonView } from '@/tutorial/lesson.ts';

let last: Promise<unknown> = Promise.resolve();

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
 * (installed), the Install page shows every step done and the "installed" dialog, whose Manage device leads on. A visitor
 * from another site gets the way back at once when XY Forever was there already, else its update first. found null: the
 * OP-XY went away right after the install. tutorial: how its tutorial went (none: it has none). */
export function toManage(
  found: Client | null,
  installed: boolean,
  tutorial?: Pick<LessonView, 'skipped' | 'reopened'>,
): void {
  if (found && useConnection.getState().client !== found) adopt(found);
  const sent = sentHere();
  if (sent && found?.info.outdated) navigatePath('/manage');
  else if (installed)
    useConnection.setState({
      installed: true,
      practiced: tutorial?.skipped === false,
      reopened: tutorial?.reopened === true,
    });
  else if (sent) useConnection.setState({ ready: 'found' });
  else navigatePath('/manage');
}

/** The connection last led to Manage: a connection leads there once (Home and the connect dialog both ask). */
let entered: Client | null = null;

/** A connection made from Home or the header: on to Manage, or back to the Manage page that sent the visitor Home
 * (next). A visitor from another site: on to Install, which leads back there (toManage). Once per connection. */
export function enterManage(): void {
  const { client, next } = useConnection.getState();
  if (!client || client === entered) return;
  entered = client;
  useConnection.setState({ next: null });
  if (next) void router.navigate({ href: next, replace: true }); // in place of Home's entry, as if never left
  else navigatePath(sentHere() ? '/install' : '/manage');
}

/** The installed dialog's Manage device: Manage's Device page. */
export function openManage(): void {
  navigatePath('/manage');
}

/** Calls back at the looks after each port that appears (AFTER_PORT_MS). Returns the stop. */
export function watchPorts(
  look: () => void,
  serial: EventTarget | null | undefined = (navigator as Navigator & { serial?: EventTarget }).serial,
): () => void {
  const timers: ReturnType<typeof setTimeout>[] = [];
  const appeared = (): void => {
    for (const ms of AFTER_PORT_MS) timers.push(setTimeout(look, ms));
  };
  serial?.addEventListener('connect', appeared);
  return () => {
    serial?.removeEventListener('connect', appeared);
    timers.forEach(clearTimeout);
  };
}

/** Home and the connect dialog listen only while mounted. asked: as watchForDevice's. */
export function useDeviceDiscovery(asked = false): void {
  useEffect(() => watchForDevice((navigator as Navigator & { serial?: EventTarget }).serial, asked), [asked]);
}

/** Without a connection: looks now and whenever a port appears, and takes XY Forever when it answers. asked: the owner
 * is connecting, so while another tab or app has the OP-XY it looks again until that ends (Home alone would take it
 * from whoever closes it). Returns the stop. */
export function watchForDevice(serial: EventTarget | null | undefined, asked = false): () => void {
  let live = true;
  let looking = false;
  const look = async (): Promise<void> => {
    if (!live || looking) return; // (a look under way sees the port too)
    looking = true;
    const found = await findDevice().finally(() => (looking = false));
    if (!found) return;
    if (live && !useConnection.getState().client) adopt(found);
    else await found.close().catch(() => {});
  };
  void look();
  const unwatch = watchPorts(() => void look(), serial ?? null);
  const again = asked ? setInterval(() => useConnection.getState().inUse && void look(), IN_USE_MS) : undefined;
  return () => {
    live = false;
    unwatch();
    clearInterval(again);
  };
}

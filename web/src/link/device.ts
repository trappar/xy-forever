// Device calls: the connection, opened only from a click (Connect, the Install page's Find), and TanStack Query over it.
// Every mutation shares one scope, so the OP-XY gets one action at a time (a second waits for the first); queries read
// what the pages show. A failure goes to the notice line; a lost link ends the
// connection (Manage then shows Connect).
import { MutationCache, QueryCache, QueryClient, useMutation } from '@tanstack/react-query';
import { Client, JobError, connectWebSerial, fileReason, isXyfError, webSerial } from 'xy-forever';
import type { SerialConnectOptions } from 'xy-forever';
import { ASK_TEXT, INSTALL_AGAIN_TEXT, SERIAL_OFF_TEXT, UNINSTALL_AGAIN_TEXT, orMissing } from 'xy-forever/app';
import { webSocketOpener } from 'xy-forever/dev';
import { remember, useConnection } from '@/link/connection.ts';
import { notice } from '@/app/notice.ts';
import { simPort } from '@/app/routing.ts';

type DeviceMeta = { label?: string };
declare module '@tanstack/react-query' {
  interface Register {
    queryMeta: DeviceMeta;
    mutationMeta: DeviceMeta;
  }
}

export const NO_ANSWER = 'Your OP-XY doesn’t answer.';

/** What went wrong, in the app's words. */
export function errorText(error: unknown): string {
  if (error instanceof JobError) return `The content switch stopped: ${error.message}`;
  if (isXyfError(error, 'busy')) return 'The OP-XY is busy. Wait for it to finish, then try again.';
  if (isXyfError(error, 'timeout') && error.fields?.['request']) return NO_ANSWER;
  if (isXyfError(error, 'install_again')) return INSTALL_AGAIN_TEXT;
  if (isXyfError(error, 'uninstall_again')) return UNINSTALL_AGAIN_TEXT;
  if (isXyfError(error, 'booting')) return 'Not saved: your OP-XY was already starting up.';
  if (isXyfError(error)) return error.fields && 'error' in error.fields ? fileReason(error) : error.message;
  return error instanceof Error ? error.message : String(error);
}

function failed(error: unknown): void {
  const { client } = useConnection.getState();
  if (client && !client.connected) useConnection.setState({ client: null });
  notice(errorText(error), 'error');
}

/** A read's failure. A read the link cut while an action runs is that action's to report: an update's restart cuts the
 * reads under way and the update finds the OP-XY again (then reads everything again), and a lost link fails the
 * action too. Taken for a lost link, it would end the connection the update keeps, and with it the update's outcome. */
function readFailed(error: unknown): void {
  if (isXyfError(error, 'disconnected') && queryClient.isMutating() > 0) return;
  failed(error);
}

export const queryClient = new QueryClient({
  queryCache: new QueryCache({ onError: readFailed }),
  mutationCache: new MutationCache({
    onMutate: (_variables, mutation) => notice(mutation.meta?.label ?? '', 'busy'),
    onSuccess: (_data, _variables, _result, mutation) => {
      if (mutation.meta?.label) notice('');
    },
    onError: (error) => failed(error),
  }),
  defaultOptions: {
    queries: { retry: false, staleTime: Infinity, refetchOnWindowFocus: false, refetchOnReconnect: false },
    mutations: { retry: false, scope: { id: 'device' } },
  },
});
// A new connection (or none) makes every answer read so far stale.
useConnection.subscribe((now, before) => {
  if (now.client !== before.client) queryClient.removeQueries();
});

/** A device action for React: a mutation in the device scope, a failure in the notice line; label: the busy notice
 * while it runs. */
export function useAction<V = void, T = unknown>(work: (variables: V) => Promise<T>, label?: string) {
  return useMutation({ mutationFn: work, meta: label ? { label } : {} });
}

/** A device action or query runs. */
export const deviceBusy = (): boolean => queryClient.isMutating() + queryClient.isFetching() > 0;

/** The connection, for a page that needs one (Manage shows Connect in their place without one). */
export function device(): Client {
  const { client } = useConnection.getState();
  if (!client) throw new Error('Not connected: connect your OP-XY first.');
  return client;
}

/**
 * An action's error when the link went away during it (the cable, a restart): what was cut, in place of the reads
 * after it, which only say "Not connected". null: the link is still up.
 */
export function linkLost(client: Client, error: unknown, doing: string): Error | null {
  if (client.connected && !isXyfError(error, 'disconnected')) return null;
  return new Error(`The connection to your OP-XY was lost while ${doing}.`, { cause: error });
}

/** Web Serial or the simulator can be used here. */
export const canConnect = (): boolean => simPort() !== null || webSerial() !== null;

/** The simulator, else Web Serial: a granted port that answers, the chooser (only from a click) when none does
 * (serial-connect.ts). filters: the install's release image has only the stock pair (RELEASE_FILTERS). Whether another
 * tab or app has the port is kept for the pages (inUse). */
export async function openDevice(
  options: Pick<SerialConnectOptions, 'filters' | 'choose' | 'timeoutMs'> = {},
): Promise<Client> {
  const port = simPort();
  if (port)
    return Client.connect(
      webSocketOpener(
        `${location.protocol === 'https:' ? 'wss' : 'ws'}://${location.host}/xyf-relay?sim=${encodeURIComponent(port)}`,
      ),
      { timeoutMs: 10_000 },
    );
  let inUse = false;
  try {
    return await connectWebSerial({ timeoutMs: 10_000, ...options });
  } catch (error) {
    inUse = isXyfError(error, 'in_use');
    throw error;
  } finally {
    useConnection.setState({ inUse });
  }
}

/** The OP-XY asks to allow this computer (asking), or no longer: the notice says so. */
export const askNotice = (asking: boolean): void =>
  notice(asking ? `${ASK_TEXT}: it asks to allow this computer (the 4 button allows).` : '', 'busy');

/** Makes found this app's connection; this browser now has the grant (remembered). */
export function adopt(found: Client): void {
  found.onAsk(askNotice);
  remember();
  useConnection.setState({ client: found, outdated: found.info.outdated, restoredOs: null, held: false });
  if (!found.info.serial) notice(SERIAL_OFF_TEXT, 'error'); // hello serial=off
}

/** Closes this app's connection: the owner's choice, so nothing reconnects without a click (detect.ts). */
export async function disconnect(): Promise<void> {
  const { client } = useConnection.getState();
  useConnection.setState({ client: null, held: true });
  await client?.close();
}

/** A text file on the device, or null when it is not there. */
export async function readText(client: Client, path: string, signal?: AbortSignal): Promise<string | null> {
  const data = await orMissing(client.readFile(path, { signal }), null);
  return data && new TextDecoder().decode(data);
}

/** The Connect click's busy line: the sidebar says Connecting meanwhile. */
export const CONNECTING = 'Looking for the OP-XY...';

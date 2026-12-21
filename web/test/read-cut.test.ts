// A read the link cut (src/link/device.ts): while an action runs (an update restarting the OP-XY) it is the action's to
// report, and the connection stays; with no action running it ends the connection and says why.
import { afterEach, expect, it, vi } from 'vitest';
import { MutationObserver } from '@tanstack/react-query';
import { XyfError } from 'xy-forever';
import type { Client } from 'xy-forever';
import { useConnection } from '@/link/connection.ts';
import { queryClient } from '@/link/device.ts';
import { notice } from '@/app/notice.ts';

vi.mock('@/app/notice.ts', () => ({ notice: vi.fn() })); // (the toasts need a page)
const failures = () => vi.mocked(notice).mock.calls.filter(([, kind]) => kind === 'error');

/** A connection whose link is down: an update's restart, or a cable pulled. */
function linkDown(): Client {
  const client = { connected: false } as unknown as Client;
  useConnection.setState({ client });
  return client;
}
const cutRead = () =>
  queryClient.fetchQuery({
    queryKey: ['firmware'],
    queryFn: () => Promise.reject(new XyfError('disconnected', 'the device went away')),
  });

afterEach(() => {
  vi.mocked(notice).mockClear();
  useConnection.setState({ client: null });
  queryClient.clear();
});

it('a read cut while an action runs keeps the connection and says nothing', async () => {
  const client = linkDown();
  let finish = (): void => {};
  const action = new MutationObserver(queryClient, {
    mutationFn: () => new Promise<void>((done) => (finish = done)),
  }).mutate();
  await vi.waitFor(() => expect(queryClient.isMutating()).toBe(1));
  await expect(cutRead()).rejects.toThrow('the device went away');
  expect(useConnection.getState().client).toBe(client);
  expect(failures()).toEqual([]);
  finish();
  await action;
});

it('a read cut with no action running ends the connection and says why', async () => {
  linkDown();
  await expect(cutRead()).rejects.toThrow('the device went away');
  expect(useConnection.getState().client).toBeNull();
  expect(failures()).toEqual([['the device went away', 'error']]);
});

// withoutReads (src/manage/data.ts): the sidebar's read of the packs, still waiting for a busy OP-XY when an uninstall
// starts, is stopped without a notice and read again after it. The uninstall's own failure still shows.
import { afterEach, expect, it, vi } from 'vitest';
import { MutationObserver, QueryObserver } from '@tanstack/react-query';
import { XyfError } from 'xy-forever';
import type { CallOptions, Client } from 'xy-forever';
import { useConnection } from '@/link/connection.ts';
import { packsRead, withoutReads } from '@/manage/data.ts';
import type { Packs } from '@/manage/data.ts';
import { queryClient } from '@/link/device.ts';
import { notice } from '@/app/notice.ts';

vi.mock('@/app/notice.ts', () => ({ notice: vi.fn() })); // (the toasts need a page)
const failures = () => vi.mocked(notice).mock.calls.filter(([, kind]) => kind === 'error');
const turn = () => new Promise<void>((done) => setImmediate(done));

let stop = (): void => {};
afterEach(() => {
  stop();
  vi.mocked(notice).mockClear();
  useConnection.setState({ client: null });
  queryClient.clear();
});

it('a read waiting when an uninstall starts says nothing, stops, and runs again after it', async () => {
  let busy = true;
  let resume = (): void => {}; // ends the read's pause: only the uninstall lets time pass
  const call = vi.fn(async (_name: string, _request: unknown, options?: CallOptions) => {
    options?.signal?.throwIfAborted(); // as the client's own calls
    if (busy) throw new XyfError('busy', 'config.get_v2: the device answered busy', { status: 15 });
    return { record: 1, count: 0, flags: 0, saving: 0, base: '', generation: '', mods: '', packs: 'packs=\n' };
  });
  const client = {
    info: { hello: { proto: '1.60' } },
    call,
    connected: true,
    listDir: async () => [],
    pause: () => new Promise<void>((done) => (resume = done)),
  };
  useConnection.setState({ client: client as unknown as Client });
  stop = new QueryObserver<Packs>(queryClient, { ...packsRead, staleTime: Infinity }).subscribe(() => {});
  await vi.waitFor(() => expect(call).toHaveBeenCalled());

  let polls = 0;
  const uninstall = new MutationObserver(queryClient, {
    mutationFn: () =>
      withoutReads(async () => {
        polls = call.mock.calls.length;
        for (let n = 0; n < 400; n++) {
          resume(); // past the read's own wait (configGet: 300 pauses)
          await turn();
        }
        polls = call.mock.calls.length - polls;
        busy = false;
        throw new Error('Uninstall failed: no space.');
      }),
  }).mutate();
  await expect(uninstall).rejects.toThrow('no space');
  expect(failures()).toEqual([['Uninstall failed: no space.', 'error']]);
  expect(polls).toBeLessThanOrEqual(1); // (one already on its way)
  await vi.waitFor(() => expect(queryClient.getQueryData(['packs'])).toBeDefined());
});

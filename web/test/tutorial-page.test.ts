// The tutorial's page (tutorial/page.ts): its loop goes on at once when the app connects.
import { afterEach, beforeEach, expect, it, vi } from 'vitest';
import type { Client } from 'xy-forever';
import { useConnection } from '@/link/connection.ts';
import { lessonView, runLesson } from '@/tutorial/page.ts';

vi.mock('@/app/routing.ts', () => ({ navigatePath: vi.fn(), router: {} }));
vi.mock('@/link/detect.ts', () => ({ findDevice: async () => null, watchPorts: () => () => {} }));
vi.mock('@/link/device.ts', () => ({ adopt: vi.fn(), queryClient: {} }));

beforeEach(() => void vi.useFakeTimers());
afterEach(() => void vi.useRealTimers());

it('Find my OP-XY: asked at once, not at the next look', async () => {
  const stop = runLesson();
  await vi.advanceTimersByTimeAsync(10);
  expect(lessonView.getState().met).toBe(false);
  const call = async () => ({
    state: 1,
    step: 0,
    page: 0,
    line: 0,
    chosen: 0,
    seen: 0,
    control: 0,
    worked: 0,
    uses: 0,
    opened: 1,
  });
  const info = { proto: '1.62', hello: { answers: () => true } };
  useConnection.setState({ client: { connected: true, info, call } as unknown as Client });
  await vi.advanceTimersByTimeAsync(0);
  expect(lessonView.getState().met).toBe(true);
  stop();
});

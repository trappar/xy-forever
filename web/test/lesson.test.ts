// The tutorial's lesson (tutorial/lesson.ts) on its own, a made-up OP-XY's answers fed to it: what was undone in step 7,
// STOP, an OP-XY that went away or was switched off, step 8 and a page that was hidden. The whole tutorial with XY Forever's
// own code: e2e/install-sim.e2e.ts.
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { XyfError } from 'xy-forever';
import type { Client } from 'xy-forever';
import { ASK_MS, GONE_MS, LATE_MS, OVER, lessonFlow } from '@/tutorial/lesson.ts';

const NONE = 0,
  OPEN = 1,
  STOPPED = 3;
const KNOB_2 = 2,
  BUTTON_2 = 10,
  BUTTON_3 = 11;
const REVIEW = 4;

/** menu.tutorial's reply fields; use: a control, and what it did. */
class OpXy {
  connected = true;
  told: string[] = [];
  reply = {
    version: 2,
    state: OPEN,
    step: 0,
    page: 0,
    line: 0,
    chosen: 0,
    seen: 0,
    control: 0,
    worked: 0,
    uses: 0,
    opened: 1,
  };
  async call(_name: string, { action, step }: { action: number; step: number }, _options?: { timeoutMs: number }) {
    if (!this.connected) throw new XyfError('disconnected', 'gone');
    if (action) this.told.push(action === 1 ? 'end' : `begin ${step}`);
    if (action === 1) this.reply = { ...this.reply, state: NONE, step: 0 };
    if (action === 2) this.reply = { ...this.reply, state: OPEN, step };
    return this.reply;
  }
  use(control: number, then: Partial<OpXy['reply']> = {}, worked = 1): void {
    this.reply = { ...this.reply, control, worked, uses: this.reply.uses + 1, ...then };
  }
}
/** A page on that step, the OP-XY's first answer heard. */
async function at(step: number, more: Partial<OpXy['reply']> = {}, kept: number | null = null) {
  const opXy = new OpXy();
  Object.assign(opXy.reply, { step, ...more });
  const flow = lessonFlow({ kept, reopens: true });
  const ask = () => flow.ask(opXy as unknown as Client);
  await ask();
  return { opXy, flow, ask, v: flow.view.getState };
}

beforeEach(() => void vi.useFakeTimers());
afterEach(() => void vi.useRealTimers());

describe('step 7 says what was undone', () => {
  const both = { page: REVIEW, chosen: 3 };
  it('Tape Loop, then Open-XY', async () => {
    const { opXy, ask, v } = await at(7, both);
    opXy.use(BUTTON_2, { chosen: 1 });
    await ask();
    expect(v().did).toBe('Tape Loop');
    opXy.use(BUTTON_2, { chosen: 0 });
    await ask();
    expect(v().did).toBe('Open-XY');
  });

  it('Open-XY first: Tape Loop stays on, but is no change without it', async () => {
    const { opXy, ask, v } = await at(7, both);
    opXy.use(BUTTON_2, { chosen: 2 });
    await ask();
    expect([v().did, v().now?.changes]).toEqual(['Open-XY', []]);
  });

  it('all at once, also when one was left', async () => {
    for (const chosen of [3, 1]) {
      const { opXy, ask, v } = await at(7, { ...both, chosen });
      opXy.use(BUTTON_3, { chosen: 0 });
      await ask();
      expect(v().did).toBe('undid all');
    }
  });
});

it('names a control the step has no use for, until the next one; not what was used while no page asked', async () => {
  const { opXy, ask, v } = await at(3);
  opXy.use(KNOB_2, {}, 0);
  await ask();
  expect(v().wrong).toMatchObject({ kind: 'turn', number: 2 });
  opXy.use(1);
  await ask();
  expect(v().wrong).toBeNull();
  await vi.advanceTimersByTimeAsync(15_000); // hidden, and the browser held its timers
  opXy.use(KNOB_2, {}, 0);
  await ask();
  expect([v().step, v().wrong]).toEqual([3, null]);
});

it('left right after Skip: the OP-XY is told still; the next visit is as on a page just loaded', async () => {
  const { opXy, flow, ask, v } = await at(5);
  const fresh = lessonFlow({ kept: null, reopens: true }).view.getState();
  const asking = ask(); // its answer comes after the page went
  flow.skip();
  flow.leave(opXy as unknown as Client);
  await asking;
  await vi.advanceTimersByTimeAsync(0);
  expect([opXy.told, v()]).toEqual([['end'], fresh]);
  opXy.reply = { ...opXy.reply, state: OPEN };
  opXy.use(KNOB_2, {}, 0); // before this visit
  await ask();
  expect(v()).toMatchObject({ step: 0, linked: true, wrong: null });
});

it('left in the middle of a step: it stays there and here, and what was pressed meanwhile is no news', async () => {
  const { opXy, flow, ask, v } = await at(3);
  flow.leave(opXy as unknown as Client);
  expect(v()).toMatchObject({ step: 3, linked: null });
  opXy.use(KNOB_2, {}, 0);
  await ask();
  expect([opXy.told, v().step, v().wrong]).toEqual([[], 3, null]);
});

it('ended with STOP on the OP-XY: over, though not complete; Start again begins anew', async () => {
  const { opXy, flow, ask, v } = await at(4);
  opXy.reply = { ...opXy.reply, state: STOPPED, step: 0 };
  await ask();
  expect(v()).toMatchObject({ step: OVER, skipped: true });
  flow.again();
  await ask();
  expect([v().step, opXy.told]).toEqual([0, ['begin 0']]);
});

it('no answer for a while: says so; switched off and on, the same step begins again', async () => {
  const { opXy, ask, v } = await at(5);
  const call = opXy.call.bind(opXy);
  opXy.call = async () => {
    throw new XyfError('timeout', 'no reply');
  };
  await ask();
  expect(v().linked).toBe(true); // one answer may be late
  await vi.advanceTimersByTimeAsync(GONE_MS);
  await ask();
  expect(v()).toMatchObject({ step: 5, linked: false });
  opXy.call = call;
  opXy.reply = { ...opXy.reply, state: NONE, step: 0, uses: 0 };
  await ask();
  await ask();
  expect(v()).toMatchObject({ step: 5, linked: true, wrong: null, did: null });
  expect(opXy.told).toEqual(['begin 5']);
});

it('a request that waits while the OP-XY checks an uploaded file: no word of trouble, and the step goes on', async () => {
  const { opXy, ask, v } = await at(5);
  const call = opXy.call.bind(opXy);
  opXy.call = async (...request) => {
    await new Promise((resolve) => setTimeout(resolve, 3 * GONE_MS)); // behind file.write_end, its own time not begun
    return call(...request);
  };
  const asking = ask();
  await vi.advanceTimersByTimeAsync(3 * GONE_MS - 1);
  expect(v()).toMatchObject({ step: 5, linked: true });
  await vi.advanceTimersByTimeAsync(1);
  await asking;
  expect(v()).toMatchObject({ step: 5, linked: true });
});

describe('step 8', () => {
  it('no answer, though the USB connection is still up: off at once; an answer after all takes that back', async () => {
    const { opXy, flow, ask, v } = await at(8);
    const call = opXy.call.bind(opXy);
    const limits: unknown[] = [];
    opXy.call = async (_name, _request, options?: { timeoutMs: number }) => {
      limits.push(options?.timeoutMs);
      await new Promise((resolve) => setTimeout(resolve, options!.timeoutMs));
      throw new XyfError('timeout', 'no reply');
    };
    const began = Date.now();
    const asking = (async () => {
      while (v().linked) {
        await flow.ask(opXy as unknown as Client);
        await new Promise((resolve) => setTimeout(resolve, ASK_MS));
      }
      return Date.now() - began;
    })();
    await vi.advanceTimersByTimeAsync(5000);
    expect([await asking, limits]).toEqual([700, [250, 250]]);
    opXy.call = call;
    await ask();
    expect(v()).toMatchObject({ step: 8, linked: true, late: false });
  });

  it('off and on again before the page noticed: complete', async () => {
    const { opXy, ask, v } = await at(8);
    opXy.reply = { ...opXy.reply, state: NONE, step: 0, uses: 0, opened: 0 };
    await ask();
    expect(v()).toMatchObject({ step: OVER, skipped: false });
  });

  it('off, and on with PLAY: complete; the page says when XY Forever takes too long', async () => {
    const { opXy, flow, ask, v } = await at(8);
    opXy.connected = false;
    await ask();
    await vi.advanceTimersByTimeAsync(LATE_MS - ASK_MS);
    flow.lost();
    expect(v()).toMatchObject({ step: 8, linked: false, late: false });
    await vi.advanceTimersByTimeAsync(ASK_MS);
    expect(v().late).toBe(true);
    Object.assign(opXy, { connected: true, reply: { ...opXy.reply, state: NONE, step: 0 } });
    await ask();
    expect(v()).toMatchObject({ step: OVER, skipped: false, reopened: true, late: false });
  });

  it('a page reloaded meanwhile remembers it', async () => {
    const { v } = await at(0, { state: NONE }, 8);
    expect(v()).toMatchObject({ step: OVER, skipped: false });
  });

  it('Do this later: complete, and over on the OP-XY', async () => {
    const { opXy, flow, ask, v } = await at(8);
    flow.later();
    await ask();
    expect([v().skipped, v().reopened, opXy.told, flow.done()]).toEqual([false, false, ['end'], true]);
  });
});

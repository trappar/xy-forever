// The Install page's live checklist (src/install/checklist.ts) in Node: each group ticks itself from what the page
// sees (the Mac copy and its read-back, WebUSB's disconnect when the owner leaves file transfer, XY Forever answering,
// the first start's setup in the menu step by step), the help's stall clock, the refusals (Field Kit holding USB, a
// skipped write, the dev menu step's 1.2.5 bootloader and blocked MIDI, an older image) and the hand-over. Fakes:
// test/fake-devices.ts (te-boot MIDI, the dev menu's MTP) and a scripted XY Forever over job.status.
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { XyfError, protocol } from 'xy-forever';
import type { Client } from 'xy-forever';
import { STOCK_121, STOCK_PATH, computerOf, sha256Hex } from '@/install/checks.ts';
import { ADOPT_DETAIL, ENTRY } from '@/install/finish.ts';

import { FAIL_MS, GONE_MS, POLL_MS, TUTORIAL_MS, WAIT_START_MS, installFlow } from '@/install/checklist.ts';
import type { InstallDeps, Lease } from '@/install/checklist.ts';
import type { ReleasePin } from '@/install/release.ts';
import { FakeMidi, FakeUsb } from './fake-devices.ts';

Object.assign(STOCK_121, { bytes: 4096 }); // as install.test.ts: a small stand-in for the 2.3 MB stock file
const IMAGE = Uint8Array.from({ length: 5_000 }, (_, i) => (i * 7) & 0xff);
const SHA = await sha256Hex(IMAGE);
const PIN: ReleasePin = { schema: 1, version: '0.2.0', image: SHA.slice(0, 8), sha256: SHA, bytes: IMAGE.length };
const { TYPE } = protocol;
const kept = new Map<string, string>();
vi.stubGlobal('sessionStorage', {
  getItem: (key: string) => kept.get(key) ?? null,
  setItem: (key: string, value: string) => kept.set(key, value),
});
vi.stubGlobal(
  'fetch',
  vi.fn(async () => new Response(IMAGE.slice())),
);

/** XY Forever as the page reads it: job.status (the plan's step), the stock entry, the default. */
class Device {
  plan: [number, number, string] | null = null;
  running: [number, number] | null = null; // the step's job: done of total
  entry = false;
  image = PIN.image;
  connected = true;
  /** menu.tutorial's state (null: an XY Forever without the command; 'silent': no answer) and the ends asked for. */
  tutorial: number | 'silent' | null = null;
  ends = 0;
  get info() {
    return {
      hello: { answers: (type: number) => type === TYPE['menu.tutorial'] && this.tutorial !== null },
      image: this.image,
      version: '0.2.0',
    };
  }
  async call(name?: string, request?: { action: number }): Promise<Record<string, unknown>> {
    if (name === 'menu.tutorial') {
      if (!this.connected || this.tutorial === 'silent') throw new XyfError('timeout', 'no reply', { command: name });
      if (request!.action) {
        this.ends++;
        this.tutorial = 0;
      }
      return { version: 1, state: this.tutorial };
    }
    if (!this.plan) throw new XyfError('not_found', 'job.status: not found', { command: 'job.status', status: 3 });
    const [step, steps, label] = this.plan;
    return {
      job: 1,
      phase: this.running ? 1 : step === 2 ? 5 : 8,
      done: this.running?.[0] ?? (step === 2 ? 1000 : 0),
      total: this.running?.[1] ?? (step === 2 ? STOCK_121.bytes : 0),
      error: 0,
      code: 0,
      elapsed_ms: 0,
      steps: 0,
      longest_ms: 0,
      peak: 0,
      debris: 0,
      detail: new TextEncoder().encode(step === 2 ? ADOPT_DETAIL : 'config'),
      plan_step: step,
      plan_steps: steps,
      plan_label: new TextEncoder().encode(label),
    };
  }
  async libraryEntry(id: string): Promise<Record<string, string>> {
    if (!this.entry || id !== ENTRY)
      throw new XyfError('not_found', 'no such file', { command: 'file.read', status: 3 });
    return { sha256: STOCK_121.sha256 };
  }
  async readState() {
    return { default: this.entry ? ENTRY : null };
  }
  async readFile(): Promise<Uint8Array> {
    throw new XyfError('not_found', 'no such file', { command: 'file.read', status: 3 });
  }
  async close() {}
}

function setup(more: Partial<InstallDeps> = {}) {
  const usb = new FakeUsb({ [STOCK_PATH]: new Uint8Array(STOCK_121.bytes) }, 64 * 1024 * 1024);
  const device = new Device();
  const handed: boolean[] = [];
  const gone: boolean[] = []; // handed over without a connection
  let answering = false;
  const lease = (): Lease => ({ client: device as unknown as Client, close: async () => {} });
  const flow = installFlow({
    midi: null,
    usb,
    computer: 'mac',
    serial: true,
    connect: async () => {
      if (!answering) throw new Error('the chooser was cancelled');
      return lease();
    },
    find: async () => (answering ? lease() : null),
    granted: async () => true,
    handoff: (found, installed) => {
      handed.push(installed);
      gone.push(!found);
    },
    release: PIN,
    canary: async () => null,
    ...more,
  });
  flow.setShown(true);
  const v = () => flow.view.getState();
  return { flow, usb, device, handed, gone, v, answer: (on = true) => (answering = on) };
}

beforeEach(() => {
  kept.clear();
  vi.useFakeTimers();
});
afterEach(() => {
  vi.useRealTimers();
});

describe('the live checklist', () => {
  it('takes the computer from the browser', () => {
    expect(computerOf({ userAgentData: { platform: 'macOS' } })).toBe('mac');
    expect(computerOf({ platform: 'MacIntel' })).toBe('mac');
    expect(computerOf({ userAgentData: { platform: 'Windows' } })).toBe('windows');
  });

  it('shows no bar while the owner chooses the OP-XY in the browser, a waiting one once it is chosen', async () => {
    const { flow, usb, v } = setup();
    const shown: unknown[] = [];
    flow.view.subscribe(({ work }) => work && shown.push([work.label, work.fraction]));
    flow.send();
    await vi.waitFor(() => expect(v().copied).toBe(true));
    expect(usb.requested).toBe(1);
    const choose = shown.findIndex((s) => (s as string[])[0] === 'Choose your OP-XY when your browser asks');
    expect(shown[choose]).toEqual(['Choose your OP-XY when your browser asks', undefined]);
    expect(shown[choose + 1]).toEqual(['Checking your OP-XY', null]);
  });

  it('shows an error it does not expect once looks have failed for FAIL_MS; looking on, it hands over once they work', async () => {
    const { flow, device, handed, v, answer } = setup();
    flow.send();
    await vi.waitFor(() => expect(v().copied).toBe(true));
    const refused = new XyfError('update_required', 'job.status: update XY Forever', { command: 'job.status' });
    const call = vi.spyOn(device, 'call').mockRejectedValue(refused);
    answer();
    await vi.advanceTimersByTimeAsync(FAIL_MS); // looks every 3 s, the first failed one 3 s in
    expect(v().problem).toBeNull(); // not at once: a restart may cut a look short
    await vi.advanceTimersByTimeAsync(6000);
    expect(v().problem).toMatchObject({ group: 6, detail: expect.stringContaining('job.status: update XY Forever.') });
    call.mockRestore();
    device.entry = true; // the setup ended meanwhile
    await vi.advanceTimersByTimeAsync(3000);
    expect(handed).toEqual([true]);
    expect(v().problem).toBeNull();
  });

  it('ticks each group from what it sees: the copy, leaving file transfer, XY Forever answering, its setup', async () => {
    const { flow, usb, device, handed, v, answer } = setup();
    expect([v().current, v().sendsDirectly]).toEqual([1, true]);
    flow.devMenuSeen(true); // "3. dev menu" is there already
    expect(v().current).toBe(2);
    flow.send();
    await vi.waitFor(() => expect(v().copied).toBe(true));
    expect(usb.find('os.ldr')!.data).toEqual(IMAGE);
    expect([v().current, v().busy, v().leftTransfer]).toEqual([3, false, false]);
    usb.leave(); // 2: exit file transfer
    expect(v().leftTransfer).toBe(true);

    device.plan = [2, 4, 'Adding firmware to the library']; // written, power cycled: the first start's setup
    answer();
    await vi.advanceTimersByTimeAsync(3000); // the page's next look
    expect(v()).toMatchObject({ found: true, current: 6 });
    expect(v().setup).toMatchObject({ step: 2, steps: 4, fraction: 1000 / STOCK_121.bytes, note: '' });
    await vi.advanceTimersByTimeAsync(WAIT_START_MS);
    device.plan = null; // a look between the last job and the record: the setup did start
    await vi.advanceTimersByTimeAsync(POLL_MS);
    expect(v().problem).toBeNull();
    device.entry = true;
    device.plan = [4, 4, 'Saving the base'];
    await vi.advanceTimersByTimeAsync(POLL_MS);
    expect(v().setup).toMatchObject({ step: 4, note: '' });
    expect(handed).toEqual([]); // not before the setup ended
    device.plan = null; // it ends on its own, asking nothing
    await vi.advanceTimersByTimeAsync(POLL_MS);
    expect(handed).toEqual([true]); // Device, while the OP-XY stays in its menu
  });

  it("shows one bar for the setup's six steps, each its share of the time, which never goes back", async () => {
    const { flow, device, v, answer } = setup();
    flow.send();
    await vi.waitFor(() => expect(v().copied).toBe(true));
    const seen: number[] = [];
    const at = async (step: number, done: number, total: number) => {
      device.plan = [step, 6, 'a step'];
      device.running = [done, total];
      await vi.advanceTimersByTimeAsync(3000);
      seen.push(v().setup!.fraction!);
    };
    answer();
    await at(3, 50, 100);
    await at(4, 0, 0); // its size not known yet
    await at(4, 100, 200);
    await at(4, 0, 100); // another job in the same step
    await at(6, 0, 1);
    const moved = v().since; // its help opens by itself only once the bar stands still
    await at(6, 1, 2);
    expect(v().since).toBeGreaterThan(moved);
    seen.pop();
    expect(seen.map((f) => Math.round(f * 1000))).toEqual([125, 224, 604, 604, 986]);
  });

  it('a write stuck on "looking for /os.ldr", redone from the dev menu without file transfer: XY Forever answering still ticks and hands off', async () => {
    const { flow, usb, device, handed, v, answer } = setup();
    flow.send();
    await vi.waitFor(() => expect(v().copied).toBe(true));
    usb.leave(); // 2: exit file transfer; the write then stalls
    const reads = usb.reads.length;
    // switched off, COM, 3, 5: written without file transfer, then the first start
    device.entry = true;
    answer();
    await vi.advanceTimersByTimeAsync(3000); // the page's next look
    expect(handed).toEqual([true]);
    expect(usb.reads.length).toBe(reads); // nothing asked of file transfer again
  });

  it('fetches one image before Install, which then starts without a download; none once XY Forever answered', async () => {
    const other = Uint8Array.from(IMAGE, (byte) => byte ^ 1);
    const sha256 = await sha256Hex(other);
    const release = { ...PIN, sha256, image: sha256.slice(0, 8) };
    const got = vi.mocked(fetch).mockClear();
    got.mockImplementation(async () => new Response(other.slice()));
    vi.resetModules(); // (one image a page load)
    const { installFlow: load } = await import('@/install/checklist.ts');
    const deps = { ...setup({ release }).flow.deps, find: async () => null };
    got.mockClear();
    const flow = load(deps);
    flow.setShown(true);
    await vi.waitFor(() => expect(got).toHaveBeenCalledTimes(1));
    flow.setShown(false);
    flow.setShown(true);
    flow.send();
    await vi.waitFor(() => expect(flow.view.getState().copied).toBe(true));
    expect(got).toHaveBeenCalledTimes(1);
    got.mockImplementation(async () => new Response(IMAGE.slice()));
  });

  it('keeps having left file transfer over a reload; a new copy unticks it', async () => {
    const { flow, usb, v } = setup();
    flow.send();
    await vi.waitFor(() => expect(v().copied).toBe(true));
    usb.leave();
    const again = setup();
    expect(again.v()).toMatchObject({ current: 3, leftTransfer: true });
    again.flow.startOver();
    expect(setup().v().leftTransfer).toBe(false);
  });

  it('takes the write and the restart from the owner, each a step of its own, kept over a reload; a new copy forgets them', async () => {
    const { flow, v } = setup({ granted: async () => false });
    flow.writtenOk(); // nothing copied: nothing to say yet
    expect(v().current).toBe(1);
    flow.send();
    await vi.waitFor(() => expect(v().copied).toBe(true));
    expect(v().current).toBe(3);
    flow.writtenOk();
    expect(v().current).toBe(4);
    expect(setup().v().current).toBe(4);
    flow.switchedOn();
    expect(v().current).toBe(5);
    expect(setup().v().current).toBe(5);
    flow.startOver();
    flow.send();
    await vi.waitFor(() => expect(v().copied).toBe(true));
    expect(v()).toMatchObject({ current: 3, written: false, switched: false });
  });

  it('restarts the stall clock with each new step', async () => {
    const { flow, v } = setup();
    const first = v().since;
    await vi.advanceTimersByTimeAsync(25_000);
    expect(v().since).toBe(first); // the same step: its help opens by itself (STALL_MS)
    flow.send();
    await vi.waitFor(() => expect(v().current).toBe(3));
    expect(v().since).toBeGreaterThan(first);
  });

  it('Field Kit holding USB is an error on Install; nothing is copied', async () => {
    const { flow, usb, v } = setup();
    usb.held = true;
    flow.devMenuSeen(true);
    flow.send();
    await vi.waitFor(() => expect(v().problem).not.toBeNull());
    expect(v().problem).toMatchObject({ group: 2, title: 'Another app is using your OP-XY' });
    expect(v().problem!.detail).toMatch(/Quit Field Kit.*Nothing was copied/);
    expect(usb.find('os.ldr')).toBeUndefined();
    expect(v().current).toBe(2);
  });

  it('a skipped write: Connect finds no XY Forever and says what to try; the owner goes back to the write', async () => {
    const { flow, v } = setup({ granted: async () => false });
    flow.send();
    await vi.waitFor(() => expect(v().copied).toBe(true));
    expect(v().granted).toBe(false); // so Connect shows
    flow.writtenOk();
    flow.switchedOn();
    flow.connect();
    await vi.waitFor(() => expect(v().problem).not.toBeNull());
    expect(v().problem).toMatchObject({ group: 5, title: 'No XY Forever answered' });
    expect(v().problem!.detail).toMatch(/usual OS started, hold PLAY/);
    flow.writeAgain();
    expect(v()).toMatchObject({ current: 3, rewrite: true, problem: null });
    flow.writtenOk();
    expect(v().current).toBe(4);
  });

  it('the dev menu step: te-boot is checked over MIDI and the dev menu switched on; the owner seeing it goes on', async () => {
    const midi = new FakeMidi({ product: 'OP-XY', serial: 'X1', bl_version: '1000.0.20+0', os_version: '1.2.1+0' });
    const { flow, v } = setup({ midi: midi.requestMIDIAccess });
    flow.switchDevMenuOn!();
    await vi.waitFor(() => expect(v().devMenu).toBe('enabled'));
    expect(midi.sent.at(-1)!.type).toBe(0xac);
    expect(v().current).toBe(1); // te-boot confirms nothing: the owner does
    expect(setup().v().devMenu).toBe('enabled'); // a reload
    flow.devMenuSeen(true);
    expect(v().current).toBe(2);
  });

  it('the dev menu step refuses a 1.2.5 bootloader and tells blocked MIDI from an OP-XY that does not answer', async () => {
    const old = new FakeMidi({ product: 'OP-XY', serial: 'X1', bl_version: '1000.0.23+0', os_version: '1.2.5+0' });
    let { flow, v } = setup({ midi: old.requestMIDIAccess });
    flow.switchDevMenuOn!();
    await vi.waitFor(() => expect(v().problem).not.toBeNull());
    expect(v().problem).toMatchObject({
      group: 1,
      kind: 'refuse',
      final: true,
      title: 'This OP-XY has the 1.2.5 bootloader',
    });
    expect(old.sent.every((f) => f.type === 0x09)).toBe(true); // nothing but the identity request
    expect(v().devMenu).toBeNull();
    for (const [error, title] of [
      [new DOMException('denied', 'NotAllowedError'), 'Your browser blocked MIDI'],
      [new Error('no OP-XY MIDI output'), 'Your OP-XY did not answer'],
    ] as const) {
      ({ flow, v } = setup({ midi: () => Promise.reject(error) }));
      flow.switchDevMenuOn!();
      await vi.waitFor(() => expect(v().problem).toMatchObject({ group: 1, title }));
      expect([v().devMenu, v().busy]).toEqual([null, false]);
    }
    expect(setup().flow.switchDevMenuOn).toBeNull(); // no Web MIDI
  });

  it('copying again skips the dev menu step and starts by going back to te-boot; an uninstall starts at that step', async () => {
    const { flow, v } = setup();
    flow.devMenuSeen(true);
    expect(v().leftList).toBe(false);
    flow.send();
    await vi.waitFor(() => expect(v().copied).toBe(true));
    flow.startOver();
    expect(v()).toMatchObject({ current: 2, leftList: true });
    expect(setup().v()).toMatchObject({ current: 2, leftList: true }); // a reload
    flow.reset();
    expect(v()).toMatchObject({ current: 1, devMenu: null, leftList: false });
  });

  it('an older XY Forever that never starts the setup is named', async () => {
    kept.set('xyf.install', JSON.stringify({ copied: true }));
    const { device, v, answer } = setup();
    device.image = 'ffffffff';
    answer();
    await vi.advanceTimersByTimeAsync(3000);
    expect(v().found).toBe(true);
    await vi.advanceTimersByTimeAsync(WAIT_START_MS + POLL_MS);
    expect(v().problem).toMatchObject({ group: 6, title: 'Another XY Forever is running' });
  });

  it('selects a preview build by default, allows switching to Stable, and resets to Preview on startOver', async () => {
    const preview: ReleasePin = {
      ...PIN,
      channel: 'preview',
      commit: 'd'.repeat(40),
      date: '2026-11-24T10:00:00Z',
    };
    const { flow, v } = setup({ canary: async () => preview });
    await vi.waitFor(() => expect(v().release?.channel).toBe('preview'));
    flow.choose('stable');
    expect(v().release?.channel).toBeUndefined();
    // switching even when preview has the same bytes as stable still updates the channel
    flow.choose('preview');
    expect(v().release?.channel).toBe('preview');
    flow.choose('stable');
    expect(v().release?.channel).toBeUndefined();
    flow.startOver();
    expect(v().release?.channel).toBe('preview');
  });

  it('XY Forever already there before any copy: Manage (not the installed notice)', async () => {
    const { device, handed, answer } = setup();
    device.entry = true;
    answer();
    await vi.advanceTimersByTimeAsync(3000);
    expect(handed).toEqual([]); // before the copy, no look every few seconds: on load and when a port appears
    const events = new EventTarget();
    const again = setup({ onPort: (listener) => events.addEventListener('connect', listener) });
    again.device.entry = true;
    again.answer();
    events.dispatchEvent(new Event('connect'));
    await vi.advanceTimersByTimeAsync(0);
    expect(again.handed).toEqual([false]);
  });
});

describe('the tutorial after the install', () => {
  /** Copied before (kept over a reload), the setup done, the page's first look answered. */
  async function atStep(tutorial: Device['tutorial'], keep: object = { copied: true }) {
    kept.set('xyf.install', JSON.stringify(keep));
    const page = setup();
    page.device.entry = true;
    page.device.tutorial = tutorial;
    page.answer();
    await vi.advanceTimersByTimeAsync(3000);
    return page;
  }
  const poll = () => vi.advanceTimersByTimeAsync(TUTORIAL_MS);

  it('waits while it is offered and runs, goes on at its last page, and never waits again', async () => {
    const { v, device, handed, gone } = await atStep(1);
    expect(v()).toMatchObject({ current: 7, teaches: true, practicing: false });
    device.tutorial = 2;
    await poll();
    expect(v()).toMatchObject({ current: 7, practicing: true });
    await vi.advanceTimersByTimeAsync(600_000); // whoever walks away finds it there
    expect(handed).toEqual([]);
    device.tutorial = 3;
    await poll();
    expect([handed, gone, device.ends]).toEqual([[true], [false], 0]);
    // the page reloaded while somebody runs it from Settings
    expect((await atStep(2, JSON.parse(kept.get('xyf.install')!))).handed).toEqual([true]);
  });

  it('goes on once it is skipped on the OP-XY', async () => {
    const { device, handed } = await atStep(1);
    device.tutorial = 0;
    await poll();
    expect(handed).toEqual([true]);
  });

  it('Skip ends it on the OP-XY first', async () => {
    const { flow, device, handed, gone } = await atStep(2);
    flow.skipTutorial();
    await vi.advanceTimersByTimeAsync(0);
    expect([device.ends, handed, gone]).toEqual([1, [true], [false]]);
  });

  it('shows no step when nothing is offered, or for an XY Forever that does not say', async () => {
    for (const none of [0, null]) {
      const { v, handed } = await atStep(none);
      expect([handed, v().teaches]).toEqual([[true], false]);
    }
  });

  it('an OP-XY that had XY Forever already: no step, whoever runs the tutorial', async () => {
    const page = setup();
    page.device.entry = true;
    page.device.tutorial = 2;
    page.answer();
    page.flow.connect();
    await vi.advanceTimersByTimeAsync(0);
    expect([page.handed, page.v().teaches]).toEqual([[false], true]);
  });

  it('goes on without the OP-XY once it is unplugged, or gives no answer', async () => {
    const unplugged = await atStep(1);
    unplugged.answer(false);
    unplugged.device.connected = false;
    await poll();
    expect([unplugged.handed, unplugged.gone]).toEqual([[true], [true]]);
    const silent = await atStep(1);
    silent.device.tutorial = 'silent';
    await poll();
    expect(silent.handed).toEqual([]); // one lost reply is nothing
    await vi.advanceTimersByTimeAsync(GONE_MS);
    expect(silent.handed).toEqual([true]);
  });

  it('a reload comes back to it: the OP-XY there still, or gone, or skipped before it is found', async () => {
    const before = await atStep(1);
    before.flow.setShown(false);
    await poll();
    const keep = JSON.parse(kept.get('xyf.install')!);
    const again = setup();
    expect(again.v()).toMatchObject({ current: 7, teaches: true });
    const found = await atStep(2, keep);
    expect([found.handed, found.v().current, found.v().practicing]).toEqual([[], 7, true]);
    found.flow.setShown(false);
    kept.set('xyf.install', JSON.stringify(keep));
    const gone = setup();
    await vi.advanceTimersByTimeAsync(GONE_MS - 2000);
    expect(gone.handed).toEqual([]);
    await vi.advanceTimersByTimeAsync(4000);
    expect([gone.handed, gone.gone]).toEqual([[true], [true]]);
    kept.set('xyf.install', JSON.stringify(keep));
    const skipped = setup();
    await vi.advanceTimersByTimeAsync(0);
    skipped.flow.skipTutorial();
    await vi.advanceTimersByTimeAsync(0);
    expect(skipped.handed).toEqual([true]);
  });
});

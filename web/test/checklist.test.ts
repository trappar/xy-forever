// The Install page's live checklist (src/install/checklist.ts) in Node: each step ticks itself from what the page
// sees (the Mac copy and its read-back, WebUSB's disconnect when the owner leaves file transfer, XY Forever answering,
// the first start's setup in the menu step by step), OP-XY 1.2.6 added behind the tutorial (newer-os.ts, the client's
// upload and import scripted), the refusals (Field Kit holding USB, a
// skipped write, the dev menu step's 1.2.5 bootloader and blocked MIDI, an older image) and the hand-over. Fakes:
// test/fake-devices.ts (te-boot MIDI, the dev menu's MTP) and a scripted XY Forever over job.status; where the client's
// own waiting matters, one behind the real client (firstStart).
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { Client, XyfError, protocol } from 'xy-forever';
import type { Transport, TransportSink, addFirmwareTfw, importQueuedFirmware } from 'xy-forever';
import { STOCK_121, STOCK_PATH, computerOf, sha256Hex } from '@/install/checks.ts';
import { ADOPT_DETAIL, ENTRY, SETUP_FILE, SETUP_SCHEMA } from '@/install/finish.ts';

import { FAIL_MS, POLL_MS, TUTORIAL_MS, WAIT_START_MS, installFlow } from '@/install/checklist.ts';
import { GONE_MS, OVER } from '@/tutorial/lesson.ts';
import type { InstallDeps, InstallFlow, Lease } from '@/install/checklist.ts';
import { NEWER_TFW } from '@/install/newer-os.ts';
import type { ReleasePin } from '@/install/release.ts';
import { FakeMidi, FakeUsb } from './fake-devices.ts';

/** What the client's own code (clients/ts, tested there) finds and does for OP-XY 1.2.6. */
const os = vi.hoisted(() => ({
  bases: [] as { id: string; pending?: boolean }[],
  fails: null as Error | null, // what reading the library throws instead
  reading: null as Promise<void> | null, // reading it ends with this
  add: vi.fn<typeof addFirmwareTfw>(),
  unpack: vi.fn<typeof importQueuedFirmware>(),
}));
vi.mock('xy-forever', async (original) => ({
  ...(await original<object>()),
  libraryBases: async () => {
    await os.reading;
    if (os.fails) throw os.fails;
    return os.bases;
  },
  addFirmwareTfw: os.add,
  importQueuedFirmware: os.unpack,
}));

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

/** The tutorial's states on the OP-XY. */
const NONE = 0,
  OPEN = 1,
  STOPPED = 3;
/** XY Forever as the page reads it: job.status (the plan's step), the stock entry, the default. */
class Device {
  plan: [number, number, string] | null = null;
  running: [number, number] | null = null; // the step's job: done of total
  entry = false;
  image = PIN.image;
  connected = true;
  /** menu.tutorial's state (null: an XY Forever without the command; 'silent': no answer), its step, and what was asked
   * but how far it is. */
  tutorial: number | 'silent' | null = null;
  step = 0;
  told: string[] = [];
  proto = '1.53'; // no import at the menu
  get info() {
    return {
      proto: this.proto,
      hello: { answers: (type: number) => type === TYPE['menu.tutorial'] && this.tutorial !== null },
      image: this.image,
      version: '0.2.0',
    };
  }
  async call(name?: string, request?: { action: number; step: number }): Promise<Record<string, unknown>> {
    if (name === 'menu.tutorial') {
      if (!this.connected || this.tutorial === 'silent') throw new XyfError('timeout', 'no reply', { command: name });
      if (request!.action === 1) this.tutorial = NONE;
      if (request!.action === 2) [this.tutorial, this.step] = [OPEN, request!.step];
      if (request!.action) this.told.push(request!.action === 1 ? 'end' : `begin ${request!.step}`);
      const open = this.tutorial === OPEN;
      const shown = { page: 0, line: 0, chosen: 0, seen: 0, control: 0, worked: 0, uses: 0, opened: 1 };
      return { version: 2, state: this.tutorial, step: open ? this.step : 0, ...shown };
    }
    if (name === 'file.read') throw new XyfError('not_found', 'no such file', { command: name, status: 3 });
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
  os.bases = [];
  os.reading = null;
  os.fails = null;
  os.add.mockReset();
  os.unpack.mockReset();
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
    expect(v().problem).toMatchObject({ group: 5, detail: expect.stringContaining('job.status: update XY Forever.') });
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
    expect(v()).toMatchObject({ found: true, current: 5 });
    expect(v().setup).toMatchObject({
      label: 'Adding firmware to the library',
      fraction: 1000 / STOCK_121.bytes,
      note: '',
    });
    await vi.advanceTimersByTimeAsync(WAIT_START_MS);
    device.plan = null; // a look between the last job and the record: the setup did start
    await vi.advanceTimersByTimeAsync(POLL_MS);
    expect(v().problem).toBeNull();
    device.entry = true;
    device.plan = [4, 4, 'Saving the base'];
    await vi.advanceTimersByTimeAsync(POLL_MS);
    expect(v().setup).toMatchObject({ label: 'Saving the base', note: '' });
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
    expect(seen.map((f) => Math.round(f * 1000))).toEqual([81, 142, 570, 570, 999]);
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

  it('a write that is stuck, kept over a reload; written, going back to it or copying again ends that', async () => {
    const { flow, v } = setup({ granted: async () => false });
    flow.writeStuck(); // nothing copied yet
    expect(v().stuck).toBe(false);
    flow.send();
    await vi.waitFor(() => expect(v().copied).toBe(true));
    flow.writeStuck();
    expect(setup().v()).toMatchObject({ current: 3, stuck: true });
    flow.writtenOk();
    expect(v()).toMatchObject({ current: 4, stuck: false });
    flow.writeAgain();
    expect(v()).toMatchObject({ current: 3, rewrite: true, stuck: false });
    flow.writeStuck();
    flow.startOver();
    expect(v()).toMatchObject({ current: 2, stuck: false });
  });

  it('takes the write from the owner, kept over a reload; a new copy forgets it', async () => {
    const { flow, v } = setup({ granted: async () => false });
    flow.writtenOk(); // nothing copied: nothing to say yet
    expect(v().current).toBe(1);
    flow.send();
    await vi.waitFor(() => expect(v().copied).toBe(true));
    expect(v().current).toBe(3);
    flow.writtenOk();
    expect(v().current).toBe(4);
    expect(setup().v().current).toBe(4);
    flow.startOver();
    flow.send();
    await vi.waitFor(() => expect(v().copied).toBe(true));
    expect(v()).toMatchObject({ current: 3, written: false });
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
    flow.connect();
    await vi.waitFor(() => expect(v().problem).not.toBeNull());
    expect(v().problem).toMatchObject({ group: 4, title: 'No XY Forever answered' });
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
    expect(v().problem).toMatchObject({ group: 5, title: 'Another XY Forever is running' });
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

/** When each part of a first start begins, in ms after its port appears: the write of onboarding.json, a job with no plan
 * yet; the setup's steps, one job after another; its end. */
const STEPS_MS = 222,
  END_MS = 93_487;
/** A first start behind the real client: each file command answers `busy` while a job runs, as on the OP-XY. */
function firstStart(): Transport {
  const began = Date.now();
  const hello = protocol.GOLDEN.find((g) => g.message === 'hello' && g.direction === 'reply')!.fields['info'] as string;
  const bytes = (text: string) => new TextEncoder().encode(text);
  const parser = new protocol.FrameParser();
  let sink: TransportSink | null = null;
  function answer({ type, payload }: protocol.Frame): Uint8Array {
    const at = Date.now() - began;
    const runs = at < END_MS;
    const planned = runs && at >= STEPS_MS;
    const ok = <T>(fields: T) => ({ ok: true, status: 0, fields }) as const;
    const no = (status: number) => ({ ok: false, status, fields: null }) as const;
    switch (type) {
      case protocol.TYPE.hello:
        return protocol.encodeHelloReply(ok({ info: hello }));
      case protocol.TYPE['menu.tutorial']:
        return protocol.encodeMenuTutorialReply(
          ok({
            version: 2,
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
          }),
        );
      case protocol.TYPE['job.status']:
        return protocol.encodeJobStatusReply(
          ok({
            ...{ job: planned ? 2 : 1, phase: runs ? 1 : 8, done: at, total: END_MS, steps: at },
            ...{ error: 0, code: 0, elapsed_ms: 0, longest_ms: 0, peak: 0, debris: 0, detail: new Uint8Array(32) },
            ...{
              plan_step: planned ? 1 : 0,
              plan_steps: planned ? 6 : 0,
              plan_label: bytes('Checking the OS'.padEnd(32, '\0')),
            },
          }),
        );
      case protocol.TYPE['file.read_stream']: {
        if (runs) return protocol.encodeFileReadStreamReply(no(protocol.STATUS.busy));
        const { path, offset } = protocol.decodeFileReadStreamRequest(payload);
        if (path !== SETUP_FILE) return protocol.encodeFileReadStreamReply(no(protocol.STATUS.not_found));
        // as it is masked: four masks of 0 first
        const record = bytes(`\0\0\0\0{"schema":"${SETUP_SCHEMA}","schema_version":1,"state":"done"}\n`);
        return protocol.encodeFileReadStreamReply(ok({ data: offset ? new Uint8Array() : record }));
      }
      case protocol.TYPE['file.read']:
        return protocol.encodeFileReadReply(no(runs ? protocol.STATUS.busy : protocol.STATUS.not_found));
      default:
        throw new Error(`unexpected request ${type}`);
    }
  }
  return {
    start: (to) => void (sink = to),
    write: async (data) => {
      for (const f of parser.feed(data)) {
        const reply = protocol.encodeFrame(f.type | protocol.REPLY, f.seq, answer(f));
        setTimeout(() => sink?.data(reply), 0);
      }
    },
    close: async () => sink?.closed(),
  };
}

describe('connected while the setup begins', () => {
  it('shows the setup and asks for OP-XY 1.2.6 at once, though a job with no plan runs', async () => {
    kept.set('xyf.install', JSON.stringify({ copied: true, written: true }));
    const device = firstStart();
    const client = Client.connect(async () => device);
    const { flow, v } = setup({
      connect: async () => ({ client: await client, close: async () => {} }),
      find: async () => null,
    });
    flow.connect();
    await vi.advanceTimersByTimeAsync(100); // the write of onboarding.json still runs
    expect(v()).toMatchObject({ current: 5, newer: { state: 'ask' } });
    await vi.advanceTimersByTimeAsync(POLL_MS);
    expect(v().setup?.label).toBe('Checking the OS');
    await vi.advanceTimersByTimeAsync(END_MS);
    expect(v()).toMatchObject({ setUp: true, setup: null });
  });

  it('XY Forever there already, a job of its own running: no install shows, then Manage', async () => {
    const { flow, device, handed, v, answer } = setup();
    const busy = new XyfError('busy', 'file.read: busy', { command: 'file.read', status: 15, fields: { busy: 'job' } });
    const read = vi.spyOn(device, 'libraryEntry').mockRejectedValue(busy);
    answer();
    flow.connect();
    await vi.advanceTimersByTimeAsync(POLL_MS);
    expect([v().current, handed]).toEqual([1, []]);
    read.mockRestore();
    device.entry = true;
    await vi.advanceTimersByTimeAsync(POLL_MS);
    expect(handed).toEqual([false]);
  });
});

describe('the tutorial after the install', () => {
  /** Copied before (kept over a reload), the setup done, the page's first look answered. */
  async function atStep(tutorial: Device['tutorial'], keep: object = { copied: true }, step = 0) {
    kept.set('xyf.install', JSON.stringify({ ...keep, newer: 'over' }));
    const page = setup();
    Object.assign(page.device, { proto: '1.62', entry: true, tutorial, step });
    page.answer();
    await vi.advanceTimersByTimeAsync(3000);
    return page;
  }
  const poll = () => vi.advanceTimersByTimeAsync(TUTORIAL_MS);

  it('stays until it ends on the OP-XY, and never comes again', async () => {
    const { flow, v, device, handed, gone } = await atStep(OPEN);
    expect(v()).toMatchObject({ current: 6, teaches: true, tutorial: { step: 0, linked: true } });
    flow.lesson.start();
    await poll();
    expect(v().tutorial.step).toBe(1);
    await vi.advanceTimersByTimeAsync(60_000); // whoever walks away finds it there
    expect(handed).toEqual([]);
    device.tutorial = STOPPED;
    await poll();
    expect([handed, gone, device.told]).toEqual([[true], [false], ['begin 1']]);
    // the page reloaded while somebody runs it from Settings
    expect((await atStep(OPEN, JSON.parse(kept.get('xyf.install')!))).handed).toEqual([true]);
  });

  it('Skip ends it on the OP-XY first', async () => {
    const { flow, device, handed, gone } = await atStep(OPEN);
    flow.lesson.skip();
    await vi.advanceTimersByTimeAsync(0);
    expect([device.told, handed, gone]).toEqual([['end'], [true], [false]]);
  });

  it('skips the step when it was ended on the OP-XY already, or for an XY Forever without it', async () => {
    for (const none of [STOPPED, null]) {
      const { v, handed } = await atStep(none);
      expect([handed, v().current]).toEqual([[true], 5]);
    }
  });

  it('an OP-XY that had XY Forever already: no step, whoever runs the tutorial', async () => {
    const page = setup();
    page.device.entry = true;
    page.device.tutorial = OPEN;
    page.answer();
    page.flow.connect();
    await vi.advanceTimersByTimeAsync(0);
    expect([page.handed, page.v().current]).toEqual([[false], 1]);
  });

  it('waits for an OP-XY that went away, and goes on at the same step; Skip goes on without it', async () => {
    const { flow, v, device, answer, handed, gone } = await atStep(OPEN, { copied: true }, 4);
    answer(false);
    device.connected = false;
    await vi.advanceTimersByTimeAsync(60_000);
    expect([v().current, v().tutorial]).toMatchObject([6, { step: 4, linked: false }]);
    Object.assign(device, { connected: true, tutorial: NONE }); // it was off
    answer();
    await vi.advanceTimersByTimeAsync(2 * TUTORIAL_MS);
    expect(v().tutorial).toMatchObject({ step: 4, linked: true });
    expect(device.told).toEqual(['begin 4']);
    answer(false);
    device.connected = false;
    await poll();
    flow.lesson.skip();
    await vi.advanceTimersByTimeAsync(0);
    expect([handed, gone]).toEqual([[true], [true]]);
  });

  it('a reload comes back to the step, also with the OP-XY off for the last one', async () => {
    const before = await atStep(OPEN, { copied: true }, 8);
    before.flow.setShown(false);
    await poll();
    const again = setup();
    expect(again.v()).toMatchObject({ current: 6, teaches: true, tutorial: { step: 8 } });
    await vi.advanceTimersByTimeAsync(GONE_MS);
    expect([again.handed, again.v().tutorial.linked]).toEqual([[], false]);
    Object.assign(again.device, { proto: '1.62', entry: true, tutorial: NONE });
    again.answer();
    await poll();
    expect([again.handed, again.v().tutorial]).toMatchObject([[true], { step: OVER, skipped: false }]);
  });
});

describe('OP-XY 1.2.6 beside the install', () => {
  /** The head of an official .tfw of that version. */
  const tfw = (version: number[], name = 'os.tfw') => {
    const head = new Uint8Array(600);
    head.set([0xba, 0xbe, 0xca, 0xfe]);
    head.set([0xbe, 0xef, 0xca, 0xfe, 1], 64);
    version.forEach((n, i) => (head[8 + 2 * i] = n));
    return new File([head], name);
  };
  const NEWER = tfw([1, 2, 6]);
  const TEACHES = { ...PIN, protocol: '1.62' };
  /** A step of the client's work that ends when the test says so. */
  function held<T>() {
    let end!: (value: T) => void, fail!: (error: Error) => void;
    const work = new Promise<T>((ok, no) => ((end = ok), (fail = no)));
    return { work, end, fail };
  }
  const queued = { id: 'opxy-126', name: 'OP-XY 1.2.6', version: '1.2.6', outcome: 'queued' } as const;
  const ready = { ready: true, queued: false, reason: '' };

  /** Copied, written, and in the middle of its setup. */
  async function settingUp(more: Partial<InstallDeps> = {}, prepare = (_: Device) => {}) {
    kept.set('xyf.install', JSON.stringify({ copied: true, written: true }));
    const page = setup({ release: TEACHES, ...more });
    page.device.proto = '1.62';
    page.device.tutorial = NONE;
    page.device.plan = [2, 4, 'Adding firmware to the library'];
    prepare(page.device);
    page.answer();
    await vi.advanceTimersByTimeAsync(3000);
    return {
      ...page,
      newer: () => page.v().newer,
      /** The setup ends; the tutorial is open (or was ended there). */
      ends: async (tutorial: Device['tutorial'] = OPEN) => {
        page.device.plan = null;
        page.device.entry = true;
        page.device.tutorial = tutorial;
        await vi.advanceTimersByTimeAsync(POLL_MS);
      },
    };
  }
  const second = () => vi.advanceTimersByTimeAsync(TUTORIAL_MS);

  it('is the file itself, not a page about TE Boot', () => {
    expect(NEWER_TFW).toBe('https://teenage.engineering/_software/op-xy/opxy_firmware_1_2_6.tfw');
  });

  it('chosen during the setup: added behind the tutorial, one bar for both parts; over when both are', async () => {
    const { flow, v, newer, ends, device, handed } = await settingUp();
    expect([v().current, newer()?.state]).toEqual([5, 'ask']);
    flow.chooseNewer(NEWER);
    await vi.waitFor(() => expect(newer()?.state).toBe('ready'));
    const sent = held<typeof queued>(),
      unpacked = held<typeof ready>();
    os.add.mockReturnValue(sent.work);
    os.unpack.mockReturnValue(unpacked.work);
    expect(os.add).not.toHaveBeenCalled(); // not while the setup runs
    await ends();
    expect(v()).toMatchObject({ current: 6, tutorial: { step: 0 }, newer: { state: 'adding', fraction: null } });
    os.add.mock.calls[0]![2]!.onProgress!(50, 100);
    expect(newer()?.fraction).toBeCloseTo(0.05);
    sent.end(queued);
    await second();
    os.unpack.mock.calls[0]![2]!.onProgress!(0.5);
    expect(newer()?.fraction).toBeCloseTo(0.55);
    device.tutorial = STOPPED;
    await second();
    expect(v()).toMatchObject({ current: 6, tutorial: { step: OVER }, newer: { state: 'adding' } });
    expect(handed).toEqual([]);
    unpacked.end(ready);
    await vi.advanceTimersByTimeAsync(0);
    expect(handed).toEqual([true]);
  });

  it('chosen after the setup: the step waits for it, or for its skip', async () => {
    const page = await settingUp();
    await page.ends(STOPPED); // the tutorial taken meanwhile
    await vi.advanceTimersByTimeAsync(60_000);
    expect(page.v()).toMatchObject({ current: 5, setUp: true, newer: { state: 'ask' } });
    expect(page.handed).toEqual([]);
    os.add.mockResolvedValue(queued);
    os.unpack.mockResolvedValue(ready);
    page.flow.chooseNewer(NEWER);
    await vi.waitFor(() => expect(page.handed).toEqual([true]));

    const skipped = await settingUp();
    skipped.flow.skipNewer();
    expect(skipped.newer()).toBeNull();
    await skipped.ends();
    expect(skipped.v()).toMatchObject({ current: 6, newer: null });
    skipped.flow.setShown(false);
    expect(JSON.parse(kept.get('xyf.install')!).newer).toBe('over'); // a reload does not ask again
  });

  it('skipped, or given a wrong file, while the page reads the library after the setup: that stands', async () => {
    for (const [act, newer] of [
      [(f) => f.skipNewer(), null],
      [(f) => f.chooseNewer(tfw([1, 2, 1], 'old.tfw')), { state: 'ask', reason: expect.stringMatching(/^old.tfw is/) }],
    ] as [(f: InstallFlow) => void, object | null][]) {
      const page = await settingUp();
      const read = held<void>();
      os.reading = read.work;
      await page.ends();
      expect(page.v()).toMatchObject({ setUp: true, newer: { state: 'ask' } });
      act(page.flow);
      await vi.waitFor(() => expect(page.newer()).toEqual(newer && expect.objectContaining(newer)));
      read.end();
      await second();
      expect(page.newer()).toEqual(newer && expect.objectContaining(newer));
      expect(page.v().current).toBe(newer ? 5 : 6);
      page.flow.setShown(false);
    }
  });

  it('says what a wrong file is, and asks for the right one', async () => {
    const { flow, newer } = await settingUp();
    const unreadable = new File([], 'a folder');
    unreadable.slice = () => Object.assign(new Blob(), { arrayBuffer: () => Promise.reject(new Error('a folder')) });
    for (const [file, reason] of [
      [tfw([1, 2, 1], 'old.tfw'), 'old.tfw is OP-XY 1.2.1. Choose the OP-XY 1.2.6 file.'],
      [new File(['words'], 'notes.txt'), 'notes.txt isn’t OP-XY firmware. Choose the OP-XY 1.2.6 file.'],
      [tfw([1, 2, 6], 'os.tfw.crdownload'), 'os.tfw.crdownload isn’t a .tfw file. Choose the OP-XY 1.2.6 file.'],
      [unreadable, 'Your browser can’t read a folder. Choose the OP-XY 1.2.6 file.'],
    ] as const) {
      flow.chooseNewer(file);
      await vi.waitFor(() => expect(newer()).toMatchObject({ state: 'ask', reason }));
    }
    flow.retryNewer(); // the download is clicked after it
    expect(newer()).toMatchObject({ state: 'ask', reason: '' });
  });

  it('an import that stopped: the reason, then again without sending, or skipped; it never holds up the install', async () => {
    const { flow, newer, ends, handed } = await settingUp();
    os.add.mockResolvedValue(queued);
    os.unpack.mockResolvedValue({ ready: false, queued: true, reason: 'Stopped.' });
    flow.chooseNewer(NEWER);
    await vi.waitFor(() => expect(newer()?.state).toBe('ready'));
    await ends(STOPPED);
    expect(newer()).toMatchObject({ state: 'failed', reason: 'Stopped.' });
    expect(handed).toEqual([]);
    os.bases = [{ id: 'opxy-126', pending: true }];
    flow.retryNewer();
    await second();
    expect([os.add.mock.calls.length, os.unpack.mock.calls.length, newer()?.state]).toEqual([1, 2, 'failed']);
    flow.skipNewer();
    await vi.advanceTimersByTimeAsync(0);
    expect(handed).toEqual([true]);
  });

  it('no answer during the import: says so in plain words, and Try again goes on', async () => {
    const { flow, newer, ends } = await settingUp();
    os.add.mockResolvedValue(queued);
    const silent = new XyfError('timeout', 'no reply to request 0x35 within 30000 ms', { fields: { request: 0x35 } });
    os.unpack.mockRejectedValueOnce(silent).mockResolvedValue(ready);
    flow.chooseNewer(NEWER);
    await vi.waitFor(() => expect(newer()?.state).toBe('ready'));
    await ends();
    expect(newer()).toMatchObject({ state: 'failed', reason: 'Your OP-XY doesn’t answer.' });
    flow.retryNewer();
    await second();
    expect(newer()).toBeNull();
  });

  it('a file the OP-XY cannot unpack is asked for again; an upload that failed is sent again', async () => {
    const { flow, newer, ends, handed } = await settingUp();
    flow.chooseNewer(NEWER);
    await vi.waitFor(() => expect(newer()?.state).toBe('ready'));
    os.add.mockRejectedValueOnce(new Error('No room.')).mockResolvedValue(queued);
    os.unpack.mockResolvedValueOnce({ ready: false, queued: false, reason: 'Damaged.' }).mockResolvedValue(ready);
    await ends();
    expect(newer()).toMatchObject({ state: 'failed', reason: 'No room.' });
    flow.retryNewer();
    await second();
    expect(newer()).toMatchObject({ state: 'failed', reason: 'Damaged.' });
    flow.retryNewer();
    expect(newer()?.state).toBe('ask');
    flow.chooseNewer(NEWER);
    await vi.waitFor(() => expect(newer()).toBeNull());
    expect(handed).toEqual([]); // the tutorial goes on
  });

  it('is not offered when the OP-XY has it, or can’t import it at the menu', async () => {
    const there = await settingUp({}, (device) => {
      const call = device.call.bind(device);
      device.call = async (name, request) => (name === 'file.read' ? {} : call(name, request));
    });
    expect(there.newer()).toBeNull();
    const older = await settingUp({}, (device) => (device.proto = '1.53'));
    expect(older.newer()).toBeNull();
    os.bases = [{ id: 'opxy-126' }]; // found only once the setup is over
    const late = await settingUp();
    await late.ends(STOPPED);
    expect(late.handed).toEqual([true]);
  });

  it('a release without a tutorial has no step 6: added at the end of the setup', async () => {
    const { flow, v, newer, ends, handed } = await settingUp(
      { release: { ...PIN, protocol: '1.58' } },
      (device) => (device.proto = '1.58'),
    );
    expect(v().teaches).toBe(false);
    flow.chooseNewer(NEWER);
    await vi.waitFor(() => expect(newer()?.state).toBe('ready'));
    const sent = held<typeof queued>();
    os.add.mockReturnValue(sent.work);
    os.unpack.mockResolvedValue(ready);
    await ends(OPEN); // its own, of before 1.62, which this page can't follow
    expect(v()).toMatchObject({ current: 5, setUp: true, newer: { state: 'adding' } });
    sent.end(queued);
    await vi.waitFor(() => expect(handed).toEqual([true]));
  });

  it('unplugged while it is added: says so; back again, it goes on after Try again', async () => {
    const { flow, v, newer, ends, device, answer, handed } = await settingUp();
    flow.chooseNewer(NEWER);
    await vi.waitFor(() => expect(newer()?.state).toBe('ready'));
    const sent = held<typeof queued>();
    os.add.mockReturnValueOnce(sent.work).mockResolvedValue(queued);
    os.unpack.mockResolvedValue(ready);
    await ends();
    device.connected = false;
    answer(false);
    sent.fail(new XyfError('disconnected', 'gone'));
    await second();
    expect(newer()).toMatchObject({ state: 'failed', reason: 'Your OP-XY disconnected.' });
    flow.retryNewer();
    await vi.advanceTimersByTimeAsync(GONE_MS + 3000);
    expect(newer()).toMatchObject({ state: 'failed', reason: 'Your OP-XY doesn’t answer.' });
    expect([v().current, handed]).toEqual([6, []]);
    device.connected = true;
    device.tutorial = STOPPED;
    answer();
    flow.retryNewer();
    await vi.waitFor(() => expect(handed).toEqual([true]));
  });

  it('the link lost before the page knows whether it is there: asked for, and looked for once the OP-XY is back', async () => {
    for (const there of [false, true]) {
      os.fails = new XyfError('disconnected', 'gone');
      const page = await settingUp({}, (device) => {
        device.plan = null; // over when the page finds it
        device.entry = true;
        device.tutorial = OPEN;
      });
      page.device.connected = false;
      page.answer(false);
      await vi.advanceTimersByTimeAsync(GONE_MS + 6000);
      expect(page.handed).toEqual([]);
      expect(page.v()).toMatchObject({ current: 5, setUp: true, newer: { state: 'ask' } });
      os.fails = null;
      os.bases = there ? [{ id: 'opxy-126' }] : [];
      page.device.connected = true;
      page.answer();
      await vi.advanceTimersByTimeAsync(3000);
      expect(page.handed).toEqual([]);
      if (there) expect(page.v()).toMatchObject({ current: 6, tutorial: { step: 0 }, newer: null });
      else expect(page.v()).toMatchObject({ current: 5, newer: { state: 'ask' } });
      page.flow.setShown(false);
      await second();
    }
  });

  it('a reload during the import: the OP-XY has the file, so it is not asked for', async () => {
    os.bases = [{ id: 'opxy-126', pending: true }];
    os.unpack.mockResolvedValue(ready);
    const { ends, handed } = await settingUp();
    await ends(STOPPED);
    await vi.waitFor(() => expect(handed).toEqual([true]));
    expect(os.add).not.toHaveBeenCalled();
  });

  it('a reload in step 8 while the OP-XY unpacks it: step 8 waits until the library can be read', async () => {
    kept.set('xyf.install', JSON.stringify({ copied: true, written: true, lesson: 'now', at: 8, release: TEACHES }));
    os.fails = new XyfError('busy', 'busy');
    const { v, device, answer, handed } = setup({ release: TEACHES });
    expect(v()).toMatchObject({ current: 6, adds: true, newer: null });
    const plan = [1, 2, 'Saving factory content'];
    Object.assign(device, { proto: '1.62', entry: true, tutorial: OPEN, step: 8, plan });
    answer();
    await vi.advanceTimersByTimeAsync(3000);
    expect(v()).toMatchObject({ tutorial: { step: 8, linked: true }, adds: true });
    os.fails = null;
    os.bases = [{ id: 'opxy-126' }];
    await vi.advanceTimersByTimeAsync(3000);
    expect(v()).toMatchObject({ tutorial: { step: 8, linked: true }, adds: false });
    expect(handed).toEqual([]);
  });
});

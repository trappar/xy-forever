// The call layer against a scripted device in memory: hello and the protocol check (outdated), the cmds
// check, typed errors, timeouts, stale replies, one request at a time, cancellation, events,
// chunk limits. No simulator.
import { createHash } from 'node:crypto';
import { afterEach, describe, expect, test, vi } from 'vitest';
import { Client, OLDEST_PROTOCOL, RESEND_MS, XyfError, decodeScreen, hex, sha256, SCREEN } from '../src/index.ts';
import { checkWaitMs, parseSlot, sameBytes } from '../src/client.ts';
import { sequenceReport } from '../src/config.ts';
import { macTty, mask } from './tty.ts';
import type { CallOptions, Transport, TransportSink } from '../src/index.ts';
import * as v1 from '../src/v1.ts';

const PRODUCT_HELLO = v1.GOLDEN.find((g) => g.message === 'hello' && g.direction === 'reply')!.fields['info'] as string;
const PRE_V1_HELLO = 'XYF1;service=usb;role=b;proto=1;install=stock-88a06a7e';

function le32(n: number): Uint8Array {
  return Uint8Array.of(n & 0xff, (n >>> 8) & 0xff, (n >>> 16) & 0xff, (n >>> 24) & 0xff);
}
function cat(...parts: Uint8Array[]): Uint8Array {
  const out = new Uint8Array(parts.reduce((n, p) => n + p.length, 0));
  let at = 0;
  for (const p of parts) {
    out.set(p, at);
    at += p.length;
  }
  return out;
}
function withoutCommand(text: string, type: number): string {
  const cmds = BigInt('0x' + /cmds=([0-9a-f]{32})/.exec(text)![1]!) & ~(BigInt(1) << BigInt(type));
  return text.replace(/cmds=[0-9a-f]{32}/, 'cmds=' + cmds.toString(16).padStart(32, '0'));
}

type Handler = (f: v1.Frame, dev: FakeDevice) => void;

/** A device in memory: answers hello, hands every other request to its handler. */
class FakeDevice implements Transport {
  sent: v1.Frame[] = [];
  outstanding = 0;
  mostOutstanding = 0;
  ended = false;
  readonly parser = new v1.FrameParser();
  private sink: TransportSink | null = null;
  private readonly handler: Handler;
  private readonly hello: string | null;

  /** hello null: a device that answers nothing. */
  constructor(handler: Handler = () => undefined, hello: string | null = PRODUCT_HELLO) {
    this.handler = handler;
    this.hello = hello;
  }

  start(sink: TransportSink): void {
    this.sink = sink;
  }

  async write(data: Uint8Array): Promise<void> {
    if (this.ended) throw new Error('closed');
    for (const f of this.parser.feed(data)) {
      this.sent.push(f);
      this.outstanding++;
      this.mostOutstanding = Math.max(this.mostOutstanding, this.outstanding);
      if (f.type === v1.TYPE.hello) {
        if (this.hello !== null) this.reply(f, 0, new TextEncoder().encode(this.hello));
      } else this.handler(f, this);
    }
  }

  async close(): Promise<void> {
    this.end();
  }

  end(): void {
    if (this.ended) return;
    this.ended = true;
    this.sink?.closed();
  }

  /** The reply to f with status and fields, after delayMs (0: on the next turn). */
  reply(f: v1.Frame, status: number, fields: Uint8Array = new Uint8Array(0), delayMs = 0): void {
    setTimeout(() => {
      this.outstanding--;
      this.push(v1.encodeFrame(f.type | v1.REPLY, f.seq, cat(le32(status), fields)));
    }, delayMs);
  }

  push(bytes: Uint8Array): void {
    if (!this.ended) this.sink?.data(bytes);
  }

  types(): number[] {
    return this.sent.map((f) => f.type);
  }
}

async function connected(dev: FakeDevice): Promise<Client> {
  return Client.connect(async () => dev, { timeoutMs: 1000 });
}

/** One file.read, the plain request of its own these tests need (readRange asks for a masked file.read_stream). */
const read = async (client: Client, path: string, offset: number, length: number, options: CallOptions = {}) =>
  (await client.call('file.read', { path, offset, length }, options)).data;

// Time-outs and pauses run on Vitest's fake clock where a test turns it on: no test waits for wall time.
afterEach(() => {
  vi.useRealTimers();
});
/** work's outcome (a value, or the error it threw), and whether it settled within ms of the fake clock. */
async function within<T>(ms: number, work: Promise<T>): Promise<{ settled: boolean; outcome: Promise<T | unknown> }> {
  let settled = false;
  const outcome = work.then(
    (v) => ((settled = true), v),
    (e: unknown) => ((settled = true), e),
  );
  await vi.advanceTimersByTimeAsync(ms);
  return { settled, outcome };
}

describe('connect', () => {
  test('hello gives the protocol, version, image and limits', async () => {
    const client = await connected(new FakeDevice());
    expect(client.info.proto).toBe(v1.VERSION);
    expect(client.info.version).toBe(/;version=([0-9.]+);/.exec(PRODUCT_HELLO)![1]);
    expect(client.info.image).toBe(/;image=([0-9a-f]{8});/.exec(PRODUCT_HELLO)![1]);
    expect(client.info.limits).toEqual({ payload: 4160, read: 1024, stage: 7340032 });
    expect(client.info.dev).toBe(true);
  });

  test('an earlier protocol: outdated, only its update is sent (update_required for the rest, nothing sent)', async () => {
    const minor = Number(OLDEST_PROTOCOL.split('.')[1]);
    const dev = new FakeDevice(() => undefined, PRODUCT_HELLO.replace(/proto=1\.[0-9]+/, `proto=1.${minor - 1}`));
    const client = await connected(dev);
    expect(client.info.outdated).toBe(true);
    await expect(client.listDir('/yaffs2')).rejects.toMatchObject({
      code: 'update_required',
      command: 'file.list',
      message: expect.stringMatching(/update XY Forever$/),
    });
    expect(dev.types()).toEqual([v1.TYPE.hello]);
    expect((await connected(new FakeDevice())).info.outdated).toBe(false);
    const newer = PRODUCT_HELLO.replace(/proto=1\.[0-9]+/, `proto=1.${minor + 1}`);
    expect((await connected(new FakeDevice(() => undefined, newer))).info.outdated).toBe(false);
  });

  describe("an outdated OP-XY's update", () => {
    const old = PRODUCT_HELLO.replace(/proto=1\.[0-9]+/, 'proto=1.29');
    const STEPS = ['stage.begin', 'stage.end', 'boot.install'] as const;
    /** An update whose step is answered status the first times; its error or null, how often each command was sent,
     * and how long it paused. */
    const updated = async (step: (typeof STEPS)[number], status: number, times: number) => {
      const dev = new FakeDevice((f, d) => {
        if (f.type === v1.TYPE[step] && times-- > 0) d.reply(f, status, new Uint8Array(12));
        else d.reply(f, 0, f.type === v1.TYPE['stage.data'] ? le32(512) : new Uint8Array(12));
      }, old);
      const client = await connected(dev);
      let paused = 0;
      vi.spyOn(client, 'pause').mockImplementation(async (ms) => void (paused += ms));
      const error = await client
        .stage(new Uint8Array(512))
        .then(
          ({ sha256 }) => client.bootInstall(sha256).then(() => null),
          (e: unknown) => e,
        )
        .catch((e: unknown) => e);
      const sent = (name: keyof typeof v1.TYPE) => dev.types().filter((t) => t === v1.TYPE[name]).length;
      expect(sent('job.status')).toBe(0);
      return { error, sent, paused };
    };

    test.each(STEPS)('%s: busy is waited out, any other error is not sent again', async (step) => {
      const { error, sent } = await updated(step, v1.STATUS.busy, 3);
      expect(error).toBe(null);
      expect(STEPS.map(sent)).toEqual(STEPS.map((s) => (s === step ? 4 : 1)));
      const other = await updated(step, v1.STATUS.link, 1);
      expect(other.error).toMatchObject({ code: 'link', command: step });
      expect([other.sent(step), other.paused]).toEqual([1, 0]);
    });

    test.each(STEPS)('%s: one that stays busy is said after 30 s', async (step) => {
      const { error, sent, paused } = await updated(step, v1.STATUS.busy, Infinity);
      expect(error).toMatchObject({ code: 'busy', command: step });
      expect(paused).toBeGreaterThan(28_000);
      expect(paused).toBeLessThanOrEqual(30_000);
      expect(sent(step)).toBeLessThan(40);
      if (step !== 'boot.install') expect(sent('boot.install')).toBe(0);
    });
  });

  test('the released 0.5.0 is managed, by its own hello', async () => {
    const released =
      'XYF1;service=usb;role=b;proto=1.48;install=stock-88a06a7e;version=0.5.0;image=4c654de4;mode=product;payload=4160;' +
      'read=1024;stage=7340032;cmds=0000002000006eea01f700077fff003e;dev=1;confirm=1;trust=none;serial=on;pipe=4;stage2=0'; // leak-ok: the command bitmap
    expect((await connected(new FakeDevice(() => undefined, released))).info).toMatchObject({
      version: '0.5.0',
      outdated: false,
    });
  });

  test('a device without a command list (pre-v1): update XY Forever', async () => {
    const dev = new FakeDevice(() => undefined, PRE_V1_HELLO);
    const error = await connected(dev).catch((e: unknown) => e);
    expect(error).toBeInstanceOf(XyfError);
    expect(error).toMatchObject({ code: 'update_required', message: expect.stringMatching(/update XY Forever/) });
    expect(dev.ended).toBe(true);
  });

  test('another protocol major: update this app', async () => {
    const dev = new FakeDevice(() => undefined, PRODUCT_HELLO.replace(/proto=1\.[0-9]+/, 'proto=2.0'));
    await expect(connected(dev)).rejects.toMatchObject({
      code: 'protocol',
      message: expect.stringMatching(/update this app/),
    });
  });

  test('a port that never answers: timeout, opened again meanwhile', async () => {
    let opens = 0;
    const silent = async (): Promise<Transport> => {
      opens++;
      return new FakeDevice(() => undefined, null);
    };
    vi.useFakeTimers();
    const run = await within(600, Client.connect(silent, { timeoutMs: 600, helloEveryMs: 100 }));
    expect(run.settled).toBe(true);
    expect(await run.outcome).toMatchObject({ code: 'timeout' });
    expect(opens).toBeGreaterThanOrEqual(1);
  });
});

describe('calls', () => {
  test('a command missing from cmds is refused before sending', async () => {
    const dev = new FakeDevice(() => undefined, withoutCommand(PRODUCT_HELLO, v1.TYPE['tfw.check']));
    const client = await connected(dev);
    await expect(client.tfwCheck('/yaffs2/x.tfw')).rejects.toMatchObject({
      code: 'update_required',
      command: 'tfw.check',
    });
    expect(dev.types()).not.toContain(v1.TYPE['tfw.check']);
  });

  test.each([
    ['refused', 14],
    ['busy', 15],
    ['cancelled', 16],
    ['unsupported', 2],
    ['link', 12],
    ['not_found', 8],
    ['unknown_status', 99],
  ] as const)('status %s becomes a typed error', async (code, status) => {
    const client = await connected(new FakeDevice((f, dev) => dev.reply(f, status)));
    await expect(read(client, '/yaffs2/a', 0, 16)).rejects.toMatchObject({ code, status, command: 'file.read' });
  });

  test('an error reply keeps its on_error fields', async () => {
    const client = await connected(new FakeDevice((f, dev) => dev.reply(f, 14, cat(le32(0), le32(0)))));
    await expect(
      client.call('file.write_staged', { path: '/yaffs2/x', sha256: new Uint8Array(32) }),
    ).rejects.toMatchObject({ code: 'refused', fields: { written: 0, readback_crc: 0 } });
  });

  test("no reply: timeout within the call's timeout; the late reply is dropped", async () => {
    let n = 0;
    const dev = new FakeDevice((f, d) => d.reply(f, 0, Uint8Array.of(n++), n === 1 ? 300 : 0));
    const client = await connected(dev);
    vi.useFakeTimers();
    const run = await within(100, read(client, '/yaffs2/a', 0, 1, { timeoutMs: 100 }));
    expect(run.settled).toBe(true);
    expect(await run.outcome).toMatchObject({ code: 'timeout' });
    await vi.advanceTimersByTimeAsync(200); // the late reply arrives now
    const next = await within(0, read(client, '/yaffs2/a', 0, 1));
    expect(await next.outcome).toEqual(Uint8Array.of(1));
    expect(client.link.dropped).toBe(1);
  });

  test('one request at a time', async () => {
    const dev = new FakeDevice((f, d) => d.reply(f, 0, Uint8Array.of(f.seq), 20));
    const client = await connected(dev);
    const reads = await Promise.all([0, 1, 2, 3].map((i) => read(client, '/yaffs2/a', i, 1)));
    expect(reads.map((r) => r.length)).toEqual([1, 1, 1, 1]);
    expect(dev.mostOutstanding).toBe(1);
  });

  test('cancel: in flight, before sending, and between chunks', async () => {
    const dev = new FakeDevice((f, d) => d.reply(f, 0, mask(new Uint8Array(v1.MAX_DATA)), 50)); // a whole read_stream piece
    const client = await connected(dev);
    const inFlight = new AbortController();
    setTimeout(() => inFlight.abort(), 10);
    await expect(client.readRange('/yaffs2/a', 0, 1024, { signal: inFlight.signal })).rejects.toMatchObject({
      code: 'aborted',
    });
    const before = dev.sent.length;
    await expect(client.readRange('/yaffs2/a', 0, 1024, { signal: AbortSignal.abort() })).rejects.toMatchObject({
      code: 'aborted',
    });
    expect(dev.sent.length).toBe(before);
    const between = new AbortController();
    await expect(
      client.readFile('/yaffs2/a', { signal: between.signal, onProgress: () => between.abort() }),
    ).rejects.toMatchObject({ code: 'aborted' });
    expect(dev.sent.length).toBe(before + 1);
  });

  test('the link drops mid-request: disconnected, and later calls too', async () => {
    const client = await connected(new FakeDevice((_, d) => setTimeout(() => d.end(), 10)));
    await expect(client.readRange('/yaffs2/a', 0, 1)).rejects.toMatchObject({ code: 'disconnected' });
    expect(client.connected).toBe(false);
    await expect(client.readRange('/yaffs2/a', 0, 1)).rejects.toMatchObject({ code: 'disconnected' });
  });

  test('log events reach listeners; unknown events are ignored', async () => {
    const dev = new FakeDevice((f, d) => {
      d.push(v1.encodeFrame(0xd5, 0, Uint8Array.of(1, 2, 3)));
      d.push(v1.encodeFrame(v1.TYPE.log, 0, v1.encodeLogEvent({ zero: 0, ms: 5, text: 'xyf install step 1' })));
      d.reply(f, 0, cat(le32(1), le32(1), le32(8)));
    });
    const client = await connected(dev);
    const lines: string[] = [];
    client.onLog((e) => lines.push(e.text));
    expect(await client.bootInstall(new Uint8Array(32))).toEqual({ written: 1, partition: 1, sectors: 8 });
    expect(lines).toEqual(['xyf install step 1']);
  });

  test('1.37: progress events reach listeners: sectors written, then read back', async () => {
    const dev = new FakeDevice((f, d) => {
      d.push(v1.encodeFrame(v1.TYPE.progress, 0, v1.encodeProgressEvent({ zero: 0, phase: 1, done: 128, total: 911 })));
      d.push(v1.encodeFrame(v1.TYPE.progress, 0, v1.encodeProgressEvent({ zero: 0, phase: 2, done: 911, total: 911 })));
      d.reply(f, 0, cat(le32(466156), le32(2), le32(911)));
    });
    const client = await connected(dev);
    const seen: unknown[] = [];
    const stop = client.onProgress((e) => seen.push(e));
    await client.bootInstall(new Uint8Array(32));
    expect(seen).toEqual([
      { phase: 'written', done: 128, total: 911 },
      { phase: 'read back', done: 911, total: 911 },
    ]);
    stop();
  });

  test('Ask before USB control: waiting is sent again until the device is answered; declined is not allowed', async () => {
    let waits = 2;
    const dev = new FakeDevice((f, d) =>
      d.reply(f, waits-- > 0 ? v1.STATUS.waiting : 0, cat(le32(1), le32(1), le32(8))),
    );
    const client = await connected(dev);
    expect([client.info.ask, client.info.trust]).toEqual([true, 'none']);
    const asks: boolean[] = [];
    client.onAsk((on) => asks.push(on));
    vi.useFakeTimers();
    const run = await within(1100, client.bootInstall(new Uint8Array(32))); // sent again after RETRY_MS, twice
    expect(run.settled).toBe(true);
    expect(await run.outcome).toEqual({ written: 1, partition: 1, sectors: 8 });
    vi.useRealTimers();
    expect([asks, dev.types().filter((t) => t === v1.TYPE['boot.install']).length]).toEqual([[true, false], 3]);
    const refused = await connected(new FakeDevice((f, d) => d.reply(f, v1.STATUS.declined)));
    await expect(refused.bootInstall(new Uint8Array(32))).rejects.toMatchObject({
      code: 'declined',
      message: expect.stringContaining('not allowed'),
    });
  });

  test('not_ready is sent again until the device has read its settings, with no question', async () => {
    let starting = 2;
    const dev = new FakeDevice((f, d) =>
      d.reply(f, starting-- > 0 ? v1.STATUS.not_ready : 0, cat(le32(1), le32(1), le32(8))),
    );
    const client = await connected(dev);
    const asks: boolean[] = [];
    client.onAsk((on) => asks.push(on));
    vi.useFakeTimers();
    const run = await within(1100, client.bootInstall(new Uint8Array(32)));
    expect(run.settled).toBe(true);
    expect(await run.outcome).toEqual({ written: 1, partition: 1, sectors: 8 });
    vi.useRealTimers();
    expect([asks, dev.types().filter((t) => t === v1.TYPE['boot.install']).length]).toEqual([[], 3]);
  });

  test('staging uses the hello limits: chunk size and capacity', async () => {
    const hello = PRODUCT_HELLO.replace('payload=4160', 'payload=600').replace('stage=7340032', 'stage=5000');
    let received = 0;
    const dev = new FakeDevice((f, d) => {
      if (f.type === v1.TYPE['stage.data']) {
        received += f.payload.length - 4;
        d.reply(f, 0, le32(received));
      } else d.reply(f, 0);
    }, hello);
    const client = await connected(dev);
    const data = Uint8Array.from({ length: 2000 }, (_, i) => i & 0xff);
    const staged = await client.stage(data);
    expect(staged.crc32).toBe(v1.crc32(data));
    const sizes = dev.sent.filter((f) => f.type === v1.TYPE['stage.data']).map((f) => f.payload.length - 4);
    expect(sizes).toEqual([596, 596, 596, 212]);
    const sent = dev.sent.length;
    await expect(client.stage(new Uint8Array(5001))).rejects.toMatchObject({ code: 'too_large' });
    expect(dev.sent.length).toBe(sent);
  });

  test('a cancelled staging is ended on the OP-XY', async () => {
    const stop = new AbortController();
    const dev = new FakeDevice((f, d) => {
      if (f.type === v1.TYPE['stage.data']) stop.abort();
      else d.reply(f, f.type === v1.TYPE['stage.end'] ? v1.STATUS.state : 0);
    });
    const client = await connected(dev);
    await expect(client.stage(new Uint8Array(9000), { signal: stop.signal })).rejects.toThrow();
    expect(dev.types().at(-1)).toBe(v1.TYPE['stage.end']);
  });
});

describe('lost and split replies', () => {
  /** A device whose replies reach the page in pieces of 1..max bytes (seeded), as a serial port's reads may cut them. */
  class SplittingDevice extends FakeDevice {
    private seed = 1;
    max = 97;
    /** Replies whose last `cut` bytes never arrive, by request number (from 1). */
    cuts = new Map<number, number>();
    private n = 0;
    override push(bytes: Uint8Array): void {
      const cut = this.cuts.get(++this.n) ?? 0;
      const kept = bytes.subarray(0, bytes.length - cut);
      for (let at = 0; at < kept.length;) {
        this.seed = (this.seed * 1103515245 + 12345) & 0x7fffffff;
        const take = 1 + (this.seed % this.max);
        super.push(kept.slice(at, at + take));
        at += take;
      }
    }
  }
  const data = (seq: number): Uint8Array => Uint8Array.from({ length: 1024 }, (_, i) => (i * 7 + seq) & 0xff);

  test('replies cut at any byte, many to a read: every one whole, nothing dropped', async () => {
    const dev = new SplittingDevice((f, d) => d.reply(f, 0, data(f.seq)));
    const client = await connected(dev);
    for (const max of [1, 2, 7, 64, 97, 1100]) {
      dev.max = max;
      for (let i = 0; i < 40; i++) {
        const before = dev.sent.length;
        const got = await read(client, '/yaffs2/a', 0, 1024);
        expect(got).toEqual(data(dev.sent[before]!.seq));
      }
    }
    expect(client.link.dropped).toBe(0);
  });

  test('a read whose reply loses its tail is sent once more after RESEND_MS, and answers', async () => {
    const dev = new SplittingDevice((f, d) => d.reply(f, 0, data(f.seq)));
    const client = await connected(dev);
    dev.cuts.set(2, 90); // hello was the first reply: the first read's reply loses its last 90 bytes
    vi.useFakeTimers();
    const run = await within(RESEND_MS + 10, read(client, '/yaffs2/a', 0, 1024));
    expect(run.settled).toBe(true);
    expect(await run.outcome).toEqual(data(dev.sent.at(-1)!.seq));
    expect(dev.types().filter((t) => t === v1.TYPE['file.read'])).toHaveLength(2);
  });

  test('the state of an import is asked again after RESEND_MS, until the time-out', async () => {
    let lost = 1;
    const dev = new FakeDevice((f, d) => void (lost-- > 0 || d.reply(f, 0, cat(le32(1), le32(1), le32(7)))));
    const client = await connected(dev);
    const asked = () => dev.types().filter((t) => t === v1.TYPE['menu.converge']).length;
    vi.useFakeTimers();
    const first = sequenceReport(client);
    await vi.waitFor(() => expect(asked()).toBe(1)); // its SHA-256 is no timer
    const run = await within(RESEND_MS + 10, first);
    expect(run.settled).toBe(true);
    expect(await run.outcome).toEqual({ state: 'running', reason: '', job: 7 });
    expect(asked()).toBe(2);
    lost = 100;
    const second = sequenceReport(client);
    await vi.waitFor(() => expect(asked()).toBe(3));
    const silent = await within(30_010, second);
    expect(await silent.outcome).toMatchObject({ code: 'timeout', fields: { request: v1.TYPE['menu.converge'] } });
  });

  test('a write whose reply is lost is never sent twice: it times out', async () => {
    const dev = new SplittingDevice((f, d) => d.reply(f, 0));
    const client = await connected(dev);
    dev.cuts.set(2, 4);
    vi.useFakeTimers();
    const run = await within(
      RESEND_MS + 10,
      client.call('file.mkdir', { path: '/yaffs2/xy-forever/x', sha256: new Uint8Array(32) }, { timeoutMs: 20_000 }),
    );
    expect(run.settled).toBe(false);
    await vi.advanceTimersByTimeAsync(20_000);
    expect(await run.outcome).toMatchObject({ code: 'timeout' });
    expect(dev.types().filter((t) => t === v1.TYPE['file.mkdir'])).toHaveLength(1);
  });
});

describe('read streams and pipelined writes (1.33, hello pipe)', () => {
  const FILE = Uint8Array.from({ length: 5 * v1.MAX_DATA + 1234 }, (_, i) => (i * 31 + 7) & 0xff);
  const le = (b: Uint8Array, at: number): number => new DataView(b.buffer, b.byteOffset).getUint32(at, true);
  /** A device that streams FILE (file.read_stream, file.read) and takes a streamed write into written. */
  class FileDevice extends FakeDevice {
    file: Uint8Array = FILE;
    /** Chrome on a Mac: what the tty drops of each reply. */
    tty = false;
    dropped = 0;
    written = new Uint8Array(0);
    received = 0;
    sha = new Uint8Array(0); // the one write_begin announced, which write_end answers
    cuts = new Map<number, number>(); // reply number (hello is 1) -> bytes lost at its end
    requestCuts = new Map<number, number>(); // request write number (hello is 1) -> bytes lost at its end
    private n = 0;
    private outN = 0;
    private lastWriteMs = 0;
    constructor(hello: string = PRODUCT_HELLO) {
      super((f, d) => (d as FileDevice).answer(f), hello);
    }
    override async write(data: Uint8Array): Promise<void> {
      // As the device: a frame cut short is dropped once no byte came for IDLE_RESET_MS.
      if (Date.now() - this.lastWriteMs > v1.IDLE_RESET_MS) this.parser.reset();
      this.lastWriteMs = Date.now();
      const cut = this.requestCuts.get(++this.outN) ?? 0;
      await super.write(data.subarray(0, Math.max(0, data.length - cut)));
    }
    answer(f: v1.Frame): void {
      const p = f.payload;
      if (f.type === v1.TYPE['file.read_stream'] || f.type === v1.TYPE['file.read']) {
        const numbers = p.indexOf(0) + 1; // path NUL, offset, length and (1.53) masked
        const offset = le(p, numbers),
          length = le(p, numbers + 4);
        const data = this.file.subarray(offset, offset + length);
        this.reply(f, 0, p.length === numbers + 12 && le(p, numbers + 8) === 1 ? mask(data) : data);
      } else if (f.type === v1.TYPE['file.write_begin'] || f.type === v1.TYPE['stage.begin']) {
        this.written = new Uint8Array(le(p, f.type === v1.TYPE['stage.begin'] ? 0 : p.length - 40));
        this.received = 0;
        this.sha = p.slice(-32);
        this.reply(f, 0);
      } else if (f.type === v1.TYPE['stage.end']) {
        this.reply(f, this.received === this.written.length ? 0 : v1.STATUS.state);
      } else if (f.type === v1.TYPE['file.write_data'] || f.type === v1.TYPE['stage.data']) {
        const offset = le(p, 0),
          piece = p.subarray(4);
        if (offset === this.received) {
          this.written.set(piece, offset);
          this.received += piece.length;
        } else if (offset + piece.length > this.received) return this.reply(f, v1.STATUS.range);
        this.reply(f, 0, le32(this.received));
      } else if (f.type === v1.TYPE['file.write_end'])
        if (this.received !== this.written.length) this.reply(f, v1.STATUS.state, new Uint8Array(12));
        else this.reply(f, 0, cat(le32(this.received), le32(v1.crc32(this.written)), le32(0), this.sha));
      else this.reply(f, v1.STATUS.unsupported);
    }
    override push(bytes: Uint8Array): void {
      const cut = this.cuts.get(++this.n) ?? 0;
      const sent = bytes.subarray(0, bytes.length - cut);
      const got = this.tty ? macTty(sent) : sent;
      this.dropped += sent.length - got.length;
      super.push(got);
    }
    count(type: number): number {
      return this.sent.filter((f) => f.type === type).length;
    }
  }
  const STREAM = v1.TYPE['file.read_stream'];

  test('small file reads own their bytes and still report the empty final reply', async () => {
    for (const hello of [PRODUCT_HELLO, PRODUCT_HELLO.replace('proto=' + v1.VERSION, 'proto=1.52')]) {
      const dev = new FileDevice(hello);
      const client = await connected(dev);
      for (const size of [0, 39, v1.MAX_DATA, v1.MAX_DATA + 1]) {
        dev.file = FILE.slice(0, size);
        const progress: number[] = [];
        const data = await client.readFile('/yaffs2/a', { onProgress: (n) => progress.push(n) });
        expect(progress).toEqual(size < v1.MAX_DATA ? [size] : [v1.MAX_DATA, size]);
        expect(data).toEqual(dev.file);
        expect(data.buffer.byteLength).toBe(size);
        data.fill(0);
        expect(await client.readFile('/yaffs2/a')).toEqual(FILE.slice(0, size));
      }
    }
  });

  test('a read stream: MAX_DATA pieces, pipe of them in flight, the whole file in order', async () => {
    const dev = new FileDevice();
    const client = await connected(dev);
    expect(client.info.hello.pipe).toBe(v1.MAX_PIPE);
    expect(await client.readFile('/yaffs2/a')).toEqual(FILE);
    expect(dev.mostOutstanding).toBe(v1.MAX_PIPE);
    expect(
      dev.sent.filter((f) => f.type === STREAM).every((f) => v1.decodeFileReadStreamRequest(f.payload).length === 4096),
    ).toBe(true);
    expect(dev.count(v1.TYPE['file.read'])).toBe(0);
  });

  test.each([
    ['all 0xFF', () => 0xff, 'timeout'],
    ['all 0x00', () => 0, 'whole'],
    ['quiet audio', (i: number) => (i & 1 ? (i % 7 < 3 ? 0xff : 0) : (i * 37) & 63), 'timeout'],
    ['every value', (i: number) => (i * 31 + (i >> 8) * 17) & 0xff, 'asked again'],
  ])('Chrome on a Mac, %s: masked replies (1.53) arrive whole; without: %3$s', async (_, byte, before) => {
    const file = Uint8Array.from({ length: 5 * v1.MAX_DATA + 1234 }, (_, i) => byte(i));
    vi.useFakeTimers(); // all through: a pause of a busy computer would ask for a piece again
    const read = async <T>(work: Promise<T>): Promise<T> => (await (await within(1000, work)).outcome) as T;
    const link = (to: FileDevice) => read(connected(to));
    const dev = new FileDevice();
    dev.file = file;
    dev.tty = true;
    expect(await read((await link(dev)).readFile('/yaffs2/a'))).toEqual(file);
    expect([dev.dropped, dev.count(STREAM)]).toEqual([0, 6 + 3]);
    expect(await read((await link(dev)).readRange('/yaffs2/a', 100, 1024))).toEqual(file.subarray(100, 1124));
    expect([dev.dropped, dev.count(v1.TYPE['file.read'])]).toEqual([0, 0]);
    const old = new FileDevice(PRODUCT_HELLO.replace(`proto=${v1.VERSION}`, 'proto=1.52'));
    old.file = file;
    const client = await link(old);
    expect(await read(client.readFile('/yaffs2/a'))).toEqual(file); // an older device is asked as before
    expect(old.sent.at(-1)!.payload.length).toBe('/yaffs2/a'.length + 9);
    old.tty = true;
    const run = await within(60_000, client.readFile('/yaffs2/a', { timeoutMs: 500 }));
    if (before === 'timeout') expect(await run.outcome).toMatchObject({ code: 'timeout' });
    else expect(await run.outcome).toEqual(file);
    expect(old.dropped > 0).toBe(before !== 'whole');
  });

  test('pipe=1: read_stream pieces of max_read, one at a time', async () => {
    const fallback = new FileDevice(PRODUCT_HELLO.replace(';pipe=4', ';pipe=1'));
    const client = await connected(fallback);
    expect(await client.readFile('/yaffs2/a')).toEqual(FILE);
    expect([fallback.count(STREAM), fallback.mostOutstanding]).toEqual([22, 1]);
    await client.writeFile('/yaffs2/b', FILE);
    expect(fallback.written).toEqual(FILE);
    expect([fallback.count(v1.TYPE['file.write_data']), fallback.mostOutstanding]).toEqual([22, 1]);
  });

  test('file.hash refusing a file over its limit (too_large) is no mismatch: read back and hashed here', async () => {
    const hash = v1.TYPE['file.hash'];
    class HashDevice extends FileDevice {
      status: number = v1.STATUS.too_large;
      override answer(f: v1.Frame): void {
        if (f.type === hash) this.reply(f, this.status);
        else super.answer(f);
      }
    }
    const dev = new HashDevice();
    const client = await connected(dev);
    const expected = await sha256(FILE);
    expect(await client.fileSha256('/yaffs2/big', FILE.length)).toEqual(expected);
    expect(dev.count(hash)).toBe(1);
    expect(dev.count(STREAM)).toBeGreaterThan(1);
    dev.status = v1.STATUS.not_found; // any other refusal still fails
    await expect(client.fileSha256('/yaffs2/big', FILE.length)).rejects.toMatchObject({ code: 'not_found' });
  });

  test('a reply in flight loses its tail: sent once more as soon as a later one comes, the file whole', async () => {
    const dev = new FileDevice();
    dev.cuts.set(3, 90); // hello, the first piece (sent alone), then the second piece's reply is cut
    const client = await connected(dev);
    expect(await client.readFile('/yaffs2/a')).toEqual(FILE);
    expect(dev.count(STREAM)).toBe(6 + 3 + 1); // the pieces, the three sent past the end, the resend
  });

  test('the last reply in flight loses its tail: sent once more after a short wait', async () => {
    const dev = new FileDevice();
    const client = await connected(dev);
    dev.cuts.set(8, 90); // the reply that ends the file (piece 6), the last of those in flight
    vi.useFakeTimers();
    const run = await within(RESEND_MS + 10, client.readFile('/yaffs2/a'));
    expect(run.settled).toBe(true);
    expect(await run.outcome).toEqual(FILE);
  });

  test('lost piece and lost retry: resume from the gap in smaller pieces, without repeating progress', async () => {
    const dev = new FileDevice();
    const client = await connected(dev);
    dev.cuts.set(3, 90); // second piece, with three valid later replies
    dev.cuts.set(7, 141); // retry of the second piece
    dev.cuts.set(8, 19); // first smaller reply
    const progress: number[] = [];
    vi.useFakeTimers();
    const run = await within(500, client.readFile('/yaffs2/a', { onProgress: (done) => progress.push(done) }));
    expect(run.settled).toBe(true);
    expect(await run.outcome).toEqual(FILE);
    const reads = dev.sent.filter((f) => f.type === STREAM).map((f) => v1.decodeFileReadStreamRequest(f.payload));
    expect(reads.slice(5, 8).map(({ offset, length }) => [offset, length])).toEqual([
      [4096, 4096],
      [4096, 1024],
      [4096, 1024],
    ]);
    expect(progress.slice(0, 3)).toEqual([4096, 5120, 6144]);
    expect(progress.at(-1)).toBe(FILE.length);
    expect(progress.every((n, i) => i === 0 || n > progress[i - 1]!)).toBe(true);
  });

  test('a silent stream stops retrying and gives the last attempt the requested timeout', async () => {
    const dev = new FakeDevice();
    const client = await connected(dev);
    vi.useFakeTimers();
    const run = await within(500, client.readFile('/yaffs2/a', { timeoutMs: 500 }));
    expect(run.settled).toBe(false);
    await vi.advanceTimersByTimeAsync(500);
    expect(await run.outcome).toMatchObject({ code: 'timeout' });
    expect(dev.sent.filter((f) => f.type === STREAM)).toHaveLength(5);
  });

  test('a pause longer than every short retry, then a burst that loses its last reply: asked again, the file whole', async () => {
    // What was missing arrives at once when the pause ends, and Web Serial can lose the end of such a burst: the reply
    // to the last attempt, which then waited out its whole timeout for nothing.
    const dev = new FileDevice();
    const client = await connected(dev);
    vi.useFakeTimers();
    const held: Uint8Array[] = [];
    const push = dev.push.bind(dev);
    dev.push = (bytes) => void held.push(bytes);
    const run = await within(450, client.readFile('/yaffs2/a'));
    expect(held).toHaveLength(5); // the first request and its four retries
    dev.push = push;
    held.forEach((bytes, i) => push(i === 4 ? bytes.subarray(0, 1020) : bytes));
    await vi.advanceTimersByTimeAsync(1100);
    expect(dev.sent.filter((f) => f.type === STREAM).length).toBeGreaterThan(5);
    expect(await run.outcome).toEqual(FILE);
  });

  /** Keeps back the replies of type until free(); they come then, twice, right after the next reply of that type. */
  function lateReplies(dev: FileDevice, type: number): { held: Uint8Array[]; free: () => void } {
    const held: Uint8Array[] = [];
    let silent = true;
    const push = dev.push.bind(dev);
    dev.push = (bytes) => {
      if (new v1.FrameParser().feed(bytes)[0]?.type !== (type | v1.REPLY)) return push(bytes);
      if (silent) return void held.push(bytes);
      push(bytes);
      for (const late of [...held, ...held]) push(late);
      held.length = 0;
    };
    return { held, free: () => (silent = false) };
  }

  test('late and doubled replies to requests asked again since: dropped, no byte twice or out of order', async () => {
    const dev = new FileDevice();
    const client = await connected(dev);
    const late = lateReplies(dev, STREAM);
    vi.useFakeTimers();
    const run = await within(450, client.readFile('/yaffs2/a'));
    const held = late.held.length;
    expect(held).toBe(5);
    late.free();
    await vi.advanceTimersByTimeAsync(1100);
    expect(await run.outcome).toEqual(FILE);
    expect(client.link.dropped).toBeGreaterThanOrEqual(2 * held);
  });

  test('a silent read ends when it did with one last request: the short retries, 3 s and the timeout', async () => {
    const dev = new FileDevice();
    const answer = dev.answer.bind(dev);
    dev.answer = (f) => (f.type === STREAM ? undefined : answer(f));
    const client = await connected(dev);
    vi.useFakeTimers();
    const run = await within(18_390, client.readFile('/yaffs2/a'));
    expect(run.settled).toBe(false);
    await vi.advanceTimersByTimeAsync(20);
    expect(await run.outcome).toMatchObject({ code: 'timeout' });
    expect(dev.count(STREAM)).toBeLessThan(10);
  });

  test('one reply that takes 14 s: the reply to an earlier copy counts, no other needed', async () => {
    const dev = new FileDevice();
    const client = await connected(dev);
    const reply = dev.reply.bind(dev);
    let lone = 0;
    dev.reply = (f, status, fields) => {
      if (f.type === STREAM && le(f.payload, f.payload.length - 4) === v1.MAX_READ && lone++ < 9)
        return lone === 1 ? reply(f, status, fields, 14_000) : undefined;
      reply(f, status, fields, lone ? 0 : 200); // the first 4 KiB request's comes too late as well
    };
    vi.useFakeTimers();
    const run = await within(15_000, client.readFile('/yaffs2/a'));
    expect(run.settled).toBe(true);
    expect(await run.outcome).toEqual(FILE);
  });

  test.each(['file.write_data', 'stage.data'] as const)(
    '%s: a long silence, then late and doubled replies: the piece asked again until one comes, the file whole',
    async (name) => {
      const dev = new FileDevice();
      const client = await connected(dev);
      const late = lateReplies(dev, v1.TYPE[name]);
      const progress: number[] = [];
      const onProgress = (done: number): void => void progress.push(done);
      vi.useFakeTimers({ toFake: ['setTimeout', 'clearTimeout', 'Date'] });
      const stage = name === 'stage.data';
      const work: Promise<unknown> = stage
        ? client.stage(FILE, { onProgress })
        : client.writeFile('/yaffs2/b', FILE, { onProgress });
      await begun(dev, v1.TYPE[stage ? 'stage.begin' : 'file.write_begin']);
      const run = await within(3000, work); // past the short retries and one longer one, all without a reply
      const held = late.held.length;
      expect([run.settled, progress]).toEqual([false, []]);
      expect(held).toBeGreaterThan(4 + 1 + 4); // those in flight, the resend, four alone
      late.free();
      await vi.advanceTimersByTimeAsync(2100);
      expect(await run.outcome).not.toBeInstanceOf(Error);
      expect(dev.written).toEqual(FILE);
      expect(progress[0]).toBe(4 * v1.MAX_DATA); // what the device had already
      expect(progress.at(-1)).toBe(FILE.length);
      expect(progress.every((n, i) => i === 0 || n > progress[i - 1]!)).toBe(true);
      expect(client.link.dropped).toBeGreaterThanOrEqual(2 * held);
    },
  );

  test('cancelling a resumed read stops further attempts', async () => {
    const dev = new FakeDevice();
    const client = await connected(dev);
    const controller = new AbortController();
    vi.useFakeTimers();
    const run = await within(150, client.readFile('/yaffs2/a', { signal: controller.signal }));
    controller.abort();
    expect(await run.outcome).toMatchObject({ code: 'aborted' });
    expect(dev.sent.filter((f) => f.type === STREAM)).toHaveLength(2);
  });

  test('a pipelined write: MAX_DATA pieces in flight; a lost reply is sent again and the device keeps its bytes', async () => {
    const dev = new FileDevice();
    const client = await connected(dev);
    dev.cuts.set(4, 6); // after hello and write_begin: the second piece's reply
    const progress: number[] = [];
    expect(await client.writeFile('/yaffs2/b', FILE, { onProgress: (done) => progress.push(done) })).toMatchObject({
      written: FILE.length,
    });
    expect(dev.written).toEqual(FILE);
    expect(progress).toEqual([4096, 8192, 12288, 16384, 20480, FILE.length]);
    expect(dev.count(v1.TYPE['file.write_data'])).toBe(6 + 1);
    expect(dev.mostOutstanding).toBe(v1.MAX_PIPE);
  });

  test('a request beside a transfer is answered in the middle of it, in its turn without one, and never blocks', async () => {
    const dev = new FileDevice();
    const base = dev.answer.bind(dev);
    let silent = false;
    dev.answer = (f) =>
      f.type !== v1.TYPE['battery.get'] ? base(f) : silent ? undefined : dev.reply(f, 0, new Uint8Array(36));
    const client = await connected(dev);
    const beside = (timeoutMs = 1000) => client.call('battery.get', { version: 1 }, { beside: true, timeoutMs });
    const at: number[] = [],
      long = new Uint8Array(20 * v1.MAX_DATA);
    await client.writeFile('/yaffs2/b', long, {
      onProgress: (done) => done === 4096 && void beside().then(() => at.push(dev.received)),
    });
    expect(dev.written).toEqual(long);
    expect(at).toHaveLength(1);
    expect(at[0]).toBeLessThan(long.length);
    await Promise.all([client.status(), beside(), beside()]);
    silent = true;
    await expect(beside(20)).rejects.toMatchObject({ code: 'timeout' });
    const cancel = new AbortController();
    const cancelled = client.call('battery.get', { version: 1 }, { beside: true, signal: cancel.signal });
    cancel.abort();
    await expect(cancelled).rejects.toMatchObject({ code: 'aborted' });
    await client.status(); // the next request goes
    const gone = beside();
    dev.end();
    await expect(gone).rejects.toMatchObject({ code: 'disconnected' });
  });

  test('a request beside a transfer that comes while the OP-XY checks the file waits, and its own time has not begun', async () => {
    const dev = new FileDevice();
    const base = dev.answer.bind(dev);
    let checked: (() => void) | undefined;
    dev.answer = (f) => {
      if (f.type === v1.TYPE['file.write_end']) checked = () => base(f);
      else if (f.type === v1.TYPE['battery.get']) dev.reply(f, 0, new Uint8Array(36));
      else base(f);
    };
    const client = await connected(dev);
    const written = client.writeFile('/yaffs2/b', FILE);
    while (!dev.count(v1.TYPE['file.write_end'])) await new Promise((resolve) => setTimeout(resolve));
    // The OP-XY reads nothing until the check has ended: sent now, it would time out.
    const asked = client.call('battery.get', { version: 1 }, { beside: true, timeoutMs: 20 });
    asked.catch(() => undefined);
    await new Promise((resolve) => setTimeout(resolve, 60));
    expect(dev.count(v1.TYPE['battery.get'])).toBe(0);
    checked!();
    await Promise.all([written, asked]);
  });

  test('a request beside a transfer waits for the write under way: a port takes one writer', async () => {
    const dev = new FileDevice();
    const base = dev.answer.bind(dev),
      write = dev.write.bind(dev);
    dev.answer = (f) => (f.type === v1.TYPE['battery.get'] ? dev.reply(f, 0, new Uint8Array(36)) : base(f));
    let writes = false;
    dev.write = async (data) => {
      if (writes) throw new TypeError('Cannot lock a stream that is already locked');
      writes = true;
      await new Promise((resolve) => setTimeout(resolve));
      writes = false;
      await write(data);
    };
    const client = await connected(dev);
    const beside = () => client.call('battery.get', { version: 1 }, { beside: true });
    const asked: Promise<unknown>[] = [];
    const sent = client.writeFile('/yaffs2/b', FILE, { onProgress: () => void asked.push(beside(), beside()) });
    asked.push(beside()); // waits for its turn, and goes as the pieces start
    await sent;
    await Promise.all(asked);
    expect(dev.written).toEqual(FILE);
  });

  test('a request in its turn whose reply comes before its write returns does not hold up the next', async () => {
    const dev = new FileDevice();
    const client = await connected(dev);
    dev.answer = (f) => dev.push(v1.encodeFrame(f.type | v1.REPLY, f.seq, new Uint8Array(40)));
    const ask = () => client.call('battery.get', { version: 1 }, { beside: true, timeoutMs: 500 });
    await ask();
    await ask();
  });

  test('staging: MAX_DATA pieces, pipe of them in flight', async () => {
    const dev = new FileDevice();
    const client = await connected(dev);
    await client.stage(FILE);
    expect(dev.written).toEqual(FILE);
    expect([dev.count(v1.TYPE['stage.data']), dev.mostOutstanding]).toEqual([6, v1.MAX_PIPE]);
  });

  test('a write_end reply without the SHA-256 is an error', async () => {
    const dev = new FileDevice();
    const base = dev.answer.bind(dev);
    dev.answer = (f) => {
      if (f.type === v1.TYPE['file.write_end']) dev.sha = new Uint8Array(0);
      base(f);
    };
    const client = await connected(dev);
    await expect(client.writeFile('/yaffs2/b', FILE)).rejects.toMatchObject({
      code: 'sha',
      command: 'file.write_end',
      message: expect.stringMatching(/SHA-256 is missing$/),
    });
  });

  test('a piece the device refuses stops the write: the error, no write_end', async () => {
    const dev = new FileDevice();
    const client = await connected(dev);
    const answer = dev.answer.bind(dev);
    dev.answer = (f) =>
      f.type === v1.TYPE['file.write_data'] && le(f.payload, 0) === 8192 ? dev.reply(f, v1.STATUS.storage) : answer(f);
    await expect(client.writeFile('/yaffs2/b', FILE)).rejects.toMatchObject({ code: 'storage' });
    expect(dev.count(v1.TYPE['file.write_end'])).toBe(0);
  });

  const WRITE_DATA = v1.TYPE['file.write_data'];
  const offsets = (dev: FileDevice): [number, number][] =>
    dev.sent.filter((f) => f.type === WRITE_DATA).map((f) => [le(f.payload, 0), f.payload.length - 4]);
  /** Until the write's first request is out: its SHA-256 (WebCrypto) runs outside the fake clock. */
  const begun = async (dev: FileDevice, type: number): Promise<void> => {
    while (!dev.count(type)) await new Promise((r) => setImmediate(r));
  };

  test('a piece cut on the way: the later ones answer range; resumes at the gap in 1 KiB pieces', async () => {
    const dev = new FileDevice();
    const client = await connected(dev);
    dev.requestCuts.set(4, 12); // after hello and write_begin: the second piece loses its last 12 bytes
    const progress: number[] = [];
    expect(await client.writeFile('/yaffs2/b', FILE, { onProgress: (done) => progress.push(done) })).toMatchObject({
      written: FILE.length,
      readbackCrc: v1.crc32(FILE),
    });
    expect(dev.parser.badCrc).toBe(1);
    expect(dev.written).toEqual(FILE);
    // the lost piece sent once more as the later replies came, then one 1 KiB piece alone where range stopped it
    const sent = offsets(dev);
    const alone = sent.findIndex(([, n]) => n === v1.PUT_CHUNK);
    expect(sent[alone]).toEqual([8192, v1.PUT_CHUNK]);
    expect(sent.slice(alone).every(([, n]) => n <= v1.PUT_CHUNK)).toBe(true);
    expect(progress.slice(0, 3)).toEqual([4096, 8192, 9216]);
    expect(progress.at(-1)).toBe(FILE.length);
    expect(progress.every((n, i) => i === 0 || n > progress[i - 1]!)).toBe(true);
  });

  test('losses in 1 KiB pieces and a lost lone piece: each resumes, staging too', async () => {
    const dev = new FileDevice();
    const client = await connected(dev);
    dev.requestCuts.set(4, 12); // a 4 KiB piece: range on the later ones
    dev.requestCuts.set(13, 12); // a 1 KiB piece in flight: range again
    dev.requestCuts.set(20, 20); // the 1 KiB piece sent alone after it: no reply, resent after the wait
    const progress: number[] = [];
    vi.useFakeTimers({ toFake: ['setTimeout', 'clearTimeout', 'Date'] });
    const work = client.stage(FILE, { onProgress: (done) => progress.push(done) });
    await begun(dev, v1.TYPE['stage.begin']);
    const run = await within(2000, work);
    expect(run.settled).toBe(true);
    expect(await run.outcome).toMatchObject({ size: FILE.length, crc32: v1.crc32(FILE) });
    expect(dev.parser.badCrc).toBeGreaterThanOrEqual(2);
    expect(dev.written).toEqual(FILE);
    expect(progress.at(-1)).toBe(FILE.length);
    expect(progress.every((n, i) => i === 0 || n > progress[i - 1]!)).toBe(true);
  });

  test('a stalled write resumes at what the device has: no byte sent past it twice', async () => {
    const dev = new FileDevice();
    const client = await connected(dev);
    dev.cuts.set(8, 6); // the last piece's reply (hello, write_begin, then six pieces), and its resend's
    dev.cuts.set(9, 6);
    const progress: number[] = [];
    vi.useFakeTimers({ toFake: ['setTimeout', 'clearTimeout', 'Date'] });
    const work = client.writeFile('/yaffs2/b', FILE, { onProgress: (done) => progress.push(done) });
    await begun(dev, v1.TYPE['file.write_begin']);
    const run = await within(2000, work);
    expect(run.settled).toBe(true);
    expect(await run.outcome).toMatchObject({ written: FILE.length });
    expect(dev.written).toEqual(FILE);
    // the 1 KiB piece alone at the gap is a resend inside what the device has: its count ends the write
    expect(offsets(dev).at(-1)).toEqual([5 * v1.MAX_DATA, v1.PUT_CHUNK]);
    expect(progress).toEqual([4096, 8192, 12288, 16384, 20480, FILE.length]);
  });

  test('a silent write stops after bounded tries, the last with the requested timeout; no write_end', async () => {
    const dev = new FileDevice();
    const answer = dev.answer.bind(dev);
    dev.answer = (f) => (f.type === WRITE_DATA ? undefined : answer(f));
    const client = await connected(dev);
    vi.useFakeTimers({ toFake: ['setTimeout', 'clearTimeout', 'Date'] });
    const work = client.writeFile('/yaffs2/b', FILE, { timeoutMs: 900 });
    await begun(dev, v1.TYPE['file.write_begin']);
    const run = await within(1800, work);
    expect(run.settled).toBe(false);
    await vi.advanceTimersByTimeAsync(1000);
    expect(await run.outcome).toMatchObject({ code: 'timeout' });
    expect(offsets(dev).slice(4)).toEqual([[0, 4096], ...Array(4).fill([0, v1.PUT_CHUNK])]); // the resend, 4 alone
    expect(dev.count(v1.TYPE['file.write_end'])).toBe(0);
  });

  const HASH = v1.TYPE['file.hash'],
    END = v1.TYPE['file.write_end'];
  /** A FileDevice that answers file.hash with FILE's hash, through answer(f, n): n counts that type's requests. */
  async function checkDevice(answer: (f: v1.Frame, n: number, dev: FileDevice) => boolean): Promise<FileDevice> {
    const digest = await sha256(FILE);
    const dev = new FileDevice();
    const base = dev.answer.bind(dev);
    dev.answer = (f) => {
      if (answer(f, dev.count(f.type), dev)) return;
      if (f.type === HASH) dev.reply(f, 0, cat(le32(FILE.length), digest));
      else base(f);
    };
    return dev;
  }

  test('a check whose reply is lost (file.write_end, file.hash) is asked once more after checkWaitMs', async () => {
    const wait = checkWaitMs(FILE.length);
    expect(checkWaitMs(226_000_000)).toBeLessThan(3 * 60_000); // a 226 MB pack, hashed in 46 s on a device
    const dev = await checkDevice((f, n) => (f.type === HASH || f.type === END) && n === 1); // the first: no reply
    const client = await connected(dev);
    vi.useFakeTimers({ toFake: ['setTimeout', 'clearTimeout', 'Date'] });
    const write = client.writeFile('/yaffs2/b', FILE);
    await begun(dev, v1.TYPE['file.write_begin']);
    let run = await within(wait - 100, write);
    expect([run.settled, dev.count(END)]).toEqual([false, 1]);
    await vi.advanceTimersByTimeAsync(200);
    expect(await run.outcome).toMatchObject({ written: FILE.length, readbackCrc: v1.crc32(FILE) });
    expect(dev.count(END)).toBe(2);

    run = await within(wait - 100, client.fileSha256('/yaffs2/b', FILE.length));
    expect([run.settled, dev.count(HASH)]).toEqual([false, 1]);
    await vi.advanceTimersByTimeAsync(200);
    expect(await run.outcome).toEqual(await sha256(FILE));
    expect(dev.count(HASH)).toBe(2);
  });

  test('a hash slower than the wait: the second file.hash, busy while the first runs, is sent until it hashes', async () => {
    const wait = checkWaitMs(FILE.length);
    const dev = await checkDevice((f, n, d) => {
      if (f.type !== HASH || n > 3) return false;
      // the first ends past the wait (its late reply has the old seq: dropped); meanwhile the next ones are busy
      if (n === 1) d.reply(f, 0, cat(le32(FILE.length), new Uint8Array(32)), wait + 500);
      else d.reply(f, v1.STATUS.busy);
      return true;
    });
    const client = await connected(dev);
    vi.useFakeTimers({ toFake: ['setTimeout', 'clearTimeout', 'Date'] });
    const run = await within(wait + 2_100, client.fileSha256('/yaffs2/b', FILE.length));
    expect(run.settled).toBe(true);
    expect(await run.outcome).toEqual(await sha256(FILE));
    expect(dev.count(HASH)).toBe(4); // the first, two answered busy, the one that hashed
    expect(client.link.dropped).toBe(1);
  });

  test('a check that never answers fails after the second try with a plain error', async () => {
    const dev = await checkDevice((f) => f.type === HASH || f.type === END);
    const client = await connected(dev);
    vi.useFakeTimers({ toFake: ['setTimeout', 'clearTimeout', 'Date'] });
    const wait = checkWaitMs(FILE.length);
    let run = await within(2 * wait + 10, client.fileSha256('/yaffs2/b', FILE.length));
    expect(await run.outcome).toMatchObject({
      code: 'timeout',
      command: 'file.hash',
      message: expect.stringMatching(/did not finish checking the file \(asked twice/),
    });
    const write = client.writeFile('/yaffs2/b', FILE);
    await begun(dev, v1.TYPE['file.write_begin']);
    run = await within(2 * wait + 10, write);
    expect(await run.outcome).toMatchObject({
      code: 'timeout',
      command: 'file.write_end',
      message: expect.stringMatching(/did not confirm its check of the file \(asked twice, \d+ s each\): no answer$/),
    });
    expect([dev.count(HASH), dev.count(END)]).toEqual([2, 2]);
  });

  test('cancelling a resumed write stops further tries', async () => {
    const dev = new FileDevice();
    const answer = dev.answer.bind(dev);
    dev.answer = (f) => (f.type === WRITE_DATA ? undefined : answer(f));
    const client = await connected(dev);
    const controller = new AbortController();
    vi.useFakeTimers({ toFake: ['setTimeout', 'clearTimeout', 'Date'] });
    const work = client.writeFile('/yaffs2/b', FILE, { signal: controller.signal });
    await begun(dev, v1.TYPE['file.write_begin']);
    const run = await within(800, work);
    const tries = dev.count(WRITE_DATA);
    controller.abort();
    expect(await run.outcome).toMatchObject({ code: 'aborted' });
    await vi.advanceTimersByTimeAsync(2000);
    expect(dev.count(WRITE_DATA)).toBe(tries);
    expect(dev.count(v1.TYPE['file.write_end'])).toBe(0);
  });

  test('other refusals while resuming, and range on the lone piece, stop the write: no write_end', async () => {
    // a piece lost on the way, then storage for a later one: storage, never retried as range
    const full = new FileDevice();
    const fullClient = await connected(full);
    full.requestCuts.set(3, 12);
    const fullAnswer = full.answer.bind(full);
    full.answer = (f) =>
      f.type === WRITE_DATA && le(f.payload, 0) === 4096 ? full.reply(f, v1.STATUS.storage) : fullAnswer(f);
    await expect(fullClient.writeFile('/yaffs2/b', FILE)).rejects.toMatchObject({ code: 'storage' });
    expect(full.count(v1.TYPE['file.write_end'])).toBe(0);

    // range for every piece: the pipeline's, then the lone piece's, which is final
    const broken = new FileDevice();
    const brokenClient = await connected(broken);
    broken.answer = (f) =>
      f.type === WRITE_DATA ? broken.reply(f, v1.STATUS.range) : FileDevice.prototype.answer.call(broken, f);
    await expect(brokenClient.writeFile('/yaffs2/b', FILE)).rejects.toMatchObject({ code: 'range' });
    expect(offsets(broken).at(-1)).toEqual([0, v1.PUT_CHUNK]);
    expect(broken.count(v1.TYPE['file.write_end'])).toBe(0);
  });
});

describe('helpers', () => {
  test('sha256 hashes the selected bytes as they were at the call', async () => {
    for (const storage of [
      new Uint8Array(8),
      Buffer.alloc(8),
      new Uint8Array(new SharedArrayBuffer(8)),
      // The ES2022 declarations lack the second ArrayBuffer constructor argument.
      new Uint8Array(Reflect.construct(ArrayBuffer, [8, { maxByteLength: 16 }])),
    ]) {
      storage.set([7, 0, 1, 255, 3, 4, 5, 6]);
      const view = storage.subarray(1, 6);
      const expected = createHash('sha256').update(view).digest('hex');
      const pending = sha256(view);
      storage.fill(0);
      expect(hex(await pending)).toBe(expected);
      expect(hex(await sha256(view.subarray(2, 2)))).toBe(createHash('sha256').digest('hex'));
    }
  });

  test('byte comparisons and lowercase hex use only the selected range', () => {
    const bytes = Uint8Array.of(1, 0, 10, 255, 2).subarray(1, 4);
    expect(hex(bytes)).toBe('000aff');
    expect(sameBytes(bytes, Uint8Array.of(0, 10, 255))).toBe(true);
    expect(sameBytes(bytes, Uint8Array.of(0, 10, 254))).toBe(false);
    expect(sameBytes(bytes, bytes.subarray(0, 2))).toBe(false);
    expect(sameBytes(bytes.subarray(0, 0), new Uint8Array())).toBe(true);
  });

  test('decodeScreen: columns right to left, RGB565 to RGBA', () => {
    const raw = new Uint8Array(SCREEN.bytes);
    const at = ((SCREEN.width - 1 - 3) * SCREEN.stride + 5) * 2; // pixel x 3, y 5
    raw[at] = 0x04;
    raw[at + 1] = 0x21; // 0x2104
    const { width, height, rgba } = decodeScreen(raw);
    const o = (5 * width + 3) * 4;
    expect([width, height]).toEqual([480, 216]);
    expect([...rgba.subarray(o, o + 4)]).toEqual([33, 32, 33, 255]);
    expect([...rgba.subarray(0, 4)]).toEqual([0, 0, 0, 255]);
  });

  test('parseSlot: the CRC field guards the state file', () => {
    const body = new TextEncoder().encode(
      '{"schema":"xy-forever.state","schema_version":1,"default":"opxy-121","seq":3',
    );
    const slot = cat(body, new TextEncoder().encode(`,"crc32":"${v1.crc32(body).toString(16).padStart(8, '0')}"}\n`));
    expect(parseSlot(slot)).toEqual({ seq: 3, fields: { default: 'opxy-121', seq: '3' } });
    slot[body.indexOf(0x6f)] = 0x4f; // one byte of opxy-121
    expect(parseSlot(slot)).toBeNull();
  });
});

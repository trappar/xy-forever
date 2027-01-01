// The call layer for apps: connect (hello), the protocol check (an OP-XY before OLDEST_PROTOCOL is `outdated`: only its
// update is sent), the cmds check before every command, typed commands with per-command timeouts, status codes as XyfError, cancellation by
// AbortSignal, chunked transfers with progress, reconnect after a restart. Behaviour follows the
// Python host tool (xyf-host) and docs/PROTOCOL.md.
import { depthRefusal, foldersBelow } from './depth.ts';
import { XyfError, isXyfError, statusError } from './errors.ts';
import { Link } from './link.ts';
import { MASKED_SINCE, unmask } from './mask.ts';
import type { Trace } from './link.ts';
import type { Opener, Transport } from './transport.ts';
import { XYF_ROOT } from './paths.ts';
import { readLibraryEntry } from './package-records.ts';
import { STATE_SCHEMA, parseRecord } from './native-json.ts';
import { SCREEN } from './screen.ts';
import { sendPieces, writeStream } from './stream.ts';
import { inWriteArea } from './write-area.ts';
import { RETRY_MS, type Trust } from './trust.ts';
import { fileReason } from './file-reason.ts';
import { whenFree } from './busy.ts';
import * as v1 from './v1.ts';

type Codecs = typeof v1.codecs;
/** The commands an app may send (developer commands: the `dev` entry). */
export type ProductCommand = keyof Codecs;
export type RequestOf<N extends ProductCommand> = Parameters<Codecs[N]['encodeRequest']>[0];
export type ReplyOf<N extends ProductCommand> = Extract<ReturnType<Codecs[N]['decodeReply']>, { ok: true }>['fields'];

export interface AnyCodec {
  encodeRequest(values?: unknown): Uint8Array;
  decodeReply(payload: Uint8Array): v1.Reply<Record<string, v1.Value>, Record<string, v1.Value>>;
}

export interface CallOptions {
  /** Per request; default: the command's timeout from the spec. */
  timeoutMs?: number | undefined;
  signal?: AbortSignal | undefined;
  /** RequestOptions.again (link.ts): only for a request that may run twice. */
  again?: ((copy: number) => number | undefined) | undefined;
  /** Link.beside: it goes at once, also while a transfer runs. */
  beside?: boolean | undefined;
  /** false: a file command answered `busy` for a job of the OP-XY's own throws that at once, for a caller that looks
   * again by itself. Default: it waits for the job's end (busy.ts whenFree), however many jobs follow one another. */
  awaitJobs?: boolean | undefined;
}
export interface TransferOptions extends CallOptions {
  /** After each chunk: bytes done, and the total when known. */
  onProgress?: ((done: number, total: number | null) => void) | undefined;
  /** Every byte is sent and the OP-XY now reads the stored file back to check it, with no progress until it answers
   * (about 5 MB a second: most of a minute for a 200 MB sound pack). A failed check that sends the file again reports
   * progress again. */
  onCheck?: (() => void) | undefined;
}
export interface ConnectOptions {
  /** The whole search for the device (open the port, hello every helloEveryMs); default 10 s. */
  timeoutMs?: number | undefined;
  helloEveryMs?: number | undefined;
  signal?: AbortSignal | undefined;
  trace?: Trace | undefined;
}

export interface DeviceInfo {
  readonly hello: v1.Hello;
  /** Protocol version, `1.N`. */
  readonly proto: string;
  /** Release version and image (8 hex digits or `unknown`). */
  readonly version: string | null;
  readonly image: string | null;
  readonly mode: string | null;
  /** From hello: payload (largest payload), read (largest ranged read), stage (largest staged image). */
  readonly limits: { readonly payload: number; readonly read: number; readonly stage: number };
  /** The build answers developer commands. */
  readonly dev: boolean;
  /** Ask before USB control is on, and its question's state on this connection (else null). */
  readonly ask: boolean;
  readonly trust: Trust | null;
  /** False when USB mode on the OP-XY is MTP (hello serial=off): every command but hello is refused. */
  readonly serial: boolean;
  /** The OP-XY's XY Forever speaks a protocol before OLDEST_PROTOCOL: only the commands of its update (UPDATE_COMMANDS)
   * are sent; any other throws XyfError `update_required`. */
  readonly outdated: boolean;
}

/**
 * The oldest protocol this client manages a device on: XY Forever 0.5.0's, the pinned release, as for xyf. Raise it only together with a pinned release that speaks the
 * new floor (the website installs and updates to that release; a web test holds it to web/src/install/release.json's
 * `protocol`): a device below it gets its update alone. A command added later is found through hello's `cmds`, never
 * by a version.
 */
export const OLDEST_PROTOCOL = '1.48';

/** What an outdated OP-XY is still sent: hello and the update (stage the new build, install it, restart). Every one is
 * in protocol 1.0. */
export const UPDATE_COMMANDS: ReadonlySet<string> = new Set([
  'hello',
  'stage.begin',
  'stage.data',
  'stage.end',
  'boot.install',
  'device.reboot',
]);

/** A folder entry (file.list): the name decoded as UTF-8 (nameBytes: as the device sent it); size 0 for a folder. */
export interface DirEntry {
  readonly name: string;
  readonly nameBytes: Uint8Array;
  readonly kind: EntryKind;
  readonly size: number;
}
export type EntryKind = 'file' | 'folder' | 'other';
const KINDS: readonly EntryKind[] = ['file', 'folder', 'other'];

/** file.copy: the host waits the command's timeout plus 1 s per this many bytes (xyf_dev/host/xyf_host.py COPY_RATE). */
const COPY_RATE = 10_000;

type ChangeCommand = 'file.write_staged' | 'file.delete' | 'file.rmdir' | 'file.mkdir' | 'file.rename' | 'file.copy';
type FileCommand = 'file.read' | 'file.read_stream' | 'file.hash' | 'file.list' | ChangeCommand;

export interface Staged {
  readonly size: number;
  readonly crc32: number;
  readonly sha256: Uint8Array;
}

const STATE_FILES = [`${XYF_ROOT}/state-a.json`, `${XYF_ROOT}/state-b.json`] as const;

const EMPTY = new Uint8Array(0);

export function sleep(ms: number, signal?: AbortSignal): Promise<void> {
  return new Promise((resolve, reject) => {
    const timer = setTimeout(() => {
      signal?.removeEventListener('abort', stop);
      resolve();
    }, ms);
    const stop = (): void => {
      clearTimeout(timer);
      reject(new XyfError('aborted', 'cancelled', { cause: signal?.reason }));
    };
    signal?.addEventListener('abort', stop, { once: true });
  });
}

function joinRead(parts: readonly Uint8Array[], bytes: number): Uint8Array {
  // The reply decoder and unmask both return independent copies.
  if (parts.length === 1) return parts[0]!;
  const out = new Uint8Array(bytes);
  let at = 0;
  for (const p of parts) {
    out.set(p, at);
    at += p.length;
  }
  return out;
}

export async function sha256(data: Uint8Array): Promise<Uint8Array> {
  // Web Crypto snapshots the view on entry. Keep the copy for shared or resizable storage.
  const buffer = data.buffer;
  const input =
    buffer instanceof ArrayBuffer && !('resizable' in buffer && buffer.resizable)
      ? new Uint8Array(buffer, data.byteOffset, data.byteLength)
      : data.slice();
  return new Uint8Array(await globalThis.crypto.subtle.digest('SHA-256', input));
}

/** Lowercase hex of bytes. */
export function hex(bytes: Uint8Array): string {
  return v1.toHex(bytes);
}

/** @internal Compare file data and digests without making two hex strings. */
export function sameBytes(a: Uint8Array, b: Uint8Array): boolean {
  if (a.length !== b.length) return false;
  for (let i = 0; i < a.length; i++) if (a[i] !== b[i]) return false;
  return true;
}

function number(text: string | undefined, fallback: number): number {
  return text !== undefined && /^[0-9]+$/.test(text) ? parseInt(text, 10) : fallback;
}

/** Any 1.x device with a command list (an earlier minor than this client's is `outdated`); anything else is an error
 * naming what to update. */
function deviceInfo(hello: v1.Hello): DeviceInfo {
  if (hello.major !== '1') {
    throw new XyfError(
      'protocol',
      `the device speaks protocol ${hello.proto}; this client speaks 1.x: update this app`,
    );
  }
  if (hello.cmds === null) {
    throw new XyfError(
      'update_required',
      `this OP-XY runs an old XY Forever (protocol ${hello.proto}): update XY Forever to use this app`,
    );
  }
  const k = hello.keys;
  return {
    hello,
    proto: hello.proto,
    version: k['version'] ?? null,
    image: k['image'] ?? null,
    mode: k['mode'] ?? null,
    dev: k['dev'] === '1',
    ask: k['confirm'] === '1',
    trust: (k['trust'] as Trust | undefined) ?? null,
    serial: k['serial'] !== 'off',
    outdated: number(hello.proto.split('.')[1], 0) < number(OLDEST_PROTOCOL.split('.')[1], 0),
    limits: {
      payload: number(k['payload'], v1.MAX_PAYLOAD),
      read: number(k['read'], v1.MAX_READ),
      stage: number(k['stage'], v1.MAX_STAGE),
    },
  };
}

/**
 * hello's resend while searching: after a restart the menu answers about 0.2 s after its port appears and drops the
 * hellos before that, so this interval is the wait (500 ms cost about 350 ms per reconnect on the device). A late
 * extra reply has an old seq and is dropped.
 */
const HELLO_EVERY_MS = 100;

/** Opens the transport and sends hello every helloEveryMs until the device answers. */
async function handshake(open: Opener, options: ConnectOptions): Promise<[Link, DeviceInfo]> {
  const timeoutMs = options.timeoutMs ?? 10_000,
    every = options.helloEveryMs ?? HELLO_EVERY_MS,
    signal = options.signal;
  const deadline = Date.now() + timeoutMs;
  let last: unknown;
  while (Date.now() < deadline) {
    if (signal?.aborted) throw new XyfError('aborted', 'cancelled', { cause: signal.reason });
    let transport: Transport;
    try {
      transport = await open(signal);
    } catch (error) {
      if (isXyfError(error, 'aborted', 'in_use')) throw error;
      last = error; // not there yet (restarting, port not back)
      await sleep(Math.max(0, Math.min(100, deadline - Date.now())), signal);
      continue;
    }
    const link = new Link(transport, options.trace ?? null);
    try {
      while (!link.closed && Date.now() < deadline) {
        let reply: v1.HelloReply;
        try {
          reply = v1.decodeHelloReply(
            await link.request(v1.TYPE.hello, EMPTY, {
              timeoutMs: Math.max(1, Math.min(every, deadline - Date.now())),
              signal,
            }),
          );
        } catch (error) {
          if (!isXyfError(error, 'timeout', 'disconnected')) throw error;
          last = error;
          continue;
        }
        if (reply.ok) return [link, deviceInfo(v1.parseHello(reply.fields.info))];
        last = statusError('hello', reply.status);
        await sleep(every, signal);
      }
    } catch (error) {
      await link.close();
      if (error instanceof XyfError) throw error;
      throw new XyfError('protocol', `hello: unreadable reply: ${(error as Error).message}`, { cause: error });
    }
    await link.close();
  }
  throw new XyfError(
    'timeout',
    `XY Forever did not answer within ${timeoutMs} ms: is the OP-XY in the XY Forever menu?`,
    { cause: last },
  );
}

/**
 * Read-only commands sent once more when their reply does not come within RESEND_MS: on the Web Serial path
 * about one reply in 250-300 lost its tail before the page read it (the device sent it whole), and waiting the full
 * timeout for it stalled a package push. A second request of the same kind gets the same answer; the first one's late
 * reply, if any, has the old seq and is dropped. Nothing that changes the device is ever sent twice this way.
 */
const RESENT: ReadonlySet<string> = new Set([
  'diag.status',
  'file.read',
  'file.read_stream',
  'screen.read',
  'file.list',
  'job.status',
  'package.list',
  'state.get',
  'storage.space',
  'config.get',
  'battery.get',
]);
/** The first try's wait for a resent command: its replies take milliseconds (at most 36 ms seen on a device). */
export const RESEND_MS = 3_000;

/**
 * The wait for a check that reads a whole stored file on the OP-XY (file.hash, file.write_end), for size bytes: 30 s
 * (a write window's close, a yaffs checkpoint, takes up to about 17 s) plus 2 MB a second, under half the pace seen
 * on a device (226 MB hashed in 46 s, about 4.9 MB a second). These are not RESENT, as they can take long: a lost
 * reply costs this wait, then the request goes once more (fileSha256, writeStream).
 */
export function checkWaitMs(size: number): number {
  return 30_000 + Math.ceil(size / 2_000);
}
/** The pause between file.hash requests answered `busy` (an earlier hash still runs). */
const HASH_BUSY_MS = 1_000;

// Web Serial can lose the tail of a full read reply twice in a row. Resume with smaller
// pieces after a short wait. Bound the retries without progress, even on a silent port.
const READ_RETRY_MS = 100;
const READ_RESUMES = 4;
// After those the request is still sent again, in twice the time each, until the timeout is over: after a pause longer
// than the retries, the replies owed come in one burst, and Web Serial can lose the end of that too. A reply to any
// copy counts, so a slow one is not asked for in vain.
const READ_AGAIN_MS = 1_000;
const readAgain = (copy: number): number =>
  copy < READ_RESUMES - 1 ? READ_RETRY_MS : READ_AGAIN_MS * 2 ** (copy - READ_RESUMES + 1);

/** Sends one command after the cmds check; resolves with its ok fields, or throws XyfError. */
export async function invoke(
  client: Client,
  command: v1.Command,
  codec: AnyCodec,
  request: unknown,
  options: CallOptions = {},
): Promise<Record<string, v1.Value>> {
  if (client.info.outdated && !UPDATE_COMMANDS.has(command.name)) {
    throw new XyfError(
      'update_required',
      `this OP-XY's XY Forever (${client.info.version ?? 'old'}, protocol ${client.info.proto}) is older than ` +
        `this app manages (protocol ${OLDEST_PROTOCOL}): update XY Forever`,
      { command: command.name },
    );
  }
  if (command.name !== 'hello' && !client.info.hello.answers(command.type)) {
    throw new XyfError(
      'update_required',
      `this OP-XY's XY Forever (${client.info.version ?? 'old'}) does not answer ` +
        `${command.name}: update XY Forever`,
      { command: command.name },
    );
  }
  const payload = codec.encodeRequest(request); // a bad argument throws TypeError/RangeError
  let decoded: ReturnType<AnyCodec['decodeReply']>,
    asking = false;
  try {
    for (;;) {
      // trust.ts: sent again while the device asks, or has not read its settings yet
      const reply = await requestOnce(client.link, command, payload, options);
      try {
        decoded = codec.decodeReply(reply);
      } catch (error) {
        throw new XyfError('protocol', `${command.name}: unreadable reply: ${(error as Error).message}`, {
          command: command.name,
          cause: error,
        });
      }
      if (decoded.ok || command.name === 'hello') break;
      if (decoded.status === v1.STATUS.not_ready) {
        await client.pause(RETRY_MS, options.signal); // the device's clock: its storage start runs on
        continue;
      }
      if (decoded.status !== v1.STATUS.waiting) break;
      if (!asking) client.asking((asking = true));
      await sleep(RETRY_MS, options.signal);
    }
  } finally {
    if (asking) client.asking(false);
  }
  if (!decoded.ok) throw statusError(command.name, decoded.status, decoded.fields);
  return decoded.fields;
}

/** One request; a read-only one sent once more when its first reply does not come in RESEND_MS (RESENT). */
async function requestOnce(
  link: Link,
  command: v1.Command,
  payload: Uint8Array,
  options: CallOptions,
): Promise<Uint8Array> {
  const timeoutMs = options.timeoutMs ?? command.timeoutMs;
  if (options.beside) return link.beside(command.type, payload, { timeoutMs, signal: options.signal });
  if (options.again) return link.request(command.type, payload, { ...options, timeoutMs });
  if (RESENT.has(command.name) && timeoutMs > RESEND_MS) {
    try {
      return await link.request(command.type, payload, { timeoutMs: RESEND_MS, signal: options.signal });
    } catch (error) {
      if (!isXyfError(error, 'timeout')) throw error;
    }
  }
  return link.request(command.type, payload, { timeoutMs, signal: options.signal });
}

/** boot.install's progress: sectors written by the boot-partition writer, then read back and compared. */
export interface InstallProgress {
  readonly phase: 'written' | 'read back';
  readonly done: number;
  readonly total: number;
}

export class Client {
  private current: Link;
  private infoNow: DeviceInfo;
  private readonly open: Opener;
  private readonly options: ConnectOptions;
  private readonly logListeners = new Set<(event: v1.LogEvent) => void>();
  private readonly progressListeners = new Set<(event: InstallProgress) => void>();
  private readonly askListeners = new Set<(asking: boolean) => void>();

  /** Finds the device and says hello; throws XyfError `update_required` for a device without a command list. */
  static async connect(open: Opener, options: ConnectOptions = {}): Promise<Client> {
    const [link, info] = await handshake(open, options);
    return new Client(open, options, link, info);
  }

  private constructor(open: Opener, options: ConnectOptions, link: Link, info: DeviceInfo) {
    this.open = open;
    this.options = options;
    this.current = link;
    this.infoNow = info;
    this.attach(link);
  }

  get info(): DeviceInfo {
    return this.infoNow;
  }
  get link(): Link {
    return this.current;
  }
  get connected(): boolean {
    return !this.current.closed;
  }

  /** A pause between polls: ms of the device's time (the transport's pause, the simulator's clock), else of wall
   * time. Rejects with XyfError `aborted` when signal fires first. */
  async pause(ms: number, signal?: AbortSignal): Promise<void> {
    const transport = this.current.transport;
    if (!transport.pause) return sleep(ms, signal);
    if (signal?.aborted) throw new XyfError('aborted', 'cancelled', { cause: signal.reason });
    await transport.pause(ms);
  }

  /** log events (install progress lines); returns the unsubscribe function. */
  onLog(listener: (event: v1.LogEvent) => void): () => void {
    this.logListeners.add(listener);
    return () => this.logListeners.delete(listener);
  }

  /** Progress events (boot.install and boot.uninstall: sectors written, then read back); returns the
   * unsubscribe function. */
  onProgress(listener: (event: InstallProgress) => void): () => void {
    this.progressListeners.add(listener);
    return () => this.progressListeners.delete(listener);
  }

  /**
   * The device asks "Let this computer control your OP-XY?" (true: show ASK_TEXT, the call waits for the
   * answer and sends again) or no longer does for that call (false); returns the unsubscribe function.
   */
  onAsk(listener: (asking: boolean) => void): () => void {
    this.askListeners.add(listener);
    return () => this.askListeners.delete(listener);
  }

  /** @internal invoke's news for onAsk listeners. */
  asking(on: boolean): void {
    for (const listener of this.askListeners) listener(on);
  }

  /** After a restart: waits up to goneMs for the old link to drop, then finds the device again. */
  async reconnect(options: ConnectOptions & { goneMs?: number } = {}): Promise<DeviceInfo> {
    if (!this.current.closed) await this.current.waitClosed(options.goneMs ?? 0);
    await this.current.close();
    const [link, info] = await handshake(this.open, { ...this.options, ...options });
    this.current = link;
    this.infoNow = info;
    this.attach(link);
    return info;
  }

  close(): Promise<void> {
    return this.current.close();
  }

  /** Any product command by name, typed from the spec. */
  async call<N extends ProductCommand>(name: N, request: RequestOf<N>, options: CallOptions = {}): Promise<ReplyOf<N>> {
    return (await invoke(
      this,
      v1.COMMANDS[name],
      v1.codecs[name] as unknown as AnyCodec,
      request,
      options,
    )) as ReplyOf<N>;
  }

  /** hello again: a liveness check that also refreshes info. */
  async status(options: CallOptions = {}): Promise<DeviceInfo> {
    this.infoNow = deviceInfo(v1.parseHello((await this.call('hello', undefined, options)).info));
    return this.infoNow;
  }

  /** One ranged read: up to length (at most info.limits.read) bytes from offset; fewer at the end. */
  async readRange(path: string, offset: number, length: number, options: CallOptions = {}): Promise<Uint8Array> {
    if (!this.masked) return (await this.fileCall('file.read', { path, offset, length }, path, options)).data;
    return unmask((await this.fileCall('file.read_stream', { path, offset, length, masked: 1 }, path, options)).data);
  }

  /** Whether file bytes can come without a 0xFF (mask.ts); older devices send them as they are. */
  private get masked(): boolean {
    const { hello, proto } = this.infoNow;
    return hello.answers(v1.COMMANDS['file.read_stream'].type) && number(proto.split('.')[1], 0) >= MASKED_SINCE;
  }

  /**
   * A whole file of any size, until a short piece: a read stream (file.read_stream: the file kept open on the device, up
   * to MAX_DATA bytes per piece with hello `pipe` of them in flight).
   */
  async readFile(path: string, options: TransferOptions = {}): Promise<Uint8Array> {
    const depth = this.infoNow.hello.pipe;
    const command = v1.COMMANDS['file.read_stream'];
    const codec = v1.codecs['file.read_stream'];
    const masked = this.masked;
    const ask = (offset: number) => ({ path, offset, length: step, ...(masked && { masked: 1 }) });
    const parts: Uint8Array[] = [];
    let done = 0;
    let step = depth > 1 ? v1.MAX_DATA : this.infoNow.limits.read;
    const timeout = options.timeoutMs ?? command.timeoutMs;
    const wait = Math.min(READ_RETRY_MS, timeout);
    // The short retries, then as long as a request of its own waits (requestOnce: RESEND_MS, then the timeout).
    const patience = (READ_RESUMES - 1) * wait + (timeout > RESEND_MS ? RESEND_MS : 0) + timeout;
    let stalled = false;
    const accept = (reply: Uint8Array): boolean => {
      const data = masked ? unmask(reply) : reply;
      if (data.length) parts.push(data);
      done += data.length;
      options.onProgress?.(done, null);
      return data.length === step;
    };
    for (;;) {
      try {
        // Read one piece alone first (including the trust prompt). After a timeout, discard
        // pending replies and start at the first unconfirmed byte, with new sequence numbers.
        const first = await this.fileCall('file.read_stream', ask(done), path, {
          ...(stalled ? { timeoutMs: patience, again: readAgain } : { timeoutMs: wait }),
          signal: options.signal,
          awaitJobs: options.awaitJobs,
        });
        stalled = false;
        if (!accept(first.data)) break;
        let next = done;
        await this.link.pipeline(command.type, {
          depth,
          timeoutMs: wait,
          resendMs: wait,
          signal: options.signal,
          next: () => {
            const payload = codec.encodeRequest(ask(next));
            next += step;
            return payload;
          },
          reply: (payload) => {
            const decoded = codec.decodeReply(payload);
            if (!decoded.ok) throw statusError(command.name, decoded.status, decoded.fields);
            return accept(decoded.fields.data);
          },
        });
        break;
      } catch (error) {
        if (!isXyfError(error, 'timeout') || stalled || timeout <= wait) throw plainFileError(error, path);
        stalled = true;
        step = Math.min(step, v1.MAX_READ);
      }
    }
    return joinRead(parts, done);
  }

  /**
   * The SHA-256 of the file stored at path: hashed on the OP-XY (file.hash), so nothing comes back over USB. size: the
   * bytes expected (the device's time limit). A `too_large` file is no failure and no mismatch: it is read back and
   * hashed here.
   */
  async fileSha256(path: string, size: number, options: TransferOptions = {}): Promise<Uint8Array> {
    const call = { signal: options.signal, timeoutMs: options.timeoutMs ?? checkWaitMs(size) };
    try {
      return (await this.hashFile(path, call)).sha256;
    } catch (error) {
      if (!isXyfError(error) || error.code !== 'too_large' || error.command !== 'file.hash') throw error;
      return sha256(await this.readFile(path, options));
    }
  }

  /**
   * file.hash, asked once more when no reply comes in call.timeoutMs: the reply was lost on the way, or the hash runs
   * slow. A hash changes nothing, so the second request is safe: the device answers `busy` to it while the first one
   * still runs (waited out, at most as long again), then hashes the file again.
   */
  private async hashFile(path: string, call: { signal?: AbortSignal | undefined; timeoutMs: number }) {
    try {
      return await this.fileCall('file.hash', { path }, path, call);
    } catch (error) {
      if (!isXyfError(error, 'timeout')) throw error;
    }
    for (let waited = 0; ; waited += HASH_BUSY_MS) {
      try {
        return await this.call('file.hash', { path }, call);
      } catch (error) {
        if (isXyfError(error, 'busy') && waited < call.timeoutMs) {
          await this.pause(HASH_BUSY_MS, call.signal);
          continue;
        }
        if (isXyfError(error, 'timeout', 'busy')) {
          throw new XyfError(
            'timeout',
            `file.hash ${path}: the OP-XY did not finish checking the file (asked twice, ` +
              `${Math.round(call.timeoutMs / 1000)} s each)`,
            { command: 'file.hash', cause: error },
          );
        }
        throw plainFileError(error, path);
      }
    }
  }

  /** The raw framebuffer (SCREEN.bytes); decodeScreen() turns it into pixels. */
  async screenshot(options: TransferOptions = {}): Promise<Uint8Array> {
    const out = new Uint8Array(SCREEN.bytes);
    for (let done = 0; done < SCREEN.bytes;) {
      const { pixels } = await this.call('screen.read', { offset: done }, options);
      if (pixels.length === 0)
        throw new XyfError('protocol', `screen.read at ${done}: no data`, { command: 'screen.read' });
      out.set(pixels.subarray(0, SCREEN.bytes - done), done);
      done += pixels.length;
      options.onProgress?.(Math.min(done, SCREEN.bytes), SCREEN.bytes);
    }
    return out;
  }

  /** Stages data in the device's RAM (stage.begin, stage.data in chunks, stage.end); a `busy` at the start is waited
   * out (waited), and one at the end: work that waited for the whole image may begin before stage.end. */
  async stage(data: Uint8Array, options: TransferOptions = {}): Promise<Staged> {
    const limit = this.infoNow.limits.stage;
    if (data.length === 0 || data.length > limit) {
      throw new XyfError(
        'too_large',
        `stage: ${data.length} bytes; this OP-XY takes 1 to ${limit} bytes at a time (hello stage=)`,
        { command: 'stage.begin' },
      );
    }
    const staged: Staged = { size: data.length, crc32: v1.crc32(data), sha256: await sha256(data) };
    await this.waited('stage.begin', staged, options);
    try {
      await sendPieces(this, 'stage.data', data, options); // MAX_DATA pieces, hello pipe of them in flight
    } catch (error) {
      // Cancelled: an unfinished staging holds the OP-XY's other work, so end it (its answer is `state`).
      if (options.signal?.aborted) await this.call('stage.end', undefined, { timeoutMs: 2_000 }).catch(() => {});
      throw error;
    }
    await this.waited('stage.end', undefined, options);
    return staged;
  }

  /**
   * Destructive: creates or replaces the file at path (under WRITE_ROOTS; missing folders are created)
   * and checks the device's count and read-back CRC: streamed into tmp/ and renamed onto path in
   * one step, any size (stream.ts). Outside WRITE_ROOTS: `refused` here (status null), nothing sent. Ask first.
   */
  async writeFile(
    path: string,
    data: Uint8Array,
    options: TransferOptions = {},
  ): Promise<{ written: number; readbackCrc: number; hashed: boolean }> {
    checkChange('file.write_staged', path, path);
    return writeStream(this, path, data, options);
  }

  /** Every entry of a folder, in the device's order (file.list, page by page to the end). */
  async listDir(path: string, options: CallOptions = {}): Promise<DirEntry[]> {
    const out: DirEntry[] = [];
    for (;;) {
      const page = await this.fileCall('file.list', { path, skip: out.length }, path, options);
      const entries = parseEntries(page.entries);
      if (entries.length !== page.count) {
        throw new XyfError(
          'protocol',
          `file.list ${path}: ${page.count} entries announced, ${entries.length} decoded`,
          { command: 'file.list' },
        );
      }
      out.push(...entries);
      if (!page.more) return out;
    }
  }

  /** Destructive: deletes one file (under WRITE_ROOTS). Show the user the path and ask first. */
  async deleteFile(path: string, options: CallOptions = {}): Promise<void> {
    await this.changePath('file.delete', path, options);
  }

  /** Destructive: removes one empty folder (under WRITE_ROOTS); one with entries is `state`. Ask first. */
  async removeDir(path: string, options: CallOptions = {}): Promise<void> {
    await this.changePath('file.rmdir', path, options);
  }

  /** Destructive: creates one folder (under WRITE_ROOTS); its parent must exist (`not_found`), the name must not (`storage`). */
  async makeDir(path: string, options: CallOptions = {}): Promise<void> {
    await this.changePath('file.mkdir', path, options);
  }

  /** file.delete, file.rmdir or file.mkdir of path, bound to the path's SHA-256; outside WRITE_ROOTS: `refused` here. */
  private async changePath(
    name: 'file.delete' | 'file.rmdir' | 'file.mkdir',
    path: string,
    options: CallOptions,
  ): Promise<void> {
    checkChange(name, path, path);
    await this.fileCall(name, { path, sha256: await sha256(new TextEncoder().encode(path)) }, path, options);
  }

  /** A file command whose device errors carry a plain reason (fileReason) and the path in the message; `busy` is
   * waited out (busy.ts): while the write window closes, and while a job runs to its end (such as the OP-XY's own read
   * of a .tfw just sent), one that stalls is `busy`. Every file command waits here, so none needs its own wait. */
  private async fileCall<N extends FileCommand>(
    name: N,
    request: RequestOf<N>,
    path: string,
    options: CallOptions,
  ): Promise<ReplyOf<N>> {
    try {
      return await this.waited(name, request, options);
    } catch (error) {
      throw plainFileError(error, path);
    }
  }

  /** call, with `busy` waited out (busy.ts): while the write window closes, and while a job of the OP-XY's own runs to
   * its end (such as the save of a startup pick at its quiet moment); one that stalls is `busy`. */
  private async waited<N extends ProductCommand>(
    name: N,
    request: RequestOf<N>,
    options: CallOptions,
  ): Promise<ReplyOf<N>> {
    return await whenFree(this, () => this.call(name, request, options), options);
  }

  /**
   * Destructive: renames or moves a file or a whole folder (file.rename, 1.8). Both paths under
   * WRITE_ROOTS (else `refused` here, nothing sent), and on the same one: never between /yaffs2 and /fat32;
   * the target must not exist (`state`, nothing replaced) and its parent must (`not_found`); a folder into itself is
   * `storage`. Ask first.
   */
  async renamePath(source: string, target: string, options: CallOptions = {}): Promise<void> {
    const label = `${source} -> ${target}`;
    checkChange('file.rename', source, label);
    checkChange('file.rename', target, label);
    if (source.split('/')[1] !== target.split('/')[1])
      throw new XyfError('refused', `file.rename ${label}: the OP-XY never moves between /yaffs2 and /fat32`, {
        command: 'file.rename',
      });
    await this.fileCall(
      'file.rename',
      { source, target, sha256: await sha256(pathPair(source, target)) },
      label,
      options,
    );
  }

  /**
   * Destructive: copies one file on the device (file.copy, 1.9; the bytes never cross USB): at most
   * info.limits.stage bytes (`too_large`); the target under WRITE_ROOTS (else `refused` here, nothing
   * sent), not existing (`state`), its folder existing (`not_found`). Waits the command's timeout
   * plus 1 s per 10000 bytes of size (default: the source's size from its folder's listing).
   * The copy discards anything staged before. Ask first.
   */
  async copyFile(
    source: string,
    target: string,
    options: CallOptions & { size?: number } = {},
  ): Promise<{ bytes: number }> {
    const label = `${source} -> ${target}`;
    checkChange('file.copy', target, label);
    let timeoutMs = options.timeoutMs;
    if (timeoutMs === undefined) {
      const size = options.size ?? (await this.entryOf(source, options))?.size ?? 0;
      timeoutMs = v1.COMMANDS['file.copy'].timeoutMs + Math.ceil((size * 1000) / COPY_RATE);
    }
    const reply = await this.fileCall(
      'file.copy',
      { source, target, sha256: await sha256(pathPair(source, target)) },
      label,
      { signal: options.signal, timeoutMs },
    );
    return { bytes: reply.bytes };
  }

  /**
   * Destructive: copies a file, or a folder and everything in it, as `xyf-host cp -r`: a folder is
   * makeDir of the target, then copyTree of each entry of its listing (an entry neither file nor
   * folder is skipped); a file is copyFile. The target must not exist; one inside the source is a
   * RangeError, nothing sent. Stops at the first failure (what was copied stays). Progress: bytes
   * copied so far. Ask first.
   */
  async copyTree(
    source: string,
    target: string,
    options: TransferOptions = {},
  ): Promise<{ files: number; bytes: number }> {
    source = source.replace(/\/+$/, '');
    target = target.replace(/\/+$/, '');
    if (target === source || target.startsWith(source + '/'))
      throw new RangeError(`copyTree: the target ${target} is inside the source ${source}`);
    const entry = await this.entryOf(source, options);
    if (entry === null)
      throw new XyfError('not_found', `file.list ${source}: no such file or folder`, { command: 'file.list' });
    if (entry.kind === 'folder')
      checkChange('file.mkdir', target, target, await foldersBelow((p) => this.listDir(p, options), source));
    const done = { files: 0, bytes: 0 };
    await this.copyEntry(source, target, entry, done, options);
    return done;
  }

  private async copyEntry(
    source: string,
    target: string,
    entry: DirEntry,
    done: { files: number; bytes: number },
    options: TransferOptions,
  ): Promise<void> {
    const call: CallOptions = { signal: options.signal, timeoutMs: options.timeoutMs };
    if (entry.kind === 'file') {
      done.bytes += (await this.copyFile(source, target, { ...call, size: entry.size })).bytes;
      done.files += 1;
      options.onProgress?.(done.bytes, null);
    } else if (entry.kind === 'folder') {
      await this.makeDir(target, call);
      for (const inner of await this.listDir(source, call)) {
        await this.copyEntry(`${source}/${inner.name}`, `${target}/${inner.name}`, inner, done, options);
      }
    }
  }

  /** The entry for path in its folder's listing, or null when the folder does not hold it. */
  private async entryOf(path: string, options: CallOptions): Promise<DirEntry | null> {
    const at = path.lastIndexOf('/');
    const parent = path.slice(0, at) || '/yaffs2',
      name = path.slice(at + 1);
    const call: CallOptions = { signal: options.signal, timeoutMs: options.timeoutMs };
    return (await this.listDir(parent, call)).find((e) => e.name === name) ?? null;
  }

  /** Destructive: installs the staged XY Forever build (sha256: the staged image's, again). Takes minutes. Sent once the
   * device is not busy (waited: a startup pick saved after the staging, say); no job touches the staged image. */
  bootInstall(sha: Uint8Array, options: CallOptions = {}): Promise<ReplyOf<'boot.install'>> {
    return this.waited('boot.install', { sha256: sha }, options);
  }

  /** Restarts the device (to the menu, or the default firmware), once it is not busy (waited), and waits up to goneMs
   * for the link to drop. */
  async reboot(to: 'menu' | 'os' = 'menu', options: CallOptions & { goneMs?: number } = {}): Promise<void> {
    await this.waited('device.reboot', { target: to === 'os' ? 1 : 2 }, options);
    if (!(await this.current.waitClosed(options.goneMs ?? 5000))) await this.current.close();
  }

  /**
   * Boots the startup firmware as m4 on the menu does: the saved changes (content packs) are applied first, on the
   * menu's progress screen (menu.converge mode 0 reports it), then the menu closes and the link drops. Or a dry run of
   * that boot. Sent once the device is not busy (waited: a pick's save). startFirmware follows it to its end.
   */
  async continueBoot(options: CallOptions & { dryRun?: boolean } = {}): Promise<void> {
    const { dryRun, ...call } = options;
    await this.waited('menu.continue', { mode: dryRun ? 1 : 0 }, call);
  }

  /**
   * Boots library entry id once (1.7); the startup firmware stays. The menu closes, USB goes
   * away (this waits up to goneMs for the link to drop) and the OS does not answer this client. Back
   * to XY Forever needs the user: power off, power on holding PLAY. confirm must
   * be true (as the host tool's --yes-boot); without it nothing is sent.
   */
  async libraryBoot(id: string, options: CallOptions & { confirm: true; goneMs?: number }): Promise<void> {
    if (options?.confirm !== true)
      throw new TypeError('libraryBoot: pass { confirm: true } to boot (the device leaves XY Forever)');
    await this.call('library.boot', { id, sha256: await sha256(new TextEncoder().encode(id)) }, options);
    if (!(await this.current.waitClosed(options.goneMs ?? 5000))) await this.current.close();
  }

  /** Stay in the XY Forever menu across restarts until power-off; once the device is not busy (waited). */
  async hold(on: boolean, options: CallOptions = {}): Promise<void> {
    await this.waited('service.hold', { on: on ? 1 : 0 }, options);
  }

  /** Is the .tfw at path official, and do the device's own keys open it? Reads only, once the device is not busy
   * (waited). */
  async tfwCheck(
    path: string,
    options: CallOptions = {},
  ): Promise<{ pass: boolean; reason: number; why: string; publicKeySha256: Uint8Array }> {
    const r = await this.waited('tfw.check', { path }, options);
    return {
      pass: r.verdict === 0,
      reason: r.reason,
      why: v1.VALUES['tfw.check.reply.reason']?.[r.reason] ?? `reason ${r.reason}`,
      publicKeySha256: r.public_key_sha256,
    };
  }

  /** The default firmware: the valid state file with the higher seq (null: none valid). */
  async readState(
    options: CallOptions = {},
  ): Promise<{ file: string; seq: number; default: string | null; fields: Record<string, string> } | null> {
    let best: { file: string; seq: number; default: string | null; fields: Record<string, string> } | null = null;
    for (const file of STATE_FILES) {
      let data: Uint8Array;
      try {
        data = await this.readFile(file, options);
      } catch (error) {
        if (isXyfError(error, 'not_found')) continue;
        throw error;
      }
      const slot = parseSlot(data);
      if (slot && (best === null || slot.seq > best.seq))
        best = { file, ...slot, default: slot.fields['default'] ?? null };
    }
    return best;
  }

  /** A library entry's metadata (its manifest.json). */
  async libraryEntry(id: string, options: CallOptions = {}): Promise<Record<string, string>> {
    return readLibraryEntry(this, id, options);
  }

  private attach(link: Link): void {
    link.onEvent((f) => {
      try {
        if (f.type === v1.TYPE.log) {
          const event = v1.decodeLogEvent(f.payload);
          for (const listener of this.logListeners) listener(event);
        } else if (f.type === v1.TYPE.progress) {
          const { phase, done, total } = v1.decodeProgressEvent(f.payload);
          const event: InstallProgress = { phase: phase === 2 ? 'read back' : 'written', done, total };
          for (const listener of this.progressListeners) listener(event);
        } // unknown events are ignored
      } catch {
        // an unreadable event is ignored
      }
    });
  }
}

/** file.list entries: {u8 kind, u32 size, u8 name_bytes, name} each, exactly filling the bytes. */
function parseEntries(data: Uint8Array): DirEntry[] {
  const out: DirEntry[] = [];
  const view = new DataView(data.buffer, data.byteOffset, data.byteLength);
  const utf8 = new TextDecoder();
  let at = 0;
  while (at + 6 <= data.length) {
    const kind = view.getUint8(at),
      size = view.getUint32(at + 1, true),
      n = view.getUint8(at + 5);
    if (at + 6 + n > data.length) break;
    const nameBytes = data.slice(at + 6, at + 6 + n);
    out.push({ name: utf8.decode(nameBytes), nameBytes, kind: KINDS[kind] ?? 'other', size });
    at += 6 + n;
  }
  if (at !== data.length)
    throw new XyfError('protocol', `file.list: ${data.length - at} bytes after the last whole entry`, {
      command: 'file.list',
    });
  return out;
}

/** The SHA-256 input of file.rename and file.copy: source, a NUL, target. */
function pathPair(source: string, target: string): Uint8Array {
  return new TextEncoder().encode(source + '\0' + target);
}

/** Before anything is sent: a change outside the write area is `refused` here (status null), as the device would answer. */
function checkChange(command: ChangeCommand, path: string, label: string, below = 0): void {
  const deep =
    command === 'file.delete' || command === 'file.rmdir' ? null : depthRefusal(path, command === 'file.mkdir', below);
  if (inWriteArea(path) && !deep) return;
  const reason = deep ?? fileReason(new XyfError('refused', '', { command }));
  throw new XyfError('refused', `${command} ${label}: ${reason}`, { command });
}

/** The same error with the path and the plain reason in its message (device errors only). */
function plainFileError(error: unknown, path: string): unknown {
  if (!isXyfError(error) || error.status === null) return error;
  return new XyfError(error.code, `${error.command ?? 'file'} ${path}: ${fileReason(error)}`, {
    command: error.command,
    status: error.status,
    fields: error.fields,
    cause: error,
  });
}

/** A state slot (xyf::state::parse_slot): a JSON record whose last field, crc32, is the CRC-32 of every byte before
 * its comma. */
export function parseSlot(data: Uint8Array): { seq: number; fields: Record<string, string> } | null {
  if (data.length > 4096) return null;
  const source = new TextDecoder().decode(data),
    at = source.lastIndexOf(',"crc32":"');
  if (at < 0) return null;
  const root = parseRecord(data, STATE_SCHEMA);
  if (!root || root['crc32'] !== v1.crc32(data.subarray(0, at)).toString(16).padStart(8, '0')) return null;
  const seq = root['seq'];
  if (typeof seq !== 'number' || !Number.isInteger(seq) || seq < 0) return null;
  const fields: Record<string, string> = {};
  for (const [key, value] of Object.entries(root))
    if (!['schema', 'schema_version', 'crc32'].includes(key)) fields[key] = String(value);
  return { seq, fields };
}

// Vitest global setup: starts the device simulators the spec files use and stops them after the
// run. Each is `python -m xyf_dev.sim --port 0 --state DIR` (the repository's own simulator,
// built from target/; python: the project venv's, PYTHON, however Vitest was started), one per spec file so that
// files can run in parallel:
//   e2e          end-to-end and fault tests
//   ws           the WebSocket transport through the relay (websocket.spec.ts)
//   files        the file methods (files.spec.ts)
//   serial       Web Serial through the fake navigator.serial and a relay (webserial.spec.ts)
//   chooser      choosing the port (chooser.spec.ts)
//   buffer       the port's receive buffer (buffer.spec.ts)
//   page         an Open-XY installer page (open-xy-page.spec.ts)
//   swap         a library entry's replacement, cut (entry-swap.spec.ts)
// Its USB endpoint and control port are ports the system picks, named in its output (xyf_dev/sim_main.py, B's
// "USB on: listening" line): nothing here picks a port, so parallel runs never race for one. The Web
// Serial ones have a relay too (test/relay.ts, a free port). They start at the same time. State under
// <private sessions>/ts-client-PID (XYF_TS_SIM_STATE), removed afterwards unless XYF_KEEP_SIM=1. Without the private stock images or clang++ (CI), the simulator tests are
// skipped with the reason; the codec tests still run. Anything else that stops a simulator (no venv, a venv that
// cannot load xyf_dev, a simulator that does not start) fails the run.
// web/e2e uses the same functions with its own ports and folders.
import { spawn, spawnSync } from 'node:child_process';
import type { ChildProcess } from 'node:child_process';
import { mkdirSync, openSync, rmSync, writeSync } from 'node:fs';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import type { TestProject } from 'vitest/node';
import { tcpOpener } from '../src/tcp.ts';
import type { Opener } from '../src/transport.ts';
import { control, startRelay } from './relay.ts';
import type { Relay } from './relay.ts';

export { control };

export interface SimInfo {
  address: string;
  host: string;
  port: number;
  control: number;
  /** The simulator's /yaffs2 folder on the Mac. */
  root: string;
}
/** A simulator with a relay in front: the WebSocket URL fake-serial.ts and the WebSocket transport reach it by. */
export interface RelayedSim extends SimInfo {
  relay: string;
}
export interface Sims {
  why: string | null;
  e2e: SimInfo | null;
  ws: SimInfo | null;
  files: SimInfo | null;
  serial: RelayedSim | null;
  chooser: RelayedSim | null;
  buffer: RelayedSim | null;
  page: RelayedSim | null;
  swap: SimInfo | null;
  fixtures: Record<string, string>;
}
declare module 'vitest' {
  export interface ProvidedContext {
    sims: Sims;
  }
}

export const REPO = fileURLToPath(new URL('../../..', import.meta.url));
/** A program in the project venv (`mise run setup` makes it), never one on PATH: the tests need its packages. */
export const venvBin = (name: string): string => join(REPO, '.venv', 'bin', name);
export const PYTHON = venvBin('python');
const QUERY = `
import json
from xyf_dev import paths, sim
build, no_build = paths.verified_build()
archive = paths.FIRMWARE / 'official' / 'opxy_firmware_1_2_1.tfw'
print(json.dumps({
    'no_build': no_build,
    'why': sim.available() or (None if sim.STOCK_OS.is_file() else 'private stock 1.2.1 os.ldr absent'),
    'sessions': str(paths.SESSIONS),
    'stock_tfw': str(archive) if archive.is_file() else None,
    'stock_os_ldr': str(sim.STOCK_OS) if sim.STOCK_OS.is_file() else None,
    'xyf_build': str(build / 'candidate.ldr') if build else None}))
`;

/** xyf_dev/sim_main.py's line naming the control port, and B's naming its endpoint's once it listens. */
const CONTROL = /simulator: USB endpoint .* control 127\.0\.0\.1:(\d+)/;
const LISTENING = /USB on: listening on 127\.0\.0\.1:(\d+)/;

async function start(name: string, state: string, extra: string[]): Promise<[SimInfo, ChildProcess]> {
  const dir = join(state, name);
  rmSync(dir, { recursive: true, force: true });
  mkdirSync(dir, { recursive: true });
  const log = openSync(join(dir, 'sim.log'), 'a');
  // In this process's group (a group kill of the test run reaches it); the wrapper ends its own
  // xyf_sim group when it is terminated or this process is gone (xyf_dev/procgroup.py).
  // Device time moves only under the simulator's control, so a loaded host never runs out a device
  // time-out (host/sim/clock.cpp). Its output goes to sim.log through here: its first line names its control port, then
  // B's "USB on: listening" line its endpoint's and that it is up (no polling); then the control port's settle answers once the power-on's work is done and the
  // device's clock stands still, as a host that comes a moment later finds it.
  const child = spawn(PYTHON, ['-m', 'xyf_dev.sim', '--port', '0', '--idle-still', '--state', dir, ...extra], {
    cwd: REPO,
    stdio: ['ignore', 'pipe', 'pipe'],
  });
  live.add(child);
  child.once('exit', () => live.delete(child));
  endWithThisProcess();
  return new Promise((resolve, reject) => {
    let seen = '',
      ready = false,
      controlPort = 0;
    const timer = setTimeout(() => fail(`did not listen within 60 s`), 60_000);
    const fail = (why: string): void => {
      clearTimeout(timer);
      stopChild(child);
      reject(new Error(`the ${name} simulator ${why}; see ${dir}/sim.log`));
    };
    const exited = (code: number | null): void => fail(`exited (${code})`);
    child.once('exit', exited);
    const output = (data: Buffer): void => {
      writeSync(log, data);
      if (ready) return;
      seen = (seen + data.toString()).slice(-4096);
      controlPort ||= Number(CONTROL.exec(seen)?.[1] ?? 0);
      const listening = controlPort ? LISTENING.exec(seen) : null;
      if (!listening) return;
      const port = Number(listening[1]);
      const started: SimInfo = {
        address: `127.0.0.1:${port}`,
        host: '127.0.0.1',
        port,
        control: controlPort,
        root: join(dir, 'yaffs2'),
      };
      ready = true;
      control(started.control, 'settle', 60_000).then(
        () => {
          clearTimeout(timer);
          child.off('exit', exited);
          resolve([started, child]);
        },
        (error: Error) => fail(`did not settle (${error.message})`),
      );
    };
    child.stdout!.on('data', output);
    child.stderr!.on('data', output);
  });
}

function stopChild(child: ChildProcess): void {
  if (child.exitCode === null && child.signalCode === null) child.kill('SIGTERM');
}

// Every simulator started here and still running: stopped when this process exits or is
// terminated, whatever the tests did (a failure, a timeout, Ctrl-C).
const live = new Set<ChildProcess>();
let hooked = false;
function endWithThisProcess(): void {
  if (hooked) return;
  hooked = true;
  process.once('exit', () => {
    for (const child of live) stopChild(child);
  });
  for (const signal of ['SIGINT', 'SIGTERM', 'SIGHUP'] as const) {
    process.once(signal, () => {
      for (const child of live) stopChild(child);
      if (process.listenerCount(signal) === 0) process.kill(process.pid, signal); // its default: end
    });
  }
}

async function stop(info: SimInfo, child: ChildProcess): Promise<void> {
  await control(info.control, 'quit', 2000).catch(() => undefined);
  const exited = new Promise<boolean>((ok) => {
    if (child.exitCode !== null) ok(true);
    const timer = setTimeout(() => ok(false), 5000);
    child.once('exit', () => {
      clearTimeout(timer);
      ok(true);
    });
  });
  if (!(await exited)) stopChild(child);
}

/**
 * cond()'s value once truthy, the simulator's clock moved on between tries (advance 1 ms, doubling to 1 s): no host
 * time waited (xyf_dev/sim.py Simulator.until). An Error past limitMs of device time.
 */
export async function until<T>(
  controlPort: number,
  what: string,
  cond: () => T | Promise<T>,
  limitMs = 60_000,
): Promise<T> {
  let spent = 0,
    step = 1;
  for (;;) {
    const value = await cond();
    if (value) return value;
    if (spent >= limitMs)
      throw new Error(
        `${what} not reached within ${limitMs} ms of device time: ${JSON.stringify(await control(controlPort, 'status'))}`,
      );
    await advance(controlPort, step);
    spent += step;
    step = Math.min(step * 2, 1000);
  }
}

/** The simulator's clock moved on ms (control advance: answered once it is there), in no host time. */
export async function advance(controlPort: number, ms: number): Promise<void> {
  const step = Math.max(1, Math.round(ms));
  if ((await control(controlPort, `advance ${step}`, 60_000))['ok'] !== true)
    throw new Error(`advance ${step} refused`);
}

/** tcpOpener to a simulator whose transport pauses on the simulator's clock (Transport.pause): a client's polls
 * and waits take device time, never host time, as clients/python/src/xy_forever/transport.py's sim_pause. */
export function simOpener(info: SimInfo, options: { timeoutMs?: number } = {}): Opener {
  const open = tcpOpener(info.address, options);
  return async (signal) => Object.assign(await open(signal), { pause: (ms: number) => advance(info.control, ms) });
}

export interface Found {
  /** Why the simulator cannot run here (no private stock files or clang++: a skip); null when it can. */
  why: string | null;
  /** The private sessions folder (state folders go under it). */
  sessions: string;
  fixtures: Record<string, string>;
  /** Why fixtures has no xyf_build (a verified build of this checkout's sources: paths.verified_build()); null when
   * it is there. */
  noBuild: string | null;
}

/** Whether the simulator can be built and run here, and where its files are; throws when the project venv cannot
 * answer (a broken setup is a failure, never a skip). */
export function findSimulator(): Found {
  const query = spawnSync(PYTHON, ['-c', QUERY], { cwd: REPO, encoding: 'utf-8' });
  if (query.error || query.status !== 0)
    throw new Error(
      `the project venv's ${PYTHON} ${query.error ? 'is missing' : `could not load xyf_dev (${query.stderr.trim().split('\n').pop()})`}: run \`mise run setup\` in ${REPO}`,
    );
  const found = JSON.parse(query.stdout) as {
    why: string | null;
    sessions: string;
    stock_tfw: string | null;
    stock_os_ldr: string | null;
    xyf_build: string | null;
    no_build: string | null;
  };
  const fixtures: Record<string, string> = {};
  if (found.stock_tfw) fixtures['stock_tfw'] = found.stock_tfw;
  if (found.stock_os_ldr) fixtures['stock_os_ldr'] = found.stock_os_ldr;
  if (found.xyf_build) fixtures['xyf_build'] = found.xyf_build;
  return { why: found.why, sessions: found.sessions, fixtures, noBuild: found.xyf_build ? null : found.no_build };
}

/** Starts the simulators of plan (name, extra arguments) at the same time; all or none. */
export async function startAll(
  state: string,
  plan: readonly (readonly [string, readonly string[]])[],
): Promise<{ infos: Record<string, SimInfo>; stopAll(): Promise<void> }> {
  const outcomes = await Promise.allSettled(plan.map(([name, extra]) => start(name, state, [...extra])));
  const running = outcomes.flatMap((o) => (o.status === 'fulfilled' ? [o.value] : []));
  const stopAll = (): Promise<void> =>
    Promise.all(running.map(([info, child]) => stop(info, child))).then(() => undefined);
  const failed = outcomes.find((o) => o.status === 'rejected');
  if (failed) {
    await stopAll();
    throw failed.reason;
  }
  const infos: Record<string, SimInfo> = {};
  plan.forEach(([name], i) => (infos[name] = running[i]![0]));
  return { infos, stopAll };
}

export default async function setup(project: TestProject): Promise<() => Promise<void>> {
  const found = findSimulator();
  const sims: Sims = {
    why: found.why,
    e2e: null,
    ws: null,
    files: null,
    serial: null,
    chooser: null,
    buffer: null,
    page: null,
    swap: null,
    fixtures: found.fixtures,
  };
  const state = process.env['XYF_TS_SIM_STATE'] ?? join(found.sessions, `ts-client-${process.pid}`);
  let stopAll = async (): Promise<void> => undefined;
  const relays: Relay[] = [];
  if (sims.why) console.warn(`\nsimulator tests skipped: ${sims.why}\n`);
  else {
    const started = await startAll(state, [
      ['e2e', []],
      ['ws', []],
      ['files', []],
      ['serial', []],
      ['chooser', []],
      ['buffer', []],
      ['page', []],
      ['swap', []],
    ]);
    Object.assign(sims, started.infos);
    stopAll = started.stopAll;
    for (const name of ['serial', 'chooser', 'buffer', 'page'] as const) {
      const sim = started.infos[name]!;
      const relay = await startRelay({ target: sim.port, control: sim.control });
      relays.push(relay);
      sims[name] = { ...sim, relay: relay.url };
    }
  }
  project.provide('sims', sims);
  return async () => {
    await Promise.all(relays.map((r) => r.close()));
    await stopAll();
    if (process.env['XYF_KEEP_SIM'] !== '1') rmSync(state, { recursive: true, force: true });
  };
}

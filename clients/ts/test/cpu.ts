// The work of a test for its budget (test/run-budget.ts, web/e2e/budgets.ts), in ms, as the Python suite's budgets are
// on CPU time (tests/conftest.py): a busy machine stretches wall time. A test's work is its own process's CPU time
// (ownCpuMs) plus that of the processes it drives (DrivenCpu): the simulator a client spec talks to (its board and
// processors: test/cpu-setup.ts countSim) or a Playwright worker with everything it started (Chrome, simulators, a
// nested run: web/e2e/cpu.ts). On macOS DrivenCpu counts instructions retired (xyf_dev/instructions.py), as ms of the
// reference machine (INSTRUCTIONS_PER_MS), not CPU time: a busy Mac runs the same work on slower cores, in contended
// caches (an e2e test took 2.4x the CPU time beside a busy loop on every core, for the same instructions within 5%).
// On Linux it reads CPU time from /proc; elsewhere it counts 0. It samples every SAMPLE_MS: a process that ends
// during a test (a power cut's processors, a closed page's renderer) loses at most its last SAMPLE_MS, and one that
// starts and ends between two samples is not counted.
import { spawn } from 'node:child_process';
import { createHash } from 'node:crypto';
import { readFile, readdir } from 'node:fs/promises';
import type { Socket } from 'node:net';
import { fileURLToPath } from 'node:url';

const SAMPLE_MS = 250;
const PROBE_MS = 15; // probeMs() on the reference machine (an Apple M5 Max), idle
const LINUX_TICK_MS = 10; // /proc/PID/stat counts CPU time in USER_HZ (100) ticks
/** Instructions per CPU ms on the reference machine (an Apple M5 Max) in a web e2e run at low load (its tests' sum),
 * so that the budgets, set on CPU time, still apply. */
const INSTRUCTIONS_PER_MS = 13_000_000;

/** This process's CPU ms so far (every thread). */
export function ownCpuMs(): number {
  const { user, system } = process.cpuUsage();
  return (user + system) / 1000;
}

/** The project venv's xyf_dev/instructions.py, started once, asked for each sample (macOS): one reply per request. */
let sampler: { ask: (roots: readonly number[]) => Promise<string[] | null> } | null = null;

function startSampler(): NonNullable<typeof sampler> {
  const python = fileURLToPath(new URL('../../../.venv/bin/python', import.meta.url));
  const child = spawn(python, ['-m', 'xyf_dev.instructions'], { stdio: ['pipe', 'pipe', 'inherit'] });
  const stdout = child.stdout as Socket;
  const waiting: ((lines: string[] | null) => void)[] = [];
  let reply: string[] = [];
  let text = '';
  stdout.setEncoding('utf-8').on('data', (data: string) => {
    const lines = (text + data).split('\n');
    text = lines.pop()!;
    for (const line of lines) {
      if (line) reply.push(line);
      else {
        waiting.shift()?.(reply); // a reply ends with an empty line
        reply = [];
      }
    }
    if (!waiting.length) stdout.unref(); // only an answer awaited keeps this process alive
  });
  const gone = (): void => {
    for (const done of waiting.splice(0)) done(null);
    if (sampler === started) sampler = null;
  };
  child.on('error', gone).on('exit', gone);
  child.stdin.on('error', gone);
  child.unref();
  (child.stdin as Socket).unref();
  stdout.unref();
  const started = {
    ask: (roots: readonly number[]) =>
      new Promise<string[] | null>((done) => {
        waiting.push(done);
        stdout.ref();
        child.stdin.write(`${roots.join(' ')}\n`);
      }),
  };
  return started;
}

/** Each process's ms so far in the trees under roots (the roots too), by pid; null where this platform has no cheap
 * way. */
async function trees(roots: readonly number[]): Promise<Map<number, number> | null> {
  const found = new Map<number, number>();
  if (process.platform === 'darwin') {
    sampler ??= startSampler();
    const lines = await sampler.ask(roots);
    if (lines === null) return null;
    for (const line of lines) {
      const [pid, count] = line.split(' ');
      if (count) found.set(Number(pid), Number(count) / INSTRUCTIONS_PER_MS);
    }
    return found;
  }
  if (process.platform !== 'linux') return null;
  const table = new Map<number, [number, number]>(); // pid: [parent pid, CPU ms so far]
  const pids = (await readdir('/proc')).filter((name) => /^\d+$/.test(name));
  await Promise.all(
    pids.map(async (pid) => {
      const stat = await readFile(`/proc/${pid}/stat`, 'utf-8').catch(() => null); // gone meanwhile
      if (!stat) return;
      const f = stat.slice(stat.lastIndexOf(')') + 2).split(' '); // after "pid (comm) ": state ppid ... utime stime
      table.set(Number(pid), [Number(f[1]), (Number(f[11]) + Number(f[12])) * LINUX_TICK_MS]);
    }),
  );
  const children = new Map<number, number[]>();
  for (const [pid, [ppid]] of table) children.set(ppid, [...(children.get(ppid) ?? []), pid]);
  const todo = [...roots];
  for (let pid = todo.pop(); pid !== undefined; pid = todo.pop()) {
    const row = table.get(pid);
    if (row) found.set(pid, row[1]);
    todo.push(...(children.get(pid) ?? []));
  }
  return found;
}

/** The ms the process trees under roots (the roots too when withRoots) use from start() to stop(). */
export class DrivenCpu {
  private readonly base = new Map<number, number>();
  private readonly last = new Map<number, number>();
  private timer: ReturnType<typeof setInterval> | undefined;
  private sampling: Promise<void> | null = null;
  private readonly roots: readonly number[];
  private readonly withRoots: boolean;

  constructor(roots: readonly number[], withRoots: boolean) {
    this.roots = roots;
    this.withRoots = withRoots;
  }

  async start(): Promise<void> {
    await this.sample(this.base);
    this.timer = setInterval(() => {
      this.sampling ??= this.sample(this.last).finally(() => (this.sampling = null));
    }, SAMPLE_MS);
    this.timer.unref();
  }

  async stop(): Promise<number> {
    clearInterval(this.timer);
    await this.sampling;
    await this.sample(this.last);
    let ms = 0;
    for (const [pid, now] of this.last) ms += Math.max(0, now - (this.base.get(pid) ?? 0));
    return ms;
  }

  private async sample(into: Map<number, number>): Promise<void> {
    const found = await trees(this.roots).catch(() => null);
    for (const [pid, ms] of found ?? []) if (this.withRoots || !this.roots.includes(pid)) into.set(pid, ms);
  }
}

/** Wall ms of a fixed workload (hashing), its fastest of three (the first pays for the JIT). */
function probeMs(): number {
  let best = Infinity;
  for (let k = 0; k < 3; k++) {
    const start = performance.now();
    let total = 0;
    for (let i = 0; i < 20_000; i++) {
      const d = createHash('sha256').update(`${i}:${total}`).digest();
      total = (total + d[0]! + d.length) & 0xffff;
    }
    best = Math.min(best, performance.now() - start);
  }
  return best;
}

/**
 * Call at the run's start; the function it returns, at its end, gives the budgets' scale: the probe's time against
 * PROBE_MS at the start or the end, the slower (slower hardware, or a machine so busy that this run's work lands on
 * slower cores), never below 1, as the Python suite's probe_s(). XYF_BUDGETS_SCALE=N fixes it.
 */
export function budgetScale(): () => number {
  const fixed = process.env['XYF_BUDGETS_SCALE'];
  if (fixed) return () => Number(fixed);
  const first = probeMs();
  return () => Math.max(1, Math.max(first, probeMs()) / PROBE_MS);
}

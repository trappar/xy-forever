/** The first start's setup steps' expected times on an OP-XY (ms), as its own screen divides its bar
 * (target/ui/step_times.hpp setup_ms; test/job-bar.test.ts compares them). */
export const SETUP_MS = [1000, 2700, 28_000, 222_000, 100, 2000];

/** The whole bar's fraction: the stages before stage at (0-based) by their expected times, then done of total of its
 * own (0 of 0: not known). */
export function barFraction(times: readonly number[], at: number, done: number, total: number): number {
  const sum = (list: readonly number[]) => list.reduce((a, b) => a + b, 0);
  const own = total > 0 ? Math.min(1, done / total) : 0;
  return (sum(times.slice(0, at)) + (times[at] ?? 0) * own) / sum(times);
}

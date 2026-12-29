/** The first start's setup steps' expected times on an OP-XY (ms), as its own screen divides its bar
 * (target/ui/step_times.hpp setup_ms; test/job-bar.test.ts compares them). */
export const SETUP_MS = [1000, 2700, 28_000, 108_000, 100, 2000];

/** The uninstall's stages' expected times (ms; step_times.hpp uninstall_ms): checking the device's files, the stock
 * recovery files, the OS; restoring the content, checking it, restoring the workspace; restoring os.ldr, verifying it;
 * checking the staged OS, writing the boot partition; removing XY Forever's files. */
export const UNINSTALL_MS = [400, 32_500, 1000, 102_400, 2700, 1400, 900, 400, 1300, 8000, 30_000];

/** The uninstall's stage (0-based) that a job.status names, at or after the last one: by its phase and its line's first
 * words (the device cuts a line to 31 characters, so an OS's name can hide its end). */
export function uninstallStage(last: number, phase: string, detail: string): number {
  const says = (...heads: string[]) => heads.some((head) => detail.startsWith(head));
  let at = last;
  if (phase === 'inputs') at = says('Checking device files') ? 0 : says('Checking stock recovery') ? 1 : 2;
  else if (phase === 'content') at = says('Checking') ? 4 : last < 4 ? 3 : 5;
  else if (phase === 'finish') {
    if (says('Deleting', 'Removing', 'Restarting')) at = 10; // Removing: XY Forever 0.7.1 and older
    else if (says('Installing')) at = 9;
    else if (says('Checking staged', 'Preparing')) at = 8;
    else at = says('Verifying', 'Publishing') ? 7 : 6;
  }
  return Math.max(last, at);
}

/** The whole bar's fraction: the stages before stage at (0-based) by their expected times, then done of total of its
 * own (0 of 0: not known). */
export function barFraction(times: readonly number[], at: number, done: number, total: number): number {
  const sum = (list: readonly number[]) => list.reduce((a, b) => a + b, 0);
  const own = total > 0 ? Math.min(1, done / total) : 0;
  return (sum(times.slice(0, at)) + (times[at] ?? 0) * own) / sum(times);
}

import { readFileSync } from 'node:fs';
import { expect, it } from 'vitest';
import { SETUP_MS, UNINSTALL_MS, barFraction, uninstallStage } from '@/lib/job-bar.ts';

/** A table of target/ui/step_times.hpp, the OP-XY's own. */
const table = (name: string): number[] => {
  const header = readFileSync(new URL('../../target/ui/step_times.hpp', import.meta.url), 'utf8');
  const values = new RegExp(`${name}\\[\\w+\\] = \\{([^}]*)\\}`).exec(header)?.[1];
  return (values ?? '').split(',').map(Number);
};

it("divides the bar as the OP-XY's screen does", () => {
  expect(SETUP_MS).toEqual(table('setup_ms'));
  expect(UNINSTALL_MS).toEqual(table('uninstall_ms'));
});

it('gives each stage its share of the bar, by its expected time', () => {
  expect(barFraction([1, 3], 0, 0, 0)).toBe(0);
  expect(barFraction([1, 3], 0, 9, 9)).toBe(0.25);
  expect(barFraction([1, 3], 1, 1, 3)).toBe(0.5);
  expect(barFraction([1, 3], 1, 5, 3)).toBe(1);
});

it("follows the uninstall's stages by the OP-XY's lines, never back", () => {
  const lines: [string, string][] = [
    ['inputs', 'Checking device files'],
    ['inputs', 'Checking stock recovery'],
    ['inputs', 'Checking OP-XY 1.2.1'],
    ['content', 'Restoring OP-XY 1.2.1 content'],
    ['content', 'Checking OP-XY 1.2.1 content'],
    ['content', 'Restoring OP-XY 1.2.1 workspace'],
    ['finish', 'Checking os.ldr for OP-XY 1.2.1'],
    ['finish', 'Restoring OP-XY 1.2.1'],
    ['finish', 'Verifying OP-XY 1.2.1'],
    ['finish', 'Publishing OP-XY 1.2.1'],
    ['finish', 'Checking staged OP-XY 1.2.1'],
    ['finish', 'Installing OP-XY 1.2.1'],
    ['finish', 'Deleting XY Forever files'],
    ['finish', 'Removing XY Forever files'], // XY Forever 0.7.1 and older
  ];
  let at = 0;
  const stages = lines.map(([phase, detail]) => (at = uninstallStage(at, phase, detail)));
  expect(stages).toEqual([0, 1, 2, 3, 4, 5, 6, 6, 7, 7, 8, 9, 10, 10]);
  expect(uninstallStage(8, 'finish', 'Restoring OP-XY 1.2.1')).toBe(8);
});

import { readFileSync } from 'node:fs';
import { expect, it } from 'vitest';
import { SETUP_MS, barFraction } from '@/lib/job-bar.ts';

/** A table of target/ui/step_times.hpp, the OP-XY's own. */
const table = (name: string): number[] => {
  const header = readFileSync(new URL('../../target/ui/step_times.hpp', import.meta.url), 'utf8');
  const values = new RegExp(`${name}\\[\\w+\\] = \\{([^}]*)\\}`).exec(header)?.[1];
  return (values ?? '').split(',').map(Number);
};

it("divides the bar as the OP-XY's screen does", () => {
  expect(SETUP_MS).toEqual(table('setup_ms'));
});

it('gives each stage its share of the bar, by its expected time', () => {
  expect(barFraction([1, 3], 0, 0, 0)).toBe(0);
  expect(barFraction([1, 3], 0, 9, 9)).toBe(0.25);
  expect(barFraction([1, 3], 1, 1, 3)).toBe(0.5);
  expect(barFraction([1, 3], 1, 5, 3)).toBe(1);
});

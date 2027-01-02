// The Mods page's filters (src/manage/mods.ts): the menu's names in its order, and what each lists.
import { readFileSync } from 'node:fs';
import { expect, it } from 'vitest';
import { MOD_FILTERS, modFacts, modListed, modsInOrder, modsOn } from '@/manage/mods.ts';
import type { ModFilter } from '@/manage/mods.ts';

type Mod = Parameters<typeof modListed>[1];
const mods = ['synth', 'drum', 'sample', 'effect', 'player', 'extension', 'newer', ''].map(
  (kind) => ({ id: `a_${kind}`, kind }) as Mod,
);
const listed = (filter: ModFilter, on: string[] = [], kept: string[] = []) =>
  mods.filter((mod) => modListed(filter, mod, new Set(on), new Set(kept))).map(({ id }) => id);

it('each kind lists its own mods, All every one', () => {
  expect(listed('all')).toHaveLength(mods.length);
  expect(MOD_FILTERS.slice(3).map(({ id }) => listed(id))).toEqual(mods.slice(0, 6).map(({ id }) => [id]));
});

it('On only lists what is on, and what was switched off there', () => {
  expect(listed('on')).toEqual([]);
  expect(listed('on', ['a_drum', 'a_newer'], ['a_synth'])).toEqual(['a_synth', 'a_drum', 'a_newer']);
});

it('Off only lists every mod On only does not, and what was switched on there', () => {
  expect(listed('off')).toEqual(listed('all'));
  const on = ['a_drum', 'a_newer'];
  expect([...listed('on', on), ...listed('off', on)].toSorted()).toEqual(listed('all').toSorted());
  expect(listed('off', ['a_drum', 'a_synth'], ['a_synth'])).toEqual(listed('all').filter((id) => id !== 'a_drum'));
});

it("a mod's facts on one line, without what its file doesn't say", () => {
  expect(modFacts({ kind: 'sample', version: '1.2.0', size: 38_298 })).toBe('sampler · 1.2.0 · 37.4 KiB');
  expect(modFacts({ kind: 'synth', version: '', size: 1024 })).toBe('synth · 1.0 KiB');
  expect(modFacts({ kind: '', version: '', size: 40 })).toBe('40 B');
});

it('sorted by name whatever the kind, of one name by ID; a file not read last', () => {
  const files = [
    ['', 'aaa', 'aaa'],
    ['synth', 'e', 'echo'],
    ['extension', 'd', 'Delta'],
    ['newer', 'c', 'charlie'],
    ['synth', 'b3', 'Bravó'],
    ['synth', 'b2', 'BRAVO'],
    ['player', 'b1', 'bravo'],
    ['drum', 'a', 'Alpha'],
  ].map(([kind, id, name]) => ({ id, kind, name }) as Mod);
  const before = [...files];
  expect(modsInOrder(files).map(({ id }) => id)).toEqual(['a', 'b1', 'b2', 'b3', 'c', 'd', 'e', 'aaa']);
  expect(files).toEqual(before);
});

it("the sidebar's count: the files whose switch is on, of all of them", () => {
  const settings = { state: 'ok', on: new Set(['a_drum', 'a_synth', 'no_file']) } as const;
  const deleting = new Map<string, boolean>();
  expect(modsOn({ files: mods, settings, deleting })).toEqual({ on: 2, total: mods.length });
  expect(modsOn({ files: [], settings, deleting })).toEqual({ on: 0, total: 0 });
  // those the next boot deletes left out
  expect(modsOn({ files: mods, settings, deleting: new Map([['a_drum', true]]) })).toEqual({
    on: 1,
    total: mods.length - 1,
  });
});

it("the names and their order are the menu's", () => {
  const source = readFileSync(new URL('../../target/content/open_xy_mods.hpp', import.meta.url), 'utf8');
  const names = /filter_names\[filters\] = \{([^}]*)\}/.exec(source)![1]!.match(/[a-z ]+(?=")/g)!;
  expect(MOD_FILTERS.map(({ label }) => label.toLowerCase())).toEqual(names.filter((name) => name.trim()));
});

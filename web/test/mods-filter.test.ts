// The Mods page's filters (src/manage/mods.ts): the menu's names in its order, and what each lists.
import { readFileSync } from 'node:fs';
import { expect, it } from 'vitest';
import { MOD_FILTERS, modListed, modsInOrder, modsOn } from '@/manage/mods.ts';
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

it('sorted by kind as the filters are, then name; a kind not known and a file not read last', () => {
  const files = [
    ['', 'a'],
    ['extension', 'b'],
    ['newer', 'B'],
    ['effect', 'c'],
    ['synth', 'z'],
    ['sample', 'd'],
    ['player', 'e'],
    ['synth', 'Y'],
    ['drum', 'f'],
  ].map(([kind, name]) => ({ id: name, kind, name }) as Mod);
  expect(modsInOrder(files).map(({ name }) => name)).toEqual(['Y', 'z', 'f', 'd', 'c', 'e', 'b', 'a', 'B']);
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

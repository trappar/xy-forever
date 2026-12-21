// Content packs without a device (src/packs.ts): what a .tfw is, which packs are on as saved, and the saved inputs
// after one change. Listing, saving and sending against the simulator: files.spec.ts.
import { expect, test } from 'vitest';
import type { Client } from '../src/client.ts';
import { configSend } from '../src/config.ts';
import { TFW_HEAD, changedInputs, packOn, packRefusal, tfwIdentity } from '../src/packs.ts';
import type { ContentPack } from '../src/packs.ts';

/** A .tfw's start: babecafe, beefcafe at 0x40, the kind byte at 0x44, the declared SHA-256 at 0x80 + 0x9c. */
function head(kind: number): Uint8Array {
  const data = new Uint8Array(TFW_HEAD);
  data.set([0xba, 0xbe, 0xca, 0xfe], 0);
  data.set([0xbe, 0xef, 0xca, 0xfe], 0x40);
  data[0x44] = kind;
  for (let i = 0; i < 32; ++i) data[0x80 + 0x9c + i] = i + 1;
  return data;
}

test('a sound pack .tfw is told from an OS update and from anything else', () => {
  expect(packRefusal(head(6))).toBeNull();
  expect(packRefusal(head(1))).toMatch(/OS update, not a sound pack/);
  expect(packRefusal(new TextEncoder().encode('hello'))).toMatch(/isn't a teenage engineering .tfw/);
  expect(packRefusal(head(6).subarray(0, 0x100))).toMatch(/cut short/);
  expect(tfwIdentity(head(6))).toBe('0102030405060708');
  expect(tfwIdentity(new Uint8Array(10))).toBeNull();
});

const pack = (id: string, where: ContentPack['where'], source = ''): ContentPack => ({
  id,
  name: id,
  where,
  source,
  bytes: 1,
});
const packs = [
  pack('snaps', 'enabled', 'snaps.tfw'),
  pack('dc', 'retained', 'dc.tfw'),
  pack('tes', 'found'),
  pack('new.tfw', 'inbox', 'new.tfw'),
];

test('on as saved: nothing saved keeps content/dlc on; a list names the others; found packs are on until turned off', () => {
  expect(packs.map((p) => packOn(p, { on: null, deleted: [] }))).toEqual([true, false, true, false]);
  expect(packs.map((p) => packOn(p, { on: ['dc.tfw', 'new.tfw'], deleted: [], off: ['tes'] }))).toEqual([
    false,
    true,
    false,
    true,
  ]);
});

test('one change: the first list keeps what is on; delete marks and keeps; a found pack goes in the off list', () => {
  const none = { on: null, deleted: [] };
  expect(changedInputs(none, packs, packs[3]!, 'on')).toEqual({ on: ['snaps', 'new.tfw'], deleted: [] });
  expect(changedInputs(none, packs, packs[0]!, 'off')).toEqual({ on: [], deleted: [] });
  // by either name: the .tfw it came from too
  expect(changedInputs({ on: ['dc.tfw'], deleted: [] }, packs, packs[1]!, 'off')).toEqual({ on: [], deleted: [] });
  expect(changedInputs(none, packs, packs[2]!, 'off')).toEqual({ on: null, deleted: [], off: ['tes'] });
  expect(changedInputs({ on: null, deleted: [], off: ['tes'] }, packs, packs[2]!, 'on')).toEqual({
    on: null,
    deleted: [],
  });
  const marked = changedInputs(none, packs, packs[0]!, 'delete');
  expect(marked).toEqual({ on: null, deleted: ['snaps'] });
  expect(changedInputs(marked, packs, packs[0]!, 'keep')).toEqual(none);
  // a firmware's delete mark, by its library id
  expect(changedInputs(none, packs, { id: 'user-mine', source: '', where: 'retained' }, 'delete').deleted).toEqual([
    'user-mine',
  ]);
});

test('a pack change on 0.4.0 (protocol 1.42) keeps its mod selection, Mod memory and safe mode as config.get read them', async () => {
  const sent: Record<string, unknown>[] = [];
  const saved = {
    version: 2,
    record: 1,
    count: 2,
    flags: 3,
    saving: 0,
    base: 'opxy-121',
    generation: 'g',
    mods: 'a,b',
  };
  const client = {
    call: async (name: string, request: Record<string, unknown>) => {
      if (name === 'config.get_v2') return { ...saved, packs: '' };
      sent.push({ name, ...request });
      return { version: 1, reason: '' };
    },
    pause: async () => {},
  } as unknown as Client;
  await configSend(client, { packs: { on: ['x.tfw'], deleted: [] }, unverified: true });
  expect(sent).toMatchObject([{ name: 'config.set_v2', version: 2, flags: 7, base: 'opxy-121', mods: 'a,b' }]);
});

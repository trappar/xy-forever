// Content packs without a device (src/packs.ts): what a .tfw is, which packs are on as saved, the saved inputs
// after one change, and what the OP-XY's own check made of a pack sent. Listing, saving and sending against the
// simulator: files.spec.ts.
import { expect, test } from 'vitest';
import type { Client } from '../src/client.ts';
import { configGet, configSend } from '../src/config.ts';
import { packEdits } from '../src/mods-config.ts';
import { TFW_HEAD, changedInputs, packOn, packRefusal, sentPack, tfwIdentity } from '../src/packs.ts';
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

test("a pack sent: the OP-XY's check read in turn, a copy of a pack it has (gone, or its folder known) told from a new one", async () => {
  const data = head(6); // identity 0102030405060708, TFW_HEAD bytes
  const fact = (folder: string, name = folder) => ({
    id: '0102030405060708',
    size: data.length,
    folder,
    name,
    bytes: 9,
  });
  /** Each read: the inbox's files and inbox-packs.json's facts, as the OP-XY's check goes on. */
  const device = (reads: { files: string[]; facts: object[] }[]) => {
    let at = -1;
    const client = {
      listDir: async () => (
        ++at,
        reads[Math.min(at, reads.length - 1)]!.files.map((name) => ({ name, kind: 'file', size: data.length }))
      ),
      readFile: async () =>
        new TextEncoder().encode(JSON.stringify({ packs: reads[Math.min(at, reads.length - 1)]!.facts })),
      pause: async () => {},
    } as unknown as Client;
    return { client, reads: () => at + 1 };
  };
  const sent = async (reads: { files: string[]; facts: object[] }[]) => {
    const { client, reads: made } = device(reads);
    return [await sentPack(client, data, 'copy.tfw', packs), made()];
  };
  const unread = { files: ['copy.tfw'], facts: [] };
  // read, then removed: a copy of snaps (its name from the pack on the OP-XY)
  expect(await sent([unread, { files: ['copy.tfw'], facts: [fact('snaps', 'x')] }])).toEqual([
    { outcome: 'already', name: 'snaps' },
    2,
  ]);
  expect(await sent([unread, unread, { files: [], facts: [fact('snaps')] }])).toEqual([
    { outcome: 'already', name: 'snaps' },
    3,
  ]);
  expect(await sent([{ files: [], facts: [] }])).toEqual([{ outcome: 'already', name: '' }, 1]); // gone unread
  // The page keeps only the header. Match the size of the whole upload, even with a stale fact for that id.
  const size = data.length + 9000;
  const { client } = device([{ files: ['copy.tfw'], facts: [fact('miike'), { ...fact('snaps'), size }] }]);
  expect(await sentPack(client, { head: data, size }, 'copy.tfw', packs)).toEqual({
    outcome: 'already',
    name: 'snaps',
  });
  // a new pack; one the OP-XY can't read (the next start's import says why)
  expect(await sent([unread, { files: ['copy.tfw'], facts: [fact('miike')] }])).toEqual([{ outcome: 'new' }, 2]);
  expect(await sent([{ files: ['copy.tfw'], facts: [fact('')] }])).toEqual([{ outcome: 'new' }, 1]);
  // another .tfw of the same pack in the inbox: one of the two goes, read until it shows which
  const other = { id: 'ffffffffffffffff', size: data.length, folder: 'miike', name: 'miike', bytes: 9 };
  const both = { files: ['copy.tfw', 'first.tfw'], facts: [fact('miike'), other] };
  expect(await sent([both, both, { files: ['first.tfw'], facts: [fact('miike'), other] }])).toEqual([
    { outcome: 'already', name: 'miike' },
    3,
  ]);
  expect(await sent([both, { files: ['copy.tfw'], facts: [fact('miike'), other] }])).toEqual([{ outcome: 'new' }, 2]);
  // never read: unknown, after a bounded number of reads
  expect(await sent([unread])).toEqual([{ outcome: 'unknown' }, 40]);
});

test('the saved pack lists: read in pieces and changed by name from protocol 1.61 on, whole before it', async () => {
  const names = Array.from({ length: 200 }, (_, i) => `pack ${i} ${'x'.repeat(40)}`);
  const text = `packs=${names.join(',')}\ndeleted=gone\n`;
  const sent: string[] = [];
  let edition = 1;
  const client = (proto: string) =>
    ({
      info: { hello: { proto } },
      call: async (command: string, { from = 0, packs = '' }: { from?: number; packs?: string }) => {
        if (command === 'config.get_v2')
          return { record: 1, flags: 0, saving: 0, base: 'b', generation: '', mods: '', packs: 'packs=a\n' };
        if (command === 'config.get_v3') {
          if (from && edition === 1) edition = 2; // the lists changed after the first piece: read from the start again
          return { saving: 0, edition, limit: 256, total: text.length, packs: text.slice(from, from + 4000) };
        }
        sent.push(`${command} ${packs}`);
        return {};
      },
    }) as unknown as Client;
  expect(await configGet(client('1.60'))).toMatchObject({ packs: { on: ['a'], deleted: [] }, packLimit: 24 });
  expect(await configGet(client('1.61'))).toMatchObject({ packs: { on: names, deleted: ['gone'] }, packLimit: 256 });
  await configSend(client('1.60'), { packs: { on: ['a', 'b'], deleted: [] } });
  await configSend(client('1.61'), { packs: { on: [...names.slice(1), 'b'], deleted: [], off: ['tes'] } });
  expect(sent).toEqual(['config.set_v2 packs=a,b\n', `config.set_v3 packs=-${names[0]},+b\ndeleted=-gone\noff=+tes\n`]);
  sent.length = 0;
  await configSend(client('1.61'), { packs: { on: [], deleted: ['gone'] } });
  expect(sent.length).toBe(4);
  expect(Math.max(...sent.map((s) => s.length))).toBeLessThan(3000);
  expect(packEdits({ on: null, deleted: [] }, { on: [], deleted: [] })).toEqual(['packs=\n']);
  // a .tfw just sent: named though saved on already, so the OP-XY reads its packs again
  const on = { on: ['a', 'b.tfw'], deleted: [] };
  expect(packEdits(on, on)).toEqual([]);
  expect(packEdits(on, on, 'b.tfw')).toEqual(['packs=+b.tfw\n']);
});

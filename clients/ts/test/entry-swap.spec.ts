// A library entry's replacement cut after each command that changes something, then left alone long enough for the
// menu's own sweep and blob collection, then read by the client, or by xyf: one whole copy, old or new, under its id, and
// nothing left over (docs/storage/entry-swap.md). The same for xyf's replacements: tests/test_sim_entry_swap.py.
import { spawnSync } from 'node:child_process';
import { cpSync, existsSync, mkdirSync, readFileSync, readdirSync, renameSync, rmSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { afterEach, beforeEach, describe, expect, inject, test } from 'vitest';
import { firmwareFiles, renameFirmware } from '../src/firmware.ts';
import { libraryBases } from '../src/library.ts';
import { Client, XyfError, configGet, hex, packMarked, savePackChange, setStartup, sha256 } from '../src/node.ts';
import { PackageSession, packageTransaction, withFileSession } from '../src/package-store.ts';
import { countSim } from './cpu-setup.ts';
import { ldrImage } from './ldr-image.ts';
import { PYTHON, REPO, advance, control, simOpener, until } from './simulators.ts';

const sims = inject('sims');
const sim = countSim(sims.swap);
const ID = 'user-mine';
const CHANGES = /^file\.(mkdir|rmdir|delete|rename|write_end|copy)$/;
type Files = ReadonlyMap<string, Uint8Array>;

test('mkdir renews once before listing and again only to create a missing folder', async () => {
  const calls: string[] = [];
  let refuse = 0;
  const session = new PackageSession(
    {
      async call(command: string, fields: unknown) {
        expect(command).toBe('package.session');
        expect(fields).toEqual({ version: 1, action: 1, token: session.token });
        calls.push('renew');
        if (calls.length === refuse) throw new Error('renew failed');
      },
      async listDir(path: string) {
        calls.push('list ' + path);
        return [{ name: 'existing' }];
      },
      async makeDir(path: string) {
        calls.push('create ' + path);
      },
    } as unknown as Client,
    {},
  );
  await session.mkdir('/dir/existing');
  expect(calls).toEqual(['renew', 'list /dir']);
  calls.length = 0;
  await session.mkdir('/dir/new');
  const expected = ['renew', 'list /dir', 'renew', 'create /dir/new'];
  expect(calls).toEqual(expected);
  for (refuse of [1, 3]) {
    calls.length = 0;
    await expect(session.mkdir('/dir/new')).rejects.toThrow('renew failed');
    expect(calls).toEqual(expected.slice(0, refuse));
  }
});

describe.skipIf(!sim)(`a replacement that is cut${sim ? '' : ` (skipped: ${sims.why})`}`, () => {
  const library = join(sim?.root ?? '', 'xy-forever/firmware');
  const tmp = join(sim?.root ?? '', 'xy-forever/tmp');
  let client: Client;
  let old: Files, next: Files;
  const open = async (): Promise<void> => {
    client = await Client.connect(simOpener(sim!), { timeoutMs: 5000 });
  };
  beforeEach(async () => {
    old ??= await firmwareFiles(ldrImage(1), 'Mine');
    next ??= await firmwareFiles(ldrImage(2), 'Mine');
    await open();
  });
  afterEach(() => client.close());

  const names = (): string[] => readdirSync(library).filter((name) => name.startsWith('user-'));
  /** The old package in place, by hand: no command. */
  const seed = (files: Files | null = old, name = ID): void => {
    for (const there of names()) rmSync(join(library, there), { recursive: true });
    rmSync(tmp, { recursive: true, force: true });
    mkdirSync(tmp);
    if (files) mkdirSync(join(library, name));
    for (const [path, data] of files ?? []) writeFileSync(join(library, name, path), data);
  };
  const stored = (): string[] =>
    readdirSync(join(library, ID))
      .sort()
      .map((name) => `${name} ${readFileSync(join(library, ID, name)).toString('hex')}`);
  const as = (files: Files): string[] =>
    [...files].map(([name, data]) => `${name} ${Buffer.from(data).toString('hex')}`).sort();

  /** Runs work with the cable gone after stop changes, then leaves the OP-XY alone, or (soon) comes back at once, the
   * package session still held; the number of changes. */
  const cut = async (work: () => Promise<unknown>, stop = Infinity, soon = false): Promise<number> => {
    const call = client.call.bind(client) as (...args: unknown[]) => Promise<unknown>;
    let changes = 0;
    Object.assign(client, {
      call: async (...args: unknown[]) => {
        if (changes >= stop) throw new XyfError('disconnected', 'cut');
        const reply = await call(...args);
        if (CHANGES.test(args[0] as string)) ++changes;
        return reply;
      },
    });
    const failed = await work().then(
      () => null,
      (error: unknown) => error,
    );
    if (stop === Infinity) expect(failed).toBeNull();
    else expect(failed).toMatchObject({ message: 'cut' });
    await client.close();
    // The menu ends the session after 10 s, sweeps tmp/, and collects blobs 8 s later.
    if (!soon) await advance(sim!.control, names().some((name) => name.includes('.')) ? 25_000 : 10_500);
    await open();
    return changes;
  };
  const whole = async (...packages: Files[]): Promise<void> => {
    expect((await libraryBases(client)).filter(({ id }) => id.startsWith('user-')).map(({ id }) => id)).toEqual([ID]);
    expect(names()).toEqual([ID]);
    expect(packages.map(as)).toContainEqual(stored());
  };
  const everywhere = async (work: () => Promise<unknown>, ...packages: Files[]): Promise<void> => {
    seed();
    const steps = await cut(work);
    await whole(packages.at(-1)!);
    for (let stop = 0; stop < steps; ++stop) {
      seed();
      await cut(work, stop);
      await whole(...packages);
    }
    await until(sim!.control, 'tmp/ swept', () => !readdirSync(tmp).length);
  };
  const publish = () =>
    packageTransaction(client, {}, (session) => session.publish(`/yaffs2/xy-forever/firmware/${ID}`, next));

  const PARKED = ['/fat32/xy-forever', '/fat32/xy-forever/workspaces', `/fat32/xy-forever/workspaces/${ID}`];
  /** Runs work with a project of the entry parked, as while another firmware is in use; it has to be there after. */
  const withParked = async (work: () => Promise<void>): Promise<void> => {
    const [project, data] = [`${PARKED[2]}/workspace.xy`, new Uint8Array([1, 2, 3])];
    for (const folder of PARKED) await client.makeDir(folder);
    await client.writeFile(project, data);
    await work();
    expect(await client.readFile(project)).toEqual(data);
    await client.deleteFile(project);
    for (const folder of [...PARKED].reverse()) await client.removeDir(folder);
  };

  test('a replacement, after each change', () => everywhere(publish, old, next));

  test('a rename, after each change', async () => {
    seed();
    await renameFirmware(client, ID, 'Renamed');
    const renamed = new Map(
      [...old.keys()].map((name) => [name, new Uint8Array(readFileSync(join(library, ID, name)))]),
    );
    await everywhere(() => renameFirmware(client, ID, 'Renamed'), old, renamed);
  });

  test('a new entry, after each change: there whole, or not at all', async () => {
    seed(null);
    const steps = await cut(publish);
    for (let stop = 0; stop < steps; ++stop) {
      seed(null);
      await cut(publish, stop);
      expect(names()).toEqual([]);
      expect((await libraryBases(client)).some(({ id }) => id === ID)).toBe(false);
    }
  });

  test('cut between the renames: startup choice, delete mark and parked project stay', async () => {
    /** Left alone for long: the menu starts (power), sweeps tmp/ and collects blobs. */
    const away = async (power: boolean): Promise<void> => {
      await client.close();
      if (power) await control(sim!.control, 'cut');
      await advance(sim!.control, 25_000);
      await open();
    };
    const saved = () => until(sim!.control, 'the setup saved', async () => (await configGet(client)).write === 'saved');
    const marked = { id: ID, source: '', where: 'retained' } as const;
    await withParked(async () => {
      // A menu that starts while the entry is away forgets its mark, so that one is for the cable alone. No replacement
      // starts with one: the clients take it off first.
      for (const power of [true, false]) {
        seed();
        await away(true); // the menu finds the entry
        await setStartup(client, power ? ID : 'opxy-121');
        await saved();
        if (!power) await savePackChange(client, marked, 'delete', []);
        await saved();
        const before = await configGet(client);
        expect([before.base === ID, packMarked(marked, before.packs)]).toEqual([power, !power]);
        renameSync(join(library, ID), join(library, `${ID}.old`));
        cpSync(join(library, `${ID}.old`), join(library, `${ID}.new`), { recursive: true });
        await away(power);
        await whole(old);
        expect(await configGet(client)).toMatchObject({ base: before.base, packs: before.packs });
      }
    });
    await savePackChange(client, marked, 'keep', []);
    await saved();
  });

  test('an old package an earlier client left in tmp/ is put back when the OP-XY knows its id', async () => {
    const left = join(tmp, 'pkg-v1-0123456789abcdef-old');
    // in a session, which holds the menu's own sweep back
    const recover = () =>
      withFileSession(client, {}, async (session) => {
        seed(null);
        cpSync(kept, left, { recursive: true });
        await session.sweepScratch();
        return existsSync(left);
      });
    seed();
    const kept = join(sim!.root, '..', 'earlier');
    renameSync(join(library, ID), kept);
    expect(await recover()).toBe(true); // a name alone: neither put back nor erased
    expect(names()).toEqual([]);
    await withParked(async () => {
      expect(await recover()).toBe(false);
      await whole(old);
    });
  });

  test("each client ends the other's, at once", async () => {
    /** xyf, on this simulator: its replacement keeping the image, cut after `stop` changes (none: only a read). */
    const xyf = async (stop: number | null): Promise<string[]> => {
      await client.close();
      const { stdout, stderr } = spawnSync(
        PYTHON,
        ['-c', XYF, `127.0.0.1:${sim!.port},${sim!.control}`, String(stop)],
        {
          cwd: REPO,
          encoding: 'utf-8',
          timeout: 20_000,
        },
      );
      if (!stdout) throw new Error(stderr);
      await open();
      return JSON.parse(stdout) as string[];
    };
    seed();
    // this client's, cut before each rename in the library and before the old package is erased
    const steps = await cut(publish);
    for (let stop = steps - next.size - 4; stop < steps - next.size; ++stop) {
      seed();
      await cut(publish, stop, true);
      expect(await xyf(null)).toEqual([ID]);
      expect(names()).toEqual([ID]);
      expect([as(old), as(next)]).toContainEqual(stored());
    }
    // its image moved to the new package, the new one not in place yet
    seed();
    expect(await xyf(2)).toEqual([]);
    expect(names().sort()).toEqual([`${ID}.new`, `${ID}.old`]);
    expect(existsSync(join(library, `${ID}.new/os.ldr`))).toBe(true);
    await libraryBases(client);
    expect(names()).toEqual([ID]);
    expect(readFileSync(join(library, ID, 'os.ldr'))).toEqual(Buffer.from(old.get('os.ldr')!));
    expect(hex(await sha256(new Uint8Array(readFileSync(join(library, ID, 'manifest.json')))))).toBe(
      new TextDecoder().decode(readFileSync(join(library, ID, 'files.sha256'))).slice(0, 64),
    );
  });
});

const XYF = `
import json, sys
from xy_forever import device_client, package_records, transport
from xy_forever import package_store as S
from xy_forever import usb_proto as P
dev = device_client.Device(transport.TcpPort(sys.argv[1]), on_log=None)
dev.hello()
target = S.LIBRARY + '/${ID}'
if sys.argv[2] == 'null':
    print(json.dumps([name for name in S.library(dev)[1] if name.startswith('user-')]))
else:
    code, manifest = dev.read_all(target + '/manifest.json')
    code, image = dev.read_all(target + '/os.ldr')
    fields = dict(package_records.parse(manifest), version='2')
    files = {'os.ldr': image, 'manifest.json': package_records.document(fields)}
    files['files.sha256'] = S.list_text(files)
    class Cut(OSError): pass
    rename, done = S.Session.rename, []
    def cut(self, *args):
        rename(self, *args)
        done.append(args)
        if len(done) == int(sys.argv[2]) + 1:
            dev.t.close()
            raise Cut()
    S.Session.rename = cut
    try:
        with S.Session(dev) as session:
            session.replace(target, files, keep_unchanged=True)
    except Cut:
        print('[]')
`;

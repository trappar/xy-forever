// A firmware .tfw sent in parts (src/tfw-parts.ts): the file's layout, and when all of the package is sent instead. The
// device's side runs in tests/test_sim_tfw_plan.py.
import { describe, expect, it } from 'vitest';
import type { Client } from '../src/client.ts';
import { XyfError } from '../src/errors.ts';
import { joinParts, reducedTfw, repairTfw, storedParts } from '../src/tfw-parts.ts';
import type { Part } from '../src/tfw-parts.ts';
import { crc32 } from '../src/v1.ts';

const data = Uint8Array.from({ length: 600_000 }, (_, i) => (i * 7) ^ (i >> 8));
const parts: Part[] = [
  [0, 0x480],
  [1000 * 16, 320],
  [data.length - 90_000, 90_000],
];
const table = (of: readonly Part[]) => new Uint8Array(new Uint32Array(of.flat()).buffer);

function device(plan: () => { package: number; count: number; parts: Uint8Array }, answers = true) {
  const staged: Uint8Array[] = [];
  const client = {
    info: { hello: { answers: () => answers } },
    stage: async (bytes: Uint8Array) => void staged.push(bytes),
    call: async (_: string, { mode }: { mode: number }) => (mode ? {} : plan()),
  } as unknown as Client;
  return { client, staged };
}

describe('a firmware .tfw in parts', () => {
  it('holds the parts, their table and the end', () => {
    const file = joinParts(data, parts);
    const sent = parts.reduce((sum, part) => sum + part[1], 0);
    expect(file.length).toBe(sent + 24 + 16);
    expect(file.subarray(0x480, 0x480 + 320)).toEqual(data.subarray(16_000, 16_320));
    expect(file.subarray(sent, sent + 24)).toEqual(table(parts));
    expect([...new Uint32Array(file.slice(-16).buffer)]).toEqual([
      0x54505958,
      3,
      data.length,
      crc32(file.subarray(sent, sent + 36)) >>> 0,
    ]);
  });

  it('stages the head and the tail, and sends what the plan names', async () => {
    const { client, staged } = device(() => ({ package: data.length, count: 3, parts: table(parts) }));
    expect(await reducedTfw(client, data, {})).toEqual(joinParts(data, parts));
    expect(staged[0]!.length).toBe(0x480 + (128 << 10) + 32);
  });

  it('sends the whole package without a plan it can use', async () => {
    const no = async (plan: Parameters<typeof device>[0], answers = true) =>
      expect(await reducedTfw(device(plan, answers).client, data, {})).toBeNull();
    await no(() => ({ package: data.length, count: 3, parts: table(parts) }), false); // an older OP-XY
    await no(() => ({ package: data.length + 1, count: 3, parts: table(parts) }));
    await no(() => ({ package: data.length, count: 1, parts: table([[0, data.length + 16]]) }));
    await no(() => ({ package: data.length, count: 1, parts: table([[0, data.length - 16]]) })); // nearly all of it
    await no(() => {
      throw new XyfError('image', 'refused', { command: 'tfw.plan', status: 1 });
    });
  });

  it('brings back what an installed firmware misses, and nothing when it has all or the OP-XY cannot tell', async () => {
    const no = { package: data.length, count: 0, parts: new Uint8Array() };
    expect(await repairTfw(device(() => no).client, data, {})).toBeNull();
    const some = { package: data.length, count: 3, parts: table(parts) };
    expect(await repairTfw(device(() => some).client, data, {})).toEqual(joinParts(data, parts));
    const most = { package: data.length, count: 1, parts: table([[0, data.length - 16]]) };
    expect(await repairTfw(device(() => most).client, data, {})).toBe(data);
    const older = device(() => {
      throw new XyfError('bad_request', 'no mode 2', { command: 'tfw.plan', status: 2 });
    });
    expect(await repairTfw(older.client, data, {})).toBeNull();
  });

  it('knows a queued file as this package, in parts', async () => {
    const file = joinParts(data, parts);
    const client = {
      readRange: async (_: string, at: number, bytes: number) => file.subarray(at, at + bytes),
    } as unknown as Client;
    expect(await storedParts(client, 'x', file.length, data, {})).toEqual(file);
    expect(await storedParts(client, 'x', file.length, data.subarray(1), {})).toBeNull();
  });
});

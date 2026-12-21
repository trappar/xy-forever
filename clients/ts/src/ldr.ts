// Strict BF70x OS stream parsing, a port of clients/python/src/xy_forever/ldr.py (parse_ldr, validate_memory): the same answers on the
// same bytes (test/firmware-parity.spec.ts). No input code runs.

const MAX_LDR = 16 * 1024 * 1024;
const MAX_RECORDS = 10000;
const MAX_MAPPED = 256 * 1024 * 1024;

export interface LdrRecord {
  readonly offset: number;
  readonly flags: number;
  readonly target: number;
  readonly count: number;
  readonly argument: number;
}

const isFill = (r: LdrRecord): boolean => r.flags === 0x104;
const hex = (n: number): string => `0x${n.toString(16)}`;

/** The records of an LDR stream, the last its FINAL entry record; throws an Error saying why it is not one. */
export function parseLdr(data: Uint8Array): LdrRecord[] {
  if (data.length < 32 || data.length > MAX_LDR) throw new Error('LDR must be 32 bytes to 16 MiB');
  const view = new DataView(data.buffer, data.byteOffset, data.byteLength);
  const records: LdrRecord[] = [];
  let offset = 0,
    mapped = 0;
  while (offset < data.length) {
    if (records.length >= MAX_RECORDS || offset + 16 > data.length)
      throw new Error('Truncated or excessive LDR records');
    const code = view.getUint32(offset, true);
    const record: LdrRecord = {
      offset,
      flags: code & 0xffff,
      target: view.getUint32(offset + 4, true),
      count: view.getUint32(offset + 8, true),
      argument: view.getUint32(offset + 12, true),
    };
    const checksum = data.subarray(offset, offset + 16).reduce((x, b) => x ^ b, 0);
    if (code >>> 24 !== 0xad || checksum) throw new Error(`Invalid header/checksum at ${hex(offset)}`);
    const { flags, target, count, argument } = record;
    if (!records.length) {
      if (flags !== 0x5004 || count || argument !== data.length - 16)
        throw new Error('Expected length-bound initial IGNORE/FIRST record');
    } else if (![4, 0x104, 0x8004].includes(flags)) throw new Error(`Unsupported LDR flags ${hex(flags)}`);
    if (target + count >= 0x100000000) throw new Error('LDR address overflow');
    const end = offset + 16 + (isFill(record) ? 0 : count);
    if (end > data.length) throw new Error('Truncated LDR data');
    if (flags === 4 || flags === 0x104) {
      mapped += count;
      if (mapped > MAX_MAPPED) throw new Error('Expanded writes exceed 256 MiB');
    }
    if (flags === 0x8004) {
      if (count || argument || end !== data.length || target & 1) throw new Error('Invalid FINAL entry record');
      for (const address of [target, target + 1]) {
        const entry = [...records]
          .reverse()
          .find((r) => (r.flags === 4 || r.flags === 0x104) && r.target <= address && address < r.target + r.count);
        if (!entry || isFill(entry)) throw new Error('Entry point has no stored instruction halfword');
      }
      return [...records, record];
    }
    records.push(record);
    offset = end;
  }
  throw new Error('Missing FINAL record');
}

export type Range = readonly [number, number];

/** Throws unless every write lies inside one allowed range and outside every protected one (half-open ranges). */
export function validateMemory(
  records: readonly LdrRecord[],
  allowed: readonly Range[],
  protectedRanges: readonly Range[] = [],
): void {
  for (const [lo, hi] of [...allowed, ...protectedRanges])
    if (!(0 <= lo && lo < hi && hi < 0x100000000)) throw new Error('Invalid memory policy range');
  for (const r of records.slice(1, -1)) {
    if (!r.count) continue;
    if (!allowed.some(([lo, hi]) => lo <= r.target && r.target + r.count <= hi))
      throw new Error(`Write outside allowed RAM at ${hex(r.target)}`);
    if (protectedRanges.some(([lo, hi]) => lo < r.target + r.count && r.target < hi))
      throw new Error(`Write overlaps live loader/source/stack at ${hex(r.target)}`);
  }
}

// Synthetic Open-XY builder ZIPs, plain and with the loader's mod files: no firmware or Open-XY build bytes.
import { createHash } from 'node:crypto';
import { deflateRawSync } from 'node:zlib';
import { STOCK_SHA256, crc32 } from '../src/index.ts';

const ENTRY_POINT = 0x11a00000;

/** Minimal valid OP-XY LDR image (one instruction at ENTRY_POINT). */
export function ldrImage(word = 0): Uint8Array {
  const data = new Uint8Array(52);
  const view = new DataView(data.buffer);
  const header = (at: number, flags: number, target: number, count: number, argument: number) => {
    view.setUint32(at, (0xad000000 | flags) >>> 0, true);
    view.setUint32(at + 4, target, true);
    view.setUint32(at + 8, count, true);
    view.setUint32(at + 12, argument, true);
    data[at + 2] = data.subarray(at, at + 16).reduce((x, b) => x ^ b, 0);
  };
  header(0, 0x5004, ENTRY_POINT, 0, 36);
  header(16, 4, ENTRY_POINT, 4, 0);
  view.setUint32(32, word, true);
  header(36, 0x8004, ENTRY_POINT, 0, 0);
  return data;
}

/** Builds a STORED (method 0) or DEFLATE (method 8) ZIP archive. */
export function makeZip(entries: [string, Uint8Array][], deflate = false): Uint8Array {
  const enc = new TextEncoder();
  const locals: Uint8Array[] = [];
  const centrals: Uint8Array[] = [];
  let offset = 0;
  for (const [name, body] of entries) {
    const path = enc.encode(name);
    const method = deflate ? 8 : 0;
    const payload = deflate ? new Uint8Array(deflateRawSync(body)) : body;
    const crc = crc32(body) >>> 0;
    const local = new Uint8Array(30 + path.length);
    const lv = new DataView(local.buffer);
    lv.setUint32(0, 0x04034b50, true);
    lv.setUint16(4, 20, true);
    lv.setUint16(8, method, true);
    lv.setUint32(14, crc, true);
    lv.setUint32(18, payload.length, true);
    lv.setUint32(22, body.length, true);
    lv.setUint16(26, path.length, true);
    local.set(path, 30);
    const cd = new Uint8Array(46 + path.length);
    const cv = new DataView(cd.buffer);
    cv.setUint32(0, 0x02014b50, true);
    cv.setUint16(4, 20, true);
    cv.setUint16(6, 20, true);
    cv.setUint16(10, method, true);
    cv.setUint32(16, crc, true);
    cv.setUint32(20, payload.length, true);
    cv.setUint32(24, body.length, true);
    cv.setUint16(28, path.length, true);
    cv.setUint32(42, offset, true);
    cd.set(path, 46);
    locals.push(local, payload);
    centrals.push(cd);
    offset += local.length + payload.length;
  }
  const cdSize = centrals.reduce((n, b) => n + b.length, 0);
  const eocd = new Uint8Array(22);
  const ev = new DataView(eocd.buffer);
  ev.setUint32(0, 0x06054b50, true);
  ev.setUint16(8, centrals.length, true);
  ev.setUint16(10, centrals.length, true);
  ev.setUint32(12, cdSize, true);
  ev.setUint32(16, offset, true);
  const total = offset + cdSize + eocd.length;
  const out = new Uint8Array(total);
  let at = 0;
  for (const part of [...locals, ...centrals, eocd]) {
    out.set(part, at);
    at += part.length;
  }
  return out;
}

const shaHex = (b: Uint8Array): string => createHash('sha256').update(b).digest('hex');
export const utf8 = (s: string): Uint8Array => new TextEncoder().encode(s);

interface BundleSpec {
  osLdr?: Uint8Array;
  content?: Record<string, string>;
  version?: string | null;
  sourceSha?: string;
  format?: string;
  layout?: Record<string, unknown> | null;
  /** A loader build's files, by path in open-xy/. */
  loader?: Record<string, Uint8Array>;
  /** build.json's firmware number, for a build whose core is a file of its own. */
  firmware?: number;
  extra?: Record<string, string>;
  deflate?: boolean;
  mutateBuild?: (build: Record<string, unknown>) => void;
}

export function openXyZip(spec: BundleSpec = {}): Uint8Array {
  const osLdr = spec.osLdr ?? ldrImage(1);
  const content = spec.content ?? {
    'op1_factory.json': '{"machines":["fm2op"]}\n',
    'display/fm2op.svg': '<svg/>',
    'aux_presets/conductor/init.json': '{}\n',
  };
  const files: Record<string, string> = { 'os.ldr': shaHex(osLdr) };
  const entries: [string, Uint8Array][] = [['os.ldr', osLdr]];
  for (const [rel, text] of Object.entries(content)) {
    const bytes = utf8(text);
    files[`content/${rel}`] = shaHex(bytes);
    entries.push([`content/${rel}`, bytes]);
  }
  for (const [rel, bytes] of Object.entries(spec.loader ?? {})) {
    files[`open-xy/${rel}`] = shaHex(bytes);
    entries.push([`open-xy/${rel}`, bytes]);
  }
  const build: Record<string, unknown> = {
    format: spec.format ?? 'opxy-kit-build/1',
    source_sha256: spec.sourceSha ?? STOCK_SHA256,
    files,
  };
  if (spec.firmware !== undefined) build['firmware'] = spec.firmware;
  if (spec.version !== null) build['version'] = spec.version ?? '0.0.8';
  spec.mutateBuild?.(build);
  entries.push(['build.json', utf8(JSON.stringify(build))]);
  if (spec.layout !== null) {
    const layout = spec.layout ?? {
      format: 'opxy-layout/1',
      profile: 'opxy-1.2.1',
      selected: ['fm2op', 'conductor'],
      extensions: ['capture'],
    };
    entries.push(['layout.json', utf8(JSON.stringify(layout))]);
  }
  for (const [name, text] of Object.entries(spec.extra ?? {})) entries.push([name, utf8(text)]);
  return makeZip(entries, spec.deflate ?? false);
}

const KINDS = ['synth', 'drum', 'sample', 'effect', 'player', 'extension'];
/** A .xymod package holding only its header and manifest (format 4). pad: that many bytes of filler after them. */
export function xymod(id: string, manifest: Record<string, unknown> = {}, pad = 0): Uint8Array {
  const full = { schema: 'open-xy.module', schema_version: 1, id, kind: 'synth', device: 'op-xy', ...manifest };
  const body = utf8(JSON.stringify(full));
  const data = new Uint8Array(Math.ceil((32 + body.length + pad) / 16) * 16);
  const view = new DataView(data.buffer);
  data.set(utf8('XYMD'));
  view.setUint16(4, 4, true);
  view.setUint16(6, 32, true);
  view.setUint32(8, data.length, true);
  view.setUint32(20, 32, true);
  view.setUint32(24, body.length, true);
  view.setUint32(28, Math.max(0, KINDS.indexOf(full.kind)), true);
  data.set(body, 32);
  view.setUint32(12, crc32(data) >>> 0, true); // its own word still zero
  return data;
}

/** Open-XY's core as its builder packs it (its docs/core.md), made here: a manifest, an EDIT section that starts with the
 * firmware number, and a CORE section of pad filler bytes. */
export function coreXymod(
  firmware = 1,
  version = '1.0.0',
  pad = 0,
  manifest: Record<string, unknown> = {},
): Uint8Array {
  const fields = {
    schema: 'open-xy.module',
    schema_version: 1,
    id: 'core',
    name: 'Open-XY',
    version,
    kind: 'core',
    device: 'op-xy',
  };
  const body = utf8(JSON.stringify({ ...fields, firmware, exports: { 'open-xy': '1.0' }, ...manifest }));
  const text = 64; // the header and two rows
  const edit = text + Math.ceil(body.length / 16) * 16;
  const data = new Uint8Array(edit + 32 + Math.ceil((16 + pad) / 16) * 16);
  const view = new DataView(data.buffer);
  data.set(utf8('XYMD'));
  const words = { 4: 0x200004, 8: data.length, 16: 2, 20: text, 24: body.length, 28: 6 };
  for (const [at, word] of Object.entries(words)) view.setUint32(Number(at), word, true);
  for (const [at, tag, from, bytes] of [
    [32, 'EDIT', edit, 28],
    [48, 'CORE', edit + 32, 16 + pad],
  ] as const) {
    data.set(utf8(tag), at);
    [from, bytes, 0x103].forEach((word, i) => view.setUint32(at + 4 + 4 * i, word, true));
  }
  data.set(body, text);
  view.setUint32(edit, firmware, true);
  view.setUint32(12, crc32(data) >>> 0, true); // its own word still zero
  return data;
}

/** open-xy/settings.json with ids on, as the builder writes it. */
export const modSettings = (ids: string[], more: Record<string, unknown> = {}): Uint8Array =>
  utf8(
    `${JSON.stringify(
      {
        schema: 'open-xy.settings',
        schema_version: 1,
        modules: Object.fromEntries(ids.map((id) => [id, { enabled: true }])),
        options: {},
        ...more,
      },
      null,
      1,
    )}\n`,
  );

/** A package's CRC-32 as Open-XY's status files write it. */
export const xymodCrc = (data: Uint8Array): string =>
  new DataView(data.buffer, data.byteOffset).getUint32(12, true).toString(16).padStart(8, '0');

/** One processor's status file: rows by mod ID as [reason, why, crc32], the state as the loader names it. */
export const modStatusFile = (
  rows: Record<string, [reason: number, why?: string, crc32?: string]>,
  offers = '1.0',
): Uint8Array =>
  utf8(
    JSON.stringify({
      schema: 'open-xy.status',
      schema_version: 1,
      imports: { 'open-xy': offers },
      modules: Object.fromEntries(
        Object.entries(rows).map(([id, [reason, why = '', crc32 = '00000000']]) => {
          const state = !reason
            ? 'loaded'
            : [22, 25, 26].includes(reason)
              ? 'off'
              : reason === 24
                ? 'skipped'
                : 'refused';
          return [id, { state, reason, why, crc32 }];
        }),
      ),
    }),
  );

// Open-XY builder ZIPs (open-xy.com's download: os.ldr, content/..., build.json, layout.json, and with the loader
// open-xy/modules/<id>.xymod and open-xy/settings.json;
// open-xy-upstream builder/app.mjs). Parsed and checked on the host before anything goes to the OP-XY; the same rules
// as clients/python/src/xy_forever/open_xy_zip.py (firmware-parity.spec.ts).
import { hex, sha256 } from './client.ts';
import { depthRefusal } from './depth.ts';
import { MAX_IMAGE, firmwareRefusal } from './firmware.ts';
import { layoutNumbers, settingsRefusal, xymodRefusal } from './open-xy-mods.ts';
import type { ModNumbers } from './open-xy-mods.ts';
import { LIBRARY_ROOT } from './paths.ts';
import { TRANSPORT, crc32 } from './v1.ts';

/** Stock OS 1.2.1 os.ldr SHA-256 (protocol/v1.json, generated into v1.ts). */
export const STOCK_SHA256: string = TRANSPORT.stockOsLdrSha256.value;
const BUILD_FORMAT = 'opxy-kit-build/1';
const LAYOUT_FORMAT = 'opxy-layout/1';
const PROFILE = 'opxy-1.2.1';
const MAX_MEMBERS = 4096;
const MAX_TOTAL_BYTES = 32 * 1024 * 1024;
const MAX_META_BYTES = 256 * 1024;
const MAX_CONTENT_FILE = 4 * 1024 * 1024;
const MAX_LIST_PATH = 160;
const HEX64 = /^[0-9a-f]{64}$/;
const CATALOG = 'content/op1_factory.json';
const MODULE = /^open-xy\/modules\/([^/]+)\.xymod$/;
const MOD_SETTINGS = 'open-xy/settings.json';

/** True when data starts with a ZIP local-header or empty-archive signature (PK\x03\x04 or PK\x05\x06). */
export function isZipData(data: Uint8Array): boolean {
  return (
    data.length >= 4 &&
    data[0] === 0x50 &&
    data[1] === 0x4b &&
    ((data[2] === 0x03 && data[3] === 0x04) || (data[2] === 0x05 && data[3] === 0x06))
  );
}

/** A checked Open-XY builder ZIP ready to upload as a library entry with its own content/. */
export interface OpenXyBundle {
  /** Open-XY's version from build.json (e.g. '0.0.8'), with ' beta' after it when build.json's channel is beta; '' if
   * absent. */
  readonly version: string;
  /** The interface it offers mods (build.json's interface, e.g. '1.1'), or '' if absent. */
  readonly interface: string;
  readonly osLdr: Uint8Array;
  /** Content files relative to /yaffs2/content/ (e.g. 'op1_factory.json', 'display/fm2op.svg'), sorted bytewise. */
  readonly content: ReadonlyMap<string, Uint8Array>;
  /** It loads mods from files: its ZIP has files for open-xy/. */
  readonly loader: boolean;
  /** Loadable mods by ID: each one's .xymod package. Empty for a build without the loader. */
  readonly mods: ReadonlyMap<string, Uint8Array>;
  /** @internal The numbers layout.json has for them. */
  readonly numbers: ReadonlyMap<string, ModNumbers>;
  /** Machine ids from layout.json's selected list, or [] when layout.json is absent. */
  readonly machines: readonly string[];
  /** Extension ids from layout.json's extensions list, or [] when layout.json is absent. */
  readonly extensions: readonly string[];
  readonly contentBytes: number;
  readonly totalBytes: number;
}

const order = (a: string, b: string): number => (a < b ? -1 : a > b ? 1 : 0);

function fail(reason: string): never {
  throw new Error(reason);
}

async function inflateRaw(compressed: Uint8Array, expectedSize: number): Promise<Uint8Array> {
  const copy = new Uint8Array(compressed.byteLength);
  copy.set(compressed);
  const stream = new Blob([copy]).stream().pipeThrough(new DecompressionStream('deflate-raw'));
  const reader = stream.getReader();
  const chunks: Uint8Array[] = [];
  let total = 0;
  for (;;) {
    const { done, value } = await reader.read();
    if (done) break;
    total += value.byteLength;
    if (total > expectedSize) {
      await reader.cancel();
      fail('the ZIP file is damaged (a file expands past its declared size).');
    }
    chunks.push(value);
  }
  const out = new Uint8Array(total);
  let at = 0;
  for (const chunk of chunks) {
    out.set(chunk, at);
    at += chunk.byteLength;
  }
  return out;
}

/** Extracts regular files from a ZIP (STORED or DEFLATE), checking headers, sizes, bounds and CRC-32. */
async function readZipMembers(data: Uint8Array): Promise<Map<string, Uint8Array>> {
  if (data.length < 22) fail('it is not a ZIP file.');
  const view = new DataView(data.buffer, data.byteOffset, data.byteLength);
  const names = new TextDecoder('utf-8', { fatal: true });
  let end = -1;
  for (let i = data.length - 22; i >= Math.max(0, data.length - 22 - 0xffff); i--) {
    if (view.getUint32(i, true) === 0x06054b50 && view.getUint16(i + 20, true) === data.length - (i + 22)) {
      end = i;
      break;
    }
  }
  if (end < 0) fail('it is not a usable ZIP file (missing end record).');
  const disk = view.getUint16(end + 4, true);
  const cdDisk = view.getUint16(end + 6, true);
  const diskEntries = view.getUint16(end + 8, true);
  const count = view.getUint16(end + 10, true);
  const cdSize = view.getUint32(end + 12, true);
  const cdOffset = view.getUint32(end + 16, true);
  if (disk !== 0 || cdDisk !== 0 || diskEntries !== count || count === 0xffff || cdOffset === 0xffffffff)
    fail('it is not a supported ZIP file (multi-disk or ZIP64).');
  if (count > MAX_MEMBERS) fail(`the ZIP file has more than ${MAX_MEMBERS} entries.`);
  if (cdOffset + cdSize > end) fail('the ZIP file is damaged (central directory out of bounds).');

  const out = new Map<string, Uint8Array>();
  let at = cdOffset;
  let totalUnpacked = 0;
  for (let n = 0; n < count; n++) {
    if (at + 46 > cdOffset + cdSize || view.getUint32(at, true) !== 0x02014b50)
      fail('the ZIP file is damaged (central directory).');
    const flags = view.getUint16(at + 8, true);
    const method = view.getUint16(at + 10, true);
    const expectedCrc = view.getUint32(at + 16, true);
    const packed = view.getUint32(at + 20, true);
    const size = view.getUint32(at + 24, true);
    const nameLen = view.getUint16(at + 28, true);
    const extraLen = view.getUint16(at + 30, true);
    const commentLen = view.getUint16(at + 32, true);
    const local = view.getUint32(at + 42, true);
    if (at + 46 + nameLen + extraLen + commentLen > cdOffset + cdSize)
      fail('the ZIP file is damaged (truncated entry).');
    let name: string;
    try {
      name = names.decode(data.subarray(at + 46, at + 46 + nameLen));
    } catch {
      fail('the ZIP file has a non-UTF-8 filename.');
    }
    at += 46 + nameLen + extraLen + commentLen;
    if (name.endsWith('/')) {
      if (size !== 0 || packed !== 0) fail(`the ZIP file is damaged (${name} is a non-empty folder entry).`);
      continue;
    }
    if (out.has(name)) fail(`the ZIP file lists ${name} more than once.`);
    if ((flags & 1) !== 0) fail(`the ZIP file is encrypted (${name}).`);
    if (method !== 0 && method !== 8) fail(`the ZIP file uses an unsupported compression method for ${name}.`);
    const maxForMember =
      name === 'os.ldr'
        ? MAX_IMAGE
        : name === 'build.json' || name === 'layout.json'
          ? MAX_META_BYTES
          : MAX_CONTENT_FILE;
    if (size > maxForMember) fail(`${name} is too large (${size.toLocaleString('en-US')} bytes).`);
    totalUnpacked += size;
    if (totalUnpacked > MAX_TOTAL_BYTES) fail('the ZIP file is larger than an Open-XY build can be.');
    if (local + 30 > cdOffset || view.getUint32(local, true) !== 0x04034b50)
      fail(`the ZIP file is damaged (missing local header for ${name}).`);
    const localStart = local + 30 + view.getUint16(local + 26, true) + view.getUint16(local + 28, true);
    if (localStart + packed > cdOffset) fail(`the ZIP file is truncated (${name}).`);
    const raw = data.subarray(localStart, localStart + packed);
    let body: Uint8Array;
    if (method === 0) {
      if (packed !== size) fail(`the ZIP file is damaged (size mismatch for ${name}).`);
      body = raw;
    } else {
      try {
        body = await inflateRaw(raw, size);
      } catch (error) {
        fail(`could not unpack ${name} (${(error as Error).message}).`);
      }
      if (body.length !== size) fail(`the ZIP file is damaged (unpacked size mismatch for ${name}).`);
    }
    if (crc32(body) >>> 0 !== expectedCrc) fail(`the ZIP file is damaged (CRC mismatch for ${name}).`);
    out.set(name, body);
  }
  return out;
}

function asObject(value: unknown, label: string): Record<string, unknown> {
  if (value === null || typeof value !== 'object' || Array.isArray(value)) fail(`${label} must be a JSON object.`);
  return value as Record<string, unknown>;
}

function parseJsonObject(bytes: Uint8Array, label: string): Record<string, unknown> {
  try {
    return asObject(JSON.parse(new TextDecoder('utf-8', { fatal: true }).decode(bytes)), label);
  } catch (error) {
    fail(`${label} is not valid JSON (${(error as Error).message}).`);
  }
}

/** Validates a content/<rel> path against XY Forever's files.sha256, content-switch, and depth rules. */
function checkContentPath(rel: string): void {
  const listed = `content/${rel}`;
  if (!rel || listed.length > MAX_LIST_PATH) fail(`content path is empty or too long: ${listed}.`);
  if (!/^[\x20-\x7e]+$/.test(rel) || /[\\:"]/.test(rel)) fail(`content path has unsupported characters: ${listed}.`);
  if (/bootloader/i.test(rel)) fail(`content path is not allowed: ${listed}.`);
  const parts = rel.split('/');
  if (parts.some((part) => !part || part === '.' || part === '..' || /[. ]$/.test(part)))
    fail(`content path is not usable: ${listed}.`);
  const first = parts[0]!.toLowerCase();
  if (first === 'dlc' || first === 'user') fail(`content path may not touch ${first}/: ${listed}.`);
  const deep = depthRefusal(`${LIBRARY_ROOT}/x/${listed}`);
  if (deep) fail(`content path is too deep for the OP-XY (${listed}: at most 2 subfolders inside content/).`);
}

function stringList(value: unknown, label: string): string[] {
  if (value === undefined) return [];
  if (!Array.isArray(value) || !value.every((v) => typeof v === 'string')) fail(`${label} must be a list of names.`);
  return value as string[];
}

/**
 * Parses and checks an Open-XY builder ZIP (downloaded from open-xy.com). Throws an Error with a plain reason if the
 * archive is not a valid Open-XY build on stock OS 1.2.1.
 */
export async function parseOpenXyZip(data: Uint8Array): Promise<OpenXyBundle> {
  const members = await readZipMembers(data);
  const buildBytes = members.get('build.json');
  if (!buildBytes) fail('it is not an Open-XY build ZIP (missing build.json).');
  const build = parseJsonObject(buildBytes, 'build.json');
  if (build['format'] !== BUILD_FORMAT)
    fail(`unsupported Open-XY build format (${String(build['format'] ?? 'missing')}).`);
  if (build['source_sha256'] !== STOCK_SHA256) fail('this Open-XY build was not built from stock OP-XY OS 1.2.1.');

  let version = '';
  if (build['version'] !== undefined) {
    if (
      typeof build['version'] !== 'string' ||
      !build['version'].trim() ||
      build['version'].length > 31 ||
      !/^[\x20-\x7e]+$/.test(build['version']) ||
      build['version'].includes('=')
    )
      fail('build.json has an invalid version.');
    version = build['version'].trim();
  }
  if (build['channel'] === 'beta' && !/beta/i.test(version) && version.length <= 26) version = `${version} beta`.trim();
  const offers = build['interface'];

  const filesObj = asObject(build['files'], 'build.json files');
  const expected = new Map<string, string>();
  for (const [path, digest] of Object.entries(filesObj)) {
    if (typeof digest !== 'string' || !HEX64.test(digest)) fail(`build.json has an invalid hash for ${path}.`);
    if (path !== 'os.ldr' && !path.startsWith('content/') && !MODULE.test(path) && path !== MOD_SETTINGS)
      fail(`build.json lists an unsupported file: ${path}.`);
    expected.set(path, digest);
  }
  if (!expected.has('os.ldr')) fail('the Open-XY build ZIP is missing os.ldr.');
  if (!expected.has(CATALOG)) fail('the Open-XY build ZIP is missing content/op1_factory.json.');

  const allowed = new Set<string>([...expected.keys(), 'build.json', 'layout.json']);
  const extras = [...members.keys()].filter((name) => !allowed.has(name)).sort(order);
  if (extras.length) fail(`the ZIP contains unexpected files: ${extras.slice(0, 5).join(', ')}.`);

  const missing = [...expected.keys()].filter((name) => !members.has(name)).sort(order);
  if (missing.length) fail(`the Open-XY build ZIP is missing ${missing.slice(0, 5).join(', ')}.`);

  for (const [path, want] of expected) {
    const body = members.get(path)!;
    if (hex(await sha256(body)) !== want) fail(`${path} does not match its SHA-256 in build.json.`);
  }

  const osLdr = members.get('os.ldr')!;
  const whyImage = firmwareRefusal(osLdr);
  if (whyImage) fail(`its os.ldr is not a usable OP-XY firmware: ${whyImage}`);

  const mods = new Map<string, Uint8Array>();
  for (const path of [...expected.keys()].sort(order)) {
    const id = MODULE.exec(path)?.[1];
    const why = id
      ? xymodRefusal(members.get(path)!, id)
      : path === MOD_SETTINGS
        ? settingsRefusal(members.get(path)!)
        : null;
    if (why) fail(`${path} can't be used: ${why}.`);
    if (id) mods.set(id, members.get(path)!);
  }

  let machines: string[] = [];
  let numbers: ReadonlyMap<string, ModNumbers> = new Map();
  let extensions: string[] = [];
  const layoutBytes = members.get('layout.json');
  if (layoutBytes) {
    const layout = parseJsonObject(layoutBytes, 'layout.json');
    if (layout['format'] !== LAYOUT_FORMAT)
      fail(`unsupported Open-XY layout format (${String(layout['format'] ?? 'missing')}).`);
    if (layout['profile'] !== undefined && layout['profile'] !== PROFILE)
      fail(`this Open-XY build targets ${String(layout['profile'])}, not ${PROFILE}.`);
    machines = stringList(layout['selected'], 'layout.json selected');
    numbers = layoutNumbers(layout['machines'], mods.keys());
    extensions = stringList(layout['extensions'], 'layout.json extensions');
  }

  const contentPaths = [...expected.keys()]
    .filter((p) => p.startsWith('content/'))
    .map((p) => p.slice('content/'.length))
    .sort(order);
  if (contentPaths.length + 2 > MAX_MEMBERS) fail('the Open-XY build has too many content files.');
  const content = new Map<string, Uint8Array>();
  let contentBytes = 0;
  for (const rel of contentPaths) {
    checkContentPath(rel);
    const body = members.get(`content/${rel}`)!;
    content.set(rel, body);
    contentBytes += body.length;
  }

  return {
    version,
    interface: typeof offers === 'string' && /^\d{1,3}\.\d{1,3}$/.test(offers) ? offers : '',
    osLdr,
    content,
    loader: [...expected.keys()].some((path) => path.startsWith('open-xy/')),
    mods,
    numbers,
    machines,
    extensions,
    contentBytes,
    totalBytes: osLdr.length + contentBytes,
  };
}

/** Suggested name for a new Open-XY entry: "Open-XY", or "Open-XY 2" and so on when names taken have it. Never with the
 * version, which the menu and the website show after the name; the bundle is only there for sites that already pass it. */
export function defaultOpenXyName(
  _bundle: Pick<OpenXyBundle, 'version' | 'loader'>,
  taken: Iterable<string> = [],
): string {
  return freeOpenXyName(taken);
}

function freeOpenXyName(taken: Iterable<string>): string {
  const used = new Set([...taken].map((name) => name.toLowerCase()));
  for (let n = 1; ; ++n) {
    const name = n === 1 ? 'Open-XY' : `Open-XY ${n}`;
    if (!used.has(name.toLowerCase())) return name;
  }
}

/** The name an entry has once a build is put in its place, taken being the other entries' names: its own, but one that is
 * only Open-XY and a version (what a new entry was called before) becomes the default name. */
export const updatedOpenXyName = (name: string, taken: Iterable<string>): string =>
  /^Open-XY (\d+(\.\d+)+([-+][0-9A-Za-z.+-]+)?( beta)?|beta)$/.test(name) ? freeOpenXyName(taken) : name;

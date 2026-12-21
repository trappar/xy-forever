// The pure parts of the app (no DOM, no device): the saved configuration, mod grouping, path rules,
// and the plain-words summaries. Unit tested in test/model.test.ts.
import { MAX_FOLDERS, PROTECTED_NAMES, WRITE_ROOTS, contentStateHead, foldersOf, inWriteArea } from 'xy-forever';
import type { HeldPackage } from 'xy-forever/experimental';

export const CONTENT_STATE = '/yaffs2/xy-forever/content-state.json';
export const CONTENT_STATE_OLD = '/yaffs2/xy-forever/content-state.json.old';

/** The write rule in plain words (since protocol 1.13): all of /yaffs2 except the protected names; #513: and /fat32. */
export const WRITE_RULE = `under ${WRITE_ROOTS.join(' and ')}, never ${PROTECTED_NAMES.join(' or ')} (or inside it)`;

const head = (text: string): Record<string, string> | null => contentStateHead(new TextEncoder().encode(text));

/** key=value lines (LF or CRLF; # comments; the last of a duplicate key wins). */
export function parseKeyValues(text: string): Record<string, string> {
  const out: Record<string, string> = {};
  for (const raw of text.split('\n')) {
    const line = raw.replace(/\r$/, '').trim();
    const eq = line.indexOf('=');
    if (line.startsWith('#') || eq <= 0) continue;
    out[line.slice(0, eq).trim()] = line.slice(eq + 1).trim();
  }
  return out;
}

/** The saved Mods selection and build bookkeeping. */
export interface SavedConfig {
  readonly base: string | null;
  readonly profile: string | null;
  readonly generation: string | null;
  readonly unverified: boolean;
  readonly safe: boolean;
  /** The library slot the mods were built into, null: not built yet. */
  readonly slot: string | null;
  /** The mod ids that are on. */
  readonly mods: readonly string[];
  readonly raw: Readonly<Record<string, string>>;
}

export function parseConfig(text: string): SavedConfig {
  const raw = parseKeyValues(text);
  const opt = (k: string): string | null => (raw[k] ?? '') || null;
  return {
    base: opt('base'),
    profile: opt('profile'),
    generation: opt('generation'),
    unverified: raw['unverified'] === '1',
    safe: raw['safe'] === '1',
    slot: opt('slot'),
    mods: (raw['mods'] ?? '')
      .split(',')
      .map((s) => s.trim())
      .filter(Boolean),
    raw,
  };
}

/** The saved configuration in plain words. */
export function configText(config: SavedConfig | null): string {
  if (!config) return 'No mods saved: the OP-XY boots its official firmware setup.';
  const on = config.mods.length
    ? `${config.mods.length} mod${config.mods.length === 1 ? '' : 's'} on (${config.mods.join(', ')})`
    : 'all mods off';
  const built = config.slot ? `built into library entry ${config.slot}` : 'not built yet';
  return `${on}, ${built}.`;
}

/** content-state.json in plain words: no file or official, installed, switching (a cut switch). */
export function contentText(text: string | null, oldExists: boolean): string {
  if (text === null) return oldExists ? 'Needs repair: a content switch did not finish.' : 'Official content.';
  const s = head(text);
  if (s === null) return 'Unknown content state (not a content-state record).';
  if (s['state'] === 'installed') return `Mod content installed for ${s['entry'] ?? 'an unknown entry'}.`;
  if (s['state'] === 'switching')
    return `Needs repair: the switch to ${s['target'] ?? 'another entry'} did not finish.`;
  if (s['state'] === 'official' || !s['state']) return 'Official content.';
  return `Unknown content state "${s['state']}".`;
}

/** #204: the library entry whose mod content is installed while another entry is the default (xyf dev booted it once;
 * the next plain start goes back to the saved mods), or null. */
export function bootedOnce(content: string | null, defaultId: string | null): string | null {
  const s = (content !== null && head(content)) || {};
  return s['state'] === 'installed' && s['entry'] && s['entry'] !== defaultId ? s['entry'] : null;
}

/** Package kinds in the device menu's order (GUIDE: synths, drums, samplers, effects, players, extensions). */
const KINDS = ['synth', 'drum', 'sample', 'effect', 'player', 'extension'] as const;
type Kind = (typeof KINDS)[number] | 'other';
const KIND_LABEL: Readonly<Record<Kind, string>> = {
  synth: 'Synths',
  drum: 'Drums',
  sample: 'Samplers',
  effect: 'Effects',
  player: 'Players',
  extension: 'Extensions',
  other: 'Other',
};

interface ModRow {
  /** The folder name on the device (what removePackage takes). */
  readonly folder: string;
  /** The mod ID in the saved selection and in mods.apply's machines/extensions. */
  readonly id: string;
  readonly name: string;
  readonly kind: Kind;
  readonly extension: boolean;
  readonly order: number;
  readonly version: string;
  readonly bytes: number;
  readonly complete: boolean;
  /** On in the saved configuration; null when it could not be read. */
  readonly on: boolean | null;
}

export interface ModGroup {
  readonly kind: Kind;
  readonly label: string;
  readonly rows: readonly ModRow[];
}

/** One held package as a mod row; null for the base package (not a mod). */
function modRow(p: HeldPackage, config: SavedConfig | null | undefined): ModRow | null {
  const type = p.info['type'];
  if (p.name === 'base' || type === 'base') return null;
  const machine = (p.info['machine'] ?? '').toLowerCase();
  const kind: Kind = (KINDS as readonly string[]).includes(machine)
    ? (machine as Kind)
    : p.name.startsWith('ext-')
      ? 'extension'
      : 'other';
  const extension = kind === 'extension';
  const id = p.info['id'] || (extension ? p.name.replace(/^ext-/, '') : p.name);
  return {
    folder: p.name,
    id,
    name: p.info['name'] || p.name,
    kind,
    extension,
    order: Number(p.info['order'] ?? 0) || 0,
    version: p.info['version'] ?? '',
    bytes: p.bytes,
    complete: p.complete,
    on: config === undefined ? null : (config?.mods.includes(id) ?? false),
  };
}

/** Groups packages by kind (menu order), each group by name; empty groups left out. */
export function groupMods(packages: readonly HeldPackage[], config: SavedConfig | null | undefined): ModGroup[] {
  const rows = packages.map((p) => modRow(p, config)).filter((r): r is ModRow => r !== null);
  const order: readonly Kind[] = [...KINDS, 'other'];
  return order
    .map((kind) => ({
      kind,
      label: KIND_LABEL[kind],
      rows: rows.filter((r) => r.kind === kind).sort((a, b) => a.name.localeCompare(b.name)),
    }))
    .filter((g) => g.rows.length > 0);
}

// ---- Paths ------------------------------------------------------------------------------------------

/** The top of the Files page: the two storages, named as MTP names them (#513). */
export const TOP = '/';
export const STORAGES = [
  { name: 'system', path: '/yaffs2' },
  { name: 'user', path: '/fat32' },
] as const;

/** The storage path is in, or undefined (TOP, or outside both). */
export const storageOf = (path: string) => STORAGES.find((s) => path === s.path || path.startsWith(`${s.path}/`));

/** dir + '/' + name, without doubled slashes; in TOP, a storage's name gives its path. */
export function joinPath(dir: string, name: string): string {
  if (dir === TOP) return STORAGES.find((s) => s.name === name)?.path ?? `/${name}`;
  return `${dir.replace(/\/+$/, '')}/${name.replace(/^\/+/, '')}`;
}

/** The parent folder: a storage's is TOP, and nothing is above TOP. */
export function parentOf(path: string): string {
  const storage = storageOf(path);
  const cut = path.replace(/\/+$/, '').lastIndexOf('/');
  return storage && path.length > storage.path.length && cut >= storage.path.length ? path.slice(0, cut) : TOP;
}

/** Whether a folder's contents can be changed (the client's inWriteArea for a name inside it). */
export function folderWritable(dir: string): boolean {
  return inWriteArea(`${dir.replace(/\/+$/, '')}/x`);
}

/**
 * Why the device would refuse a change at path, in plain words; null: allowed. Uses the
 * client's inWriteArea and the depth rule (#124: folder: path is a new folder, else a file); the
 * device checks again and stays the authority.
 */
export function changeRefusal(path: string, folder = false): string | null {
  if (inWriteArea(path)) {
    return foldersOf(path, folder) <= MAX_FOLDERS
      ? null
      : `That is more than ${MAX_FOLDERS} folders below /yaffs2: deeper hangs the dev menu's file transfer.`;
  }
  if (!WRITE_ROOTS.some((r) => path.startsWith(r)))
    return `Only files under ${WRITE_ROOTS.join(' and ')} can be changed.`;
  if (inWriteArea(path.replace(/^\/yaffs2\//, '/yaffs2/x/')))
    return `${PROTECTED_NAMES.join(' and ')} (and what is inside it) are never changed by hand.`;
  return 'That name is not allowed (empty, "." or "..").';
}

/** A name typed by the user for a new file or folder: one path part, no slash. */
export function nameProblem(name: string): string | null {
  if (!name.trim()) return 'Type a name.';
  if (name.includes('/')) return 'A name cannot contain "/".';
  if (name === '.' || name === '..') return 'That name is not allowed.';
  return null;
}

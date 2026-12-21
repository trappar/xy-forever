// The pure parts of the app (no DOM, no device): path rules and the plain-words summaries. Unit tested in test/model.test.ts.
import { MAX_FOLDERS, PROTECTED_NAMES, WRITE_ROOTS, contentStateHead, foldersOf, inWriteArea } from 'xy-forever';

export { CONTENT_STATE, CONTENT_STATE_OLD } from 'xy-forever';

/** The write rule in plain words (since protocol 1.13): all of /yaffs2 except the protected names; #513: and /fat32. */
export const WRITE_RULE = `under ${WRITE_ROOTS.join(' and ')}, never ${PROTECTED_NAMES.join(' or ')} (or inside it)`;

const head = (text: string): Record<string, string> | null => contentStateHead(new TextEncoder().encode(text));

/** content-state.json in plain words: no file or official, installed, switching (a cut switch). */
export function contentText(text: string | null, oldExists: boolean): string {
  if (text === null) return oldExists ? 'Needs repair: a content switch did not finish.' : 'Official content.';
  const s = head(text);
  if (s === null) return 'Unknown content state (not a content-state record).';
  if (s['state'] === 'installed') return `Content installed for ${s['entry'] ?? 'an unknown entry'}.`;
  if (s['state'] === 'switching')
    return `Needs repair: the switch to ${s['target'] ?? 'another entry'} did not finish.`;
  if (s['state'] === 'official' || !s['state']) return 'Official content.';
  return `Unknown content state "${s['state']}".`;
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

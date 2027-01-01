// The outer header is a preview only. The device checks the package before publishing anything.
import type { CallOptions, Client, DirEntry } from './client.ts';
import { orMissing } from './errors.ts';
import { XYF_ROOT } from './paths.ts';

export const INBOX = `${XYF_ROOT}/inbox`;
export const TFW_HEAD = 0x80 + 0x9c + 32;

export const magic = (head: Uint8Array, at: number, a: number, b: number): boolean =>
  head.length >= at + 4 && head[at] === a && head[at + 1] === b && head[at + 2] === 0xca && head[at + 3] === 0xfe;

/** The firmware inbox and deletion of any base arrived together in protocol 1.49. */
export function firmwareInboxSupported(clientOrProtocol: Client | string): boolean {
  const proto = typeof clientOrProtocol === 'string' ? clientOrProtocol : clientOrProtocol.info.proto;
  return proto.startsWith('1.') && Number(proto.slice(2)) >= 49;
}

/** Files visible to the device firmware inbox (firmware_inbox::archive_name). */
export const inboxFirmwareFile = (file: DirEntry) =>
  file.kind === 'file' &&
  file.name.length <= 63 &&
  /^[\x20-\x7e]+\.tfw$/i.test(file.name) &&
  !/[/\\:]|bootloader/i.test(file.name);

/** The provisional library identity of an OP-XY firmware .tfw. Returns null for a sound pack or malformed header. */
export function firmwareTfw(head: Uint8Array) {
  return head.length < TFW_HEAD ? null : firmwarePreview(head);
}

// The device can display and remove even a truncated upload if the outer version is readable.
export function firmwarePreview(head: Uint8Array) {
  if (head.length < 0x45 || !magic(head, 0, 0xba, 0xbe) || !magic(head, 64, 0xbe, 0xef) || head[68] !== 1) return null;
  const view = new DataView(head.buffer, head.byteOffset, head.byteLength);
  const parts = [8, 10, 12].map((at) => view.getUint16(at, true));
  const build = view.getUint16(14, true);
  const version = parts.join('.') + (build ? `+${build}` : '');
  if (build) parts.push(build);
  const id = 'opxy-' + parts.join(build || parts.some((n) => n > 9) ? '-' : '');
  return { id, name: `OP-XY ${version}`, version };
}

export async function inboxFiles(client: Client, options: CallOptions) {
  return orMissing(client.listDir(INBOX, options), []);
}

/** The first bytes of a listed inbox file; null when it is gone since the listing (the menu removes a copy of a pack
 * the OP-XY has on its own, at any time). */
export async function inboxHead(client: Client, file: DirEntry, options: CallOptions): Promise<Uint8Array | null> {
  if (!file.size) return new Uint8Array();
  const path = `${INBOX}/${file.name}`;
  return orMissing(client.readRange(path, 0, Math.min(TFW_HEAD, file.size), options), null);
}

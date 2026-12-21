// Free space on the OP-XY's two storages (storage.space): the system storage (/yaffs2: XY Forever, firmware, sound
// packs) and, from protocol 1.44, the user storage (/fat32: projects, samples, presets), as the Files page names them.
import type { CallOptions, Client } from './client.ts';
import { COMMANDS } from './v1.ts';

export type StorageName = 'system' | 'user';

const STORAGE: Readonly<Record<StorageName, number>> = { system: 0, user: 1 };

/** The device answers storage.space for the user storage too (protocol 1.44 and later). */
export function userSpaceAnswered(client: Client): boolean {
  const { hello } = client.info;
  const [major = 0, minor = 0] = hello.proto.split('.').map(Number);
  return hello.answers(COMMANDS['storage.space'].type) && (major > 1 || (major === 1 && minor >= 44));
}

/** Free bytes on one storage. 'user' needs userSpaceAnswered: an older device refuses it (bad_request). */
export async function freeSpace(
  client: Client,
  storage: StorageName = 'system',
  options?: CallOptions,
): Promise<number> {
  const request = storage === 'system' ? { version: 1 } : { version: 1, storage: STORAGE[storage] };
  const r = await client.call('storage.space', request, options);
  return r.free_high * 2 ** 32 + r.free_low;
}

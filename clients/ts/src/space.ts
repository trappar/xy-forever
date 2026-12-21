// Free space on the OP-XY's two storages (storage.space): the system storage (/yaffs2: XY Forever, firmware, sound
// packs) and the user storage (/fat32: projects, samples, presets), as the Files page names them.
import type { CallOptions, Client } from './client.ts';

export type StorageName = 'system' | 'user';

const STORAGE: Readonly<Record<StorageName, number>> = { system: 0, user: 1 };

/** Free bytes on one storage. */
export async function freeSpace(
  client: Client,
  storage: StorageName = 'system',
  options?: CallOptions,
): Promise<number> {
  const request = storage === 'system' ? { version: 1 } : { version: 1, storage: STORAGE[storage] };
  const r = await client.call('storage.space', request, options);
  return r.free_high * 2 ** 32 + r.free_low;
}

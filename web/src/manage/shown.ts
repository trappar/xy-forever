// What the pages and the sidebar show of the OP-XY, kept right through a change: read again after it (reread), or shown at
// once while it is saved (showChange, rereadStopped).
import { errorText, queryClient } from '@/link/device.ts';
import { notice } from '@/app/notice.ts';

/** After a change: what the pages and the sidebar show, read again (files: every folder the Files page listed). */
export const reread = (
  ...keys: ('packs' | 'firmware' | 'space' | 'device' | 'files' | 'settings' | 'mods' | 'old-mods')[]
): Promise<void[]> => Promise.all(keys.map((key) => queryClient.invalidateQueries({ queryKey: [key] })));

type Shown = 'packs' | 'firmware' | 'settings' | 'mods';
/** Reads a change shown at once stopped: read again once every change is saved (rereadStopped). */
const stopped = new Set<Shown>();
/** Changes are shown in the order they were made. */
let showing: Promise<void> = Promise.resolve();

/**
 * A change shown at once in what keys hold (show: the cached data changed), then saved (save: its mutation, in the
 * device scope after any earlier one). A read of keys under way is stopped first: its answer, from before the change,
 * would put the row back; rereadStopped reads it again once saved.
 */
export function showChange(keys: readonly Shown[], show: () => void, save: () => void): void {
  showing = showing
    .then(async () => {
      const reading = keys.filter((key) => queryClient.isFetching({ queryKey: [key] }) > 0);
      for (const key of reading) stopped.add(key);
      await Promise.all(reading.map((key) => queryClient.cancelQueries({ queryKey: [key] })));
      show();
      save();
    })
    .catch((error: unknown) => notice(errorText(error), 'error'));
}

/** At the end of a save: the reads a shown change stopped, and wrong (what a refused one showed), read again once no
 * other save waits (the OP-XY then has every change). */
export async function rereadStopped(...wrong: Shown[]): Promise<void> {
  for (const key of wrong) stopped.add(key);
  if (queryClient.isMutating() > 1 || !stopped.size) return; // (the save calling this one counts)
  const keys = [...stopped];
  stopped.clear();
  await reread(...keys);
}

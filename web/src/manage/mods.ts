// The Mods page's data: Open-XY's mod files on the OP-XY with its settings.json and the last start's status files
// (installedMods), and a mod switched on or off: shown at once and saved to settings.json; Open-XY reads it at its next
// start. Switches made while a save runs go together in the next one (a write takes the OP-XY a moment).
import { MutationObserver, useQuery } from '@tanstack/react-query';
import { findOldMods, installedMods, setMods } from 'xy-forever/app';
import type { InstalledMods, OldModList } from 'xy-forever/app';
import { isXyfError } from 'xy-forever';
import { device, queryClient } from '@/link/device.ts';
import { reread, rereadStopped, showChange } from '@/manage/shown.ts';

export const useMods = () =>
  useQuery({ queryKey: ['mods'], queryFn: ({ signal }) => installedMods(device(), { signal }) });

/** What Open-XY's old installs copied into content/: loaded only on the Mods page, after the mods. */
export const oldModList = async (): Promise<OldModList> =>
  (await import('../../../clients/python/src/xy_forever/old_mod_files.json')).default;
export const useOldMods = (enabled: boolean) =>
  useQuery({
    queryKey: ['old-mods'],
    enabled,
    queryFn: async ({ signal }) => findOldMods(device(), await oldModList(), { signal }),
  });

/** Switches shown and not sent yet, by mod. */
let unsent = new Map<string, boolean>();
/** The settings shown before the first switch in unsent: what the OP-XY has once every earlier save is done. */
let unsentBefore: InstalledMods['settings'] | null = null;

const showSettings = (settings: InstalledMods['settings']): void => {
  queryClient.setQueryData<InstalledMods>(['mods'], (mods) => mods && { ...mods, settings });
};

async function sendUnsent(): Promise<void> {
  const changes = unsent,
    before = unsentBefore;
  unsent = new Map();
  unsentBefore = null;
  if (!changes.size) return; // sent with an earlier save
  try {
    if (!(await setMods(device(), changes))) throw new Error('Not saved: these mod settings are from a newer Open-XY.');
  } catch (error) {
    unsent = new Map(); // made on top of a change that failed
    unsentBefore = null;
    if (before) showSettings(before); // at once: a booting OP-XY reads nothing more
    if (!isXyfError(error, 'booting', 'disconnected')) await reread('mods');
    throw error;
  }
  void reread('files');
  void rereadStopped();
}

export function switchMod(id: string, enabled: boolean): void {
  showChange(
    ['mods'],
    () => {
      const shown = queryClient.getQueryData<InstalledMods>(['mods'])?.settings;
      if (shown) {
        if (!unsent.size) unsentBefore = shown;
        const on = new Set(shown.on);
        if (enabled) on.add(id);
        else on.delete(id);
        showSettings({ state: 'ok', on });
      }
      unsent.set(id, enabled);
    },
    () => void new MutationObserver(queryClient, { mutationFn: sendUnsent }).mutate().catch(() => {}), // (notice)
  );
}

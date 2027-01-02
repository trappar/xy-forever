// The Mods page's data: Open-XY's mod files on the OP-XY with its settings.json and the last start's status files
// (installedMods), and a mod switched on or off: shown at once and kept on the OP-XY for its next boot, with its menu's
// own changes (switchMods; an older XY Forever changes settings.json at once). Switches made while a save runs go together in the next one (a write takes the OP-XY a moment).
import { MutationObserver, useQuery } from '@tanstack/react-query';
import { installedMods, isXyfError, switchMods } from 'xy-forever';
import type { Client, InstalledMods, ModFile } from 'xy-forever';
import { findOldMods, loadsMods, onAtLastStart } from 'xy-forever/app';
import type { OldModList } from 'xy-forever/app';
import { device, queryClient } from '@/link/device.ts';
import { bytesText } from '@/lib/size.ts';
import { useLibrary } from '@/manage/data.ts';
import { reread, rereadStopped, showChange } from '@/manage/shown.ts';

export const useMods = (enabled = true) =>
  useQuery({ queryKey: ['mods'], enabled, queryFn: ({ signal }) => installedMods(device(), { signal }) });

/** Whether the site has the Mods page: only while the startup firmware loads mods, as the menu's home has its row.
 * undefined until that is read. */
export function useModsPage(enabled = true): boolean | undefined {
  const lib = useLibrary(enabled).data;
  const startup = lib?.entries.find(({ id }) => id === lib.saved.base);
  const mods = useMods(enabled && loadsMods(startup, undefined) !== false).data;
  return lib && loadsMods(startup, mods?.files.length);
}

/** How many mods are on, of how many (the sidebar's count): the Mods page's switches, those waiting for the next boot
 * too, without the mods that boot deletes (as the menu counts them). */
export const modsOn = ({ files, settings, deleting }: Pick<InstalledMods, 'files' | 'settings' | 'deleting'>) => {
  let on = 0,
    total = 0;
  for (const { id } of files) {
    if (deleting.has(id)) continue;
    ++total;
    if (settings.on.has(id)) ++on;
  }
  return { on, total };
};

/** What Open-XY's old installs copied into content/: loaded only on the Mods page, after the mods. */
export const oldModList = async (): Promise<OldModList> =>
  (await import('../../../clients/python/src/xy_forever/old_mod_files.json')).default;
export const useOldMods = (enabled: boolean) =>
  useQuery({
    queryKey: ['old-mods'],
    enabled,
    queryFn: async ({ signal }) => findOldMods(device(), await oldModList(), { signal }),
  });

/** What the Mods page can list, in the order and by the names of the menu's Mods page; kind: the manifest's. */
export const MOD_FILTERS = [
  { id: 'all', label: 'All' },
  { id: 'on', label: 'On only' },
  { id: 'off', label: 'Off only' },
  { id: 'synths', label: 'Synths', kind: 'synth' },
  { id: 'drums', label: 'Drums', kind: 'drum' },
  { id: 'samplers', label: 'Samplers', kind: 'sample' },
  { id: 'effects', label: 'Effects', kind: 'effect' },
  { id: 'players', label: 'Players', kind: 'player' },
  { id: 'extensions', label: 'Extensions', kind: 'extension' },
] as const satisfies readonly { id: string; label: string; kind?: string }[];
export type ModFilter = (typeof MOD_FILTERS)[number]['id'];

/** Whether filter lists mod. kept: the mods switched since "on" or "off" was picked, which stay until another is. */
export function modListed(
  filter: ModFilter,
  mod: InstalledMods['files'][number],
  on: ReadonlySet<string>,
  kept: ReadonlySet<string>,
): boolean {
  if (filter === 'on' || filter === 'off') return on.has(mod.id) === (filter === 'on') || kept.has(mod.id);
  const chosen = MOD_FILTERS.find(({ id }) => id === filter)!;
  return !('kind' in chosen) || mod.kind === chosen.kind;
}

const KINDS: Record<string, string> = { sample: 'sampler' };
/** A mod's kind in the menu's word; '' when its file can't be read. */
export const kindName = ({ kind }: Pick<ModFile, 'kind'>): string => KINDS[kind] ?? kind;

/** A mod's facts on one line, as the menu has them: "synth · 1.2.0 · 37.4 KiB", without what its file doesn't say. */
export const modFacts = (mod: Pick<ModFile, 'kind' | 'version' | 'size'>): string =>
  [kindName(mod), mod.version, bytesText(mod.size)].filter(Boolean).join(' · ');

let nameOrder: Intl.Collator | undefined;

/** The mods by name, capitals aside (of one name, by ID); files that can't be read, which have no kind, last. */
export function modsInOrder(files: InstalledMods['files']): InstalledMods['files'] {
  const compare = (nameOrder ??= new Intl.Collator('en', { sensitivity: 'base' })).compare;
  return files.toSorted(
    (a, b) => Number(!a.kind) - Number(!b.kind) || compare(a.name, b.name) || (a.id < b.id ? -1 : 1),
  );
}

/** Switches shown and not sent yet, by mod. */
let unsent = new Map<string, boolean>();
type Switches = Pick<InstalledMods, 'settings' | 'waiting' | 'deleting'>;
/** What was shown before the first switch in unsent: what the OP-XY has once every earlier save is done. */
let unsentBefore: Switches | null = null;

const showSwitches = ({ settings, waiting, deleting }: Switches): void => {
  queryClient.setQueryData<InstalledMods>(['mods'], (mods) => mods && { ...mods, settings, waiting, deleting });
};

async function sendUnsent(): Promise<void> {
  const changes = unsent,
    before = unsentBefore;
  unsent = new Map();
  unsentBefore = null;
  if (!changes.size) return; // sent with an earlier save
  try {
    if (!(await switchMods(device(), changes)))
      throw new Error('Not saved: these mod settings are from a newer Open-XY.');
  } catch (error) {
    unsent = new Map(); // made on top of a change that failed
    unsentBefore = null;
    if (before) showSwitches(before); // at once: a booting OP-XY reads nothing more
    if (!isXyfError(error, 'booting', 'disconnected')) await reread('mods');
    throw error;
  }
  void reread('files');
  void rereadStopped();
}

/** By connection: the mods switched here, and whether each was on before its first switch. */
const switched = new WeakMap<Client, Map<string, boolean>>();

/** Mods just added and turned on: no switch of the user's. */
export function modsAdded(client: Client, ids: Iterable<string>): void {
  for (const id of ids) switched.get(client)?.delete(id);
}

/** What the next boot changes for a mod: its switch waits (as in the menu). An older XY Forever keeps none: against
 * Open-XY's last start, or before its first, against what the mod was when first switched here (a mod only added is no
 * change). */
export function modChanged(client: Client | null, mods: InstalledMods, id: string): boolean {
  const { state, on } = mods.settings;
  if (state === 'newer') return false;
  if (mods.waiting) return mods.waiting.has(id);
  const was = onAtLastStart(mods)?.has(id) ?? (client && switched.get(client)?.get(id)) ?? on.has(id);
  return on.has(id) !== was;
}

export function switchMod(id: string, enabled: boolean): void {
  showChange(
    ['mods'],
    () => {
      const shown = queryClient.getQueryData<InstalledMods>(['mods']);
      if (shown) {
        if (!unsent.size) unsentBefore = shown;
        const client = device();
        const from = switched.get(client) ?? new Map<string, boolean>();
        switched.set(client, from);
        if (!from.has(id)) from.set(id, shown.settings.on.has(id));
        const on = new Set(shown.settings.on);
        if (enabled) on.add(id);
        else on.delete(id);
        const waiting = shown.waiting && new Map(shown.waiting);
        // back as it is in the settings: nothing waits; as it is shown (keepMod): what waits stays
        if (waiting && shown.settings.on.has(id) !== enabled && !waiting.delete(id)) waiting.set(id, enabled);
        const deleting = new Map(shown.deleting);
        deleting.delete(id);
        showSwitches({ settings: { state: 'ok', on }, waiting, deleting });
      }
      unsent.set(id, enabled);
    },
    () => void new MutationObserver(queryClient, { mutationFn: sendUnsent }).mutate().catch(() => {}), // (notice)
  );
}

/** Keeps a mod marked on the OP-XY to be deleted at its next boot: its own switch, sent again, takes the mark away. */
export function keepMod(id: string): void {
  const mods = queryClient.getQueryData<InstalledMods>(['mods']);
  if (mods) switchMod(id, mods.settings.on.has(id));
}

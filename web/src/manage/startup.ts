// The Device page's startup firmware, and the name the site shows for a library entry: never a raw entry id.
import { firmwareName } from 'xy-forever';
import type { BaseEntry } from 'xy-forever';

/** The words for a firmware that names itself nowhere (no manifest.json: the client then reads its id as the name). */
export const UNNAMED = 'Unnamed firmware';

/** An entry as the site shows it: the id the client falls back to as a name is replaced by words. */
export const shownEntry = <T extends BaseEntry>(e: T): T =>
  !e.kind && !e.version && e.name === e.id ? { ...e, name: UNNAMED } : e;

/** The heading under "Startup": the startup firmware by name and version, or "XY Forever menu" (the menu opens when
 * none is set); nothing until the library has been read. */
export function startupName(
  lib: { entries: readonly BaseEntry[]; saved: { base?: string | undefined } } | undefined,
): string {
  if (!lib) return '';
  const entry = lib.entries.find((e) => e.id === lib.saved.base);
  return entry ? firmwareName(entry) : 'XY Forever menu';
}

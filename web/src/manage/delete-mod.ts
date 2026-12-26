// A mod deleted on the Mods page: turned off, then its file (removeMods). One that is off by then with its file still
// there says so.
import { isXyfError, removeMods } from 'xy-forever';
import type { InstalledMods, ModFile } from 'xy-forever';
import { sentence } from '@/lib/utils.ts';
import { device, errorText, linkLost, queryClient } from '@/link/device.ts';
import { reread } from '@/manage/shown.ts';

/** What a mod is called when it is deleted: a file with a problem by its own name, as it can be a copy of a mod that has
 * the same one ("dust (1).xymod"). */
export const deletedName = ({ id, name, problem }: ModFile): string => (problem ? `${id}.xymod` : name);

export async function deleteMod(mod: ModFile): Promise<void> {
  const { id } = mod;
  const name = deletedName(mod);
  const client = device();
  const isOn = () => queryClient.getQueryData<InstalledMods>(['mods'])?.settings.on.has(id);
  const wasOn = isOn();
  const again = async () => void (client.connected && (await reread('mods', 'space', 'files')));
  try {
    if (!(await removeMods(client, [id]))) throw new Error('these mod settings are from a newer Open-XY');
  } catch (error) {
    const lost = linkLost(client, error, `deleting ${name}`);
    if (lost) throw lost;
    await again();
    // its file goes last: the mod is off by then, also when it can't be read again
    const off = wasOn && (!isOn() || (isXyfError(error) && error.command === 'file.delete'));
    const what = off ? `${name} is off, but couldn't be deleted.` : `${name} couldn't be deleted.`;
    throw new Error(`${what} ${sentence(errorText(error))}`, { cause: error });
  }
  await again();
}

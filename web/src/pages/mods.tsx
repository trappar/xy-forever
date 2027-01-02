// Mods: Open-XY's loadable mods (.xymod files in open-xy/modules/), shared by every Open-XY build that loads them. A
// switch waits for the next boot, or apply in the menu; files added here are
// checked, sent and turned on; one deleted goes at once, so it asks first. A mod that is on and did not load at the last start says why (modProblems).
// The picked mod's facts, description and guide show beside the list, or under its row in a narrower window.
import { Fragment, useState } from 'react';
import type { MouseEvent } from 'react';
import { checkMods, isZipData, letModsLoad, modProblems, readXymod, sendMods, setMods } from 'xy-forever';
import { MAX_XYMOD, removeOldMods } from 'xy-forever/app';
import type { InstalledMods, ModFile } from 'xy-forever';
import type { OldMods } from 'xy-forever/app';
import { confirmAction } from '@/app/ask.tsx';
import { OpenXyLine } from '@/app/back.tsx';
import { Button } from '@/components/ui/button.tsx';
import { RadioGroup, RadioGroupPrimitive } from '@/components/ui/radio-group.tsx';
import {
  ChooseFile,
  DropZone,
  IconButton,
  PageTitle,
  ProgressPanel,
  Reading,
  Refused,
  Switch,
  useFileDrop,
} from '@/components/kit.tsx';
import { useSending } from '@/lib/use-sending.ts';
import { useWide } from '@/lib/use-wide.ts';
import { cn, sentence } from '@/lib/utils.ts';
import { useLibrary } from '@/manage/data.ts';
import { deleteMod, deletedName } from '@/manage/delete-mod.ts';
import {
  MOD_FILTERS,
  keepMod,
  kindName,
  modChanged,
  modFacts,
  modListed,
  modsAdded,
  modsInOrder,
  oldModList,
  switchMod,
  useMods,
  useModsPage,
  useOldMods,
} from '@/manage/mods.ts';
import type { ModFilter } from '@/manage/mods.ts';
import { reread } from '@/manage/shown.ts';
import { useConnection } from '@/link/connection.ts';
import { device, errorText, linkLost, queryClient, useAction } from '@/link/device.ts';

interface Refusal {
  file: string;
  why: string;
}

/** The window's width from which the picked mod's details have room beside the list. */
const BESIDE = 1140;

const count = (n: number, what: string): string => `${n} ${what}${n === 1 ? '' : 's'}`;
/** What an older Open-XY left: its files, or the empty folders of a removal cut short. */
const oldCount = ({ files, folders }: OldMods): string =>
  files.length ? count(files.length, 'mod file') : count(folders.length, 'empty mod folder');

/** The mods in files by ID, each checked, and the files that are none. */
async function checkFiles(files: readonly File[]) {
  const mods = new Map<string, { file: string; data: Uint8Array }>();
  const refused: Refusal[] = [];
  for (const file of files) {
    const refuse = (why: string): void => void refused.push({ file: file.name, why: sentence(why) });
    const start = new Uint8Array(await file.slice(0, 4).arrayBuffer());
    if (isZipData(start)) refuse('add an Open-XY .zip on the Firmware page');
    else if (file.size > MAX_XYMOD) refuse('it is too large');
    else {
      const data = new Uint8Array(await file.arrayBuffer());
      const read = readXymod(data);
      if ('why' in read) refuse(read.why);
      else if (mods.has(read.id)) refuse(`it is the same mod as ${mods.get(read.id)!.file}`);
      else mods.set(read.id, { file: file.name, data });
    }
  }
  return { mods, refused };
}

/** The filters, one always picked (arrow keys move through them). */
function Filters({ value, onPick }: { value: ModFilter; onPick: (filter: ModFilter) => void }) {
  return (
    <RadioGroup
      aria-label="Show"
      value={value}
      onValueChange={(id) => onPick(id as ModFilter)}
      className="-mx-2.5 flex flex-wrap gap-1"
    >
      {MOD_FILTERS.map(({ id, label }) => (
        <RadioGroupPrimitive.Item
          key={id}
          value={id}
          className="min-h-11 cursor-pointer border border-transparent bg-transparent px-2.5 text-[15px] text-soft hover:text-foreground data-[state=checked]:border-foreground data-[state=checked]:text-foreground"
        >
          {label}
        </RadioGroupPrimitive.Item>
      ))}
    </RadioGroup>
  );
}

/** What a mod is and how to use it, as its file says: plain text. */
function About({ mod }: { mod: ModFile }) {
  return (
    <>
      {mod.description && <p className="m-0 text-pretty wrap-anywhere text-soft">{mod.description}</p>}
      {mod.guide && (
        <div className="flex flex-col gap-1 border-t pt-3.5">
          <h3 className="m-0 text-sm font-normal text-muted-foreground">How to use</h3>
          <p className="m-0 text-pretty wrap-anywhere text-soft">{mod.guide}</p>
        </div>
      )}
    </>
  );
}

/** The picked mod beside the list. Only its name and facts are announced: the rest is there to read on. */
function Panel({ mod }: { mod: ModFile }) {
  return (
    <section
      aria-label="Picked mod"
      data-testid="mod-panel"
      className="sticky top-6 flex max-h-[calc(100vh-48px)] flex-col gap-3.5 overflow-y-auto border border-line p-6"
    >
      <div aria-live="polite" aria-atomic className="flex flex-col gap-0.5">
        <h2 className="m-0 text-[22px] leading-tight font-normal wrap-anywhere">{mod.name}</h2>
        <p className="m-0 text-sm wrap-anywhere text-muted-foreground">{modFacts(mod)}</p>
      </div>
      <About mod={mod} />
    </section>
  );
}

export default function ModsPage() {
  const library = useLibrary();
  const shown = useModsPage(); // false: on its way to the Device page (pages/manage.tsx)
  const modsQuery = useMods(shown === true);
  const { data } = modsQuery;
  const client = useConnection((s) => s.client);
  const { sending, sendingAt, sent } = useSending();
  const [refused, setRefused] = useState<Refusal[]>([]);
  const [done, setDone] = useState('');
  const [filter, setFilter] = useState<ModFilter>('all');
  const [kept, setKept] = useState<ReadonlySet<string>>(new Set()); // switched under "On only" or "Off only" (modListed)
  const beside = useWide(BESIDE);
  const [picked, setPicked] = useState(''); // the mod whose details show, by ID; '': none
  const pickFilter = (id: ModFilter): void => {
    setFilter(id);
    setKept(new Set());
  };

  const add = useAction(async (files: File[]) => {
    setRefused([]);
    setDone('');
    const { mods, refused } = await checkFiles(files);
    const packages = new Map([...mods].map(([id, { data }]) => [id, data]));
    const client = device();
    const title = mods.size === 1 ? `Sending ${[...mods.values()][0]!.file}` : `Sending ${mods.size} mods`;
    try {
      if (!mods.size) return;
      sendingAt(title, 0);
      await checkMods(client, packages.keys());
      await sendMods(client, packages, {
        onProgress: (done, total) => sendingAt(title, done / total),
        onFailed: (id, error) => {
          refused.push({ file: mods.get(id)!.file, why: sentence(errorText(error)) });
          packages.delete(id);
        },
      });
      if (!packages.size) return;
      const on = await setMods(client, new Map([...packages.keys()].map((id) => [id, true])));
      modsAdded(client, packages.keys());
      const names = packages.size === 1 ? mods.get([...packages.keys()][0]!)!.file : `${packages.size} mods`;
      setDone(
        `${names} ${packages.size === 1 ? 'is' : 'are'} on your OP-XY${on ? '.' : ', but not turned on: its mod settings are from a newer Open-XY.'}`,
      );
    } catch (error) {
      throw linkLost(client, error, 'adding mods') ?? error;
    } finally {
      setRefused(refused);
      if (mods.size && client.connected) await reread('mods', 'space', 'files');
      const now = queryClient.getQueryData<InstalledMods>(['mods']);
      const hidden = now?.files.some((mod) => packages.has(mod.id) && !modListed(filter, mod, now.settings.on, kept));
      if (hidden) pickFilter('all'); // what was just added shows
      sent();
    }
  });
  const letLoad = useAction(async () => {
    setDone('');
    await letModsLoad(device());
    await reread('mods', 'files');
    setDone('Mods load again the next time Open-XY starts.');
  });
  const removeOld = useAction(async () => {
    setDone('');
    const client = device();
    const title = 'Removing old mod files';
    sendingAt(title, 0);
    try {
      const gone = await removeOldMods(client, await oldModList(), {
        onProgress: (done, total) => sendingAt(title, done / total),
      });
      setDone(
        `Removed ${oldCount(gone)}.${gone.changed ? ` ${count(gone.changed, 'changed file')} stayed in place.` : ''}`,
      );
    } catch (error) {
      throw linkLost(client, error, 'removing old mod files') ?? error;
    } finally {
      if (client.connected) await reread('old-mods', 'space', 'files');
      sent();
    }
  });
  const remove = useAction(deleteMod);
  const askRemove = async (mod: ModFile): Promise<void> => {
    if (
      !(await confirmAction(
        `Delete ${deletedName(mod)}?`,
        "It's removed from your OP-XY. This can't be undone.",
        'Delete',
      ))
    )
      return;
    setDone('');
    remove.mutate(mod);
  };
  const old = useOldMods(!!data && !!shown).data;
  const working = add.isPending || letLoad.isPending || removeOld.isPending || remove.isPending;
  const take = (_first: File, files: File[]): void => add.mutate(files);
  const drop = useFileDrop(take, !working);
  if (!data || !shown)
    return (
      <>
        <PageTitle>Mods</PageTitle>
        {library.data ? (
          <Reading query={modsQuery} what="the mods" />
        ) : (
          <Reading query={library} what="the firmware library" />
        )}
      </>
    );

  const { settings } = data;
  const problems = modProblems(data);
  const newer = settings.state === 'newer';
  const files = modsInOrder(data.files);
  const listed = files.filter((mod) => modListed(filter, mod, settings.on, kept));
  const shownMod = listed.find(({ id }) => id === picked) ?? (beside ? listed[0] : undefined);
  if ((shownMod?.id ?? '') !== picked) setPicked(shownMod?.id ?? ''); // the picked one left the list
  /** A click anywhere in a row but on its switch or bin. */
  const pickRow = (event: MouseEvent<HTMLElement>, id: string): void => {
    const button = (event.target as Element).closest('button');
    if (button && !('pick' in button.dataset)) return;
    setPicked(!beside && picked === id ? '' : id);
  };

  return (
    <div {...drop.handlers} className="relative flex-1" data-testid="mods">
      <PageTitle>Mods</PageTitle>
      <div className="flex max-w-[1040px] flex-col gap-8">
        {sending ? (
          <ProgressPanel title={sending.title} fraction={sending.fraction} />
        ) : refused.length ? (
          <Refused
            title={
              refused.length === 1 ? `${refused[0]!.file} can't be added` : `${refused.length} files can't be added`
            }
            actions={
              <>
                <ChooseFile label="Choose other files" accept=".xymod" multiple onFile={take} />
                <Button variant="ghost" onClick={() => setRefused([])}>
                  Close
                </Button>
              </>
            }
          >
            {refused.length === 1
              ? refused[0]!.why
              : refused.map(({ file, why }, i) => (
                  <span key={i} className="block">
                    {file}: {why}
                  </span>
                ))}
          </Refused>
        ) : (
          <DropZone
            over={drop.over}
            label="Add mods"
            accept=".xymod"
            multiple
            compact={files.length > 0}
            onFile={take}
            disabled={working}
            text={
              files.length ? 'Drop mods (.xymod) here to add them' : 'No mods yet. Drop some (.xymod) here to add them.'
            }
            extra={files.length === 0 && <OpenXyLine>Get mods at</OpenXyLine>}
          />
        )}
        {files.length > 0 && <OpenXyLine className="-mt-4">Get mods at</OpenXyLine>}
        <p role="status" data-testid="mods-status" className="m-0 empty:hidden">
          {done}
        </p>
        {data.held && files.length > 0 && (
          <div data-testid="mods-held" className="flex flex-col items-start gap-3">
            <p className="m-0">
              {data.held === 'starts'
                ? "Open-XY didn't finish its last two starts, so its next one loads no mods. Turn off any mod you suspect first."
                : data.held === 'marker'
                  ? "Open-XY can't read its record of unfinished starts, so its next start loads no mods."
                  : 'Open-XY crashed twice with mods on, so it keeps every mod off. Turn off any mod you suspect first.'}
            </p>
            <Button disabled={working} onClick={() => letLoad.mutate()}>
              Let mods load again
            </Button>
          </div>
        )}
        {newer ? (
          <p className="m-0 text-muted-foreground">
            These settings are from a newer Open-XY, so mods can't be switched or deleted here.
          </p>
        ) : settings.state === 'damaged' ? (
          <p className="m-0 text-muted-foreground">
            Open-XY's mod settings are damaged, so every mod is off. Turning one on starts them afresh.
          </p>
        ) : (
          // always there: a line that came with the first switch would move the switches under the pointer
          files.length > 0 && (
            <p className="m-0 text-muted-foreground">
              A changed switch shows in <span className="text-primary">orange</span> and takes effect the next time
              Open-XY starts.
            </p>
          )
        )}
        {files.length > 0 && (
          <div className="flex flex-col gap-4">
            <Filters value={filter} onPick={pickFilter} />
            <p
              role="status"
              data-testid="mods-listed"
              className={listed.length ? 'sr-only' : 'm-0 text-muted-foreground'}
            >
              {listed.length
                ? count(listed.length, 'mod')
                : filter === 'on'
                  ? 'No mods are on.'
                  : filter === 'off'
                    ? 'No mods are off.'
                    : 'No mods of this kind.'}
            </p>
          </div>
        )}
        {listed.length > 0 && (
          <div className={cn(beside && 'grid grid-cols-[minmax(0,3fr)_minmax(300px,2fr)] items-start gap-10')}>
            <table className="t w-full table-fixed">
              <thead>
                <tr>
                  <th scope="col" className="w-16 md:w-[76px] md:pl-3">
                    On
                  </th>
                  <th scope="col">Mod</th>
                  <th scope="col" className="w-[84px]">
                    Kind
                  </th>
                  <th scope="col" className="w-12">
                    <span className="sr-only">Actions</span>
                  </th>
                </tr>
              </thead>
              <tbody>
                {listed.map((mod) => {
                  const on = settings.on.has(mod.id);
                  const marked = data.deleting.has(mod.id); // on the OP-XY, for its next boot
                  const problem = marked ? undefined : problems.get(mod.id);
                  const deleting = marked || (remove.isPending && remove.variables.id === mod.id);
                  const chosen = mod === shownMod;
                  const open = chosen && !beside; // its details under it
                  const cell = cn('py-1', open && 'border-b-0');
                  return (
                    <Fragment key={mod.id}>
                      <tr
                        data-mod={mod.id}
                        className={cn('cursor-pointer', beside && (chosen ? 'bg-secondary' : 'hover:bg-secondary/50'))}
                        onClick={(event) => pickRow(event, mod.id)}
                      >
                        <td className={cn(cell, 'md:pl-3')}>
                          <Switch
                            on={on}
                            changed={modChanged(client, data, mod.id)}
                            label={`${mod.name} on`}
                            disabled={working || newer || marked || (!on && mod.problem !== null)}
                            onChange={(next) => {
                              if (filter === (next ? 'off' : 'on')) setKept((ids) => new Set(ids).add(mod.id));
                              switchMod(mod.id, next);
                            }}
                          />
                        </td>
                        <th scope="row" className={cn(cell, 'pr-3 text-left font-normal')}>
                          <button
                            type="button"
                            data-pick
                            {...(beside ? { 'aria-pressed': chosen } : { 'aria-expanded': open })}
                            className={cn(
                              'min-h-11 w-full cursor-pointer border-0 bg-transparent p-0 text-left text-xl wrap-anywhere',
                              deleting
                                ? 'text-muted-foreground line-through decoration-primary'
                                : chosen
                                  ? 'text-foreground'
                                  : 'text-soft',
                            )}
                          >
                            {mod.name}
                          </button>
                          {marked && (
                            <span className="block pb-2 text-sm text-muted-foreground">
                              Deleted the next time Open-XY starts.
                            </span>
                          )}
                          {problem && (
                            <span data-problem className="block pb-2 text-sm text-destructive">
                              {problem}
                            </span>
                          )}
                        </th>
                        <td className={cn(cell, 'wrap-anywhere text-muted-foreground')}>{kindName(mod)}</td>
                        <td className={cell}>
                          {marked ? (
                            <IconButton
                              icon="keep"
                              label={`Keep ${deletedName(mod)}`}
                              disabled={working || newer}
                              onClick={() => keepMod(mod.id)}
                            />
                          ) : (
                            <IconButton
                              icon="remove"
                              tone="del"
                              label={`Delete ${deletedName(mod)}`}
                              disabled={working || newer}
                              onClick={() => void askRemove(mod)}
                            />
                          )}
                        </td>
                      </tr>
                      {open && (
                        <tr data-testid="mod-details">
                          <td />
                          <td colSpan={3} className="pb-4">
                            <div className="flex flex-col gap-3">
                              <p className="m-0 text-sm wrap-anywhere text-muted-foreground">{modFacts(mod)}</p>
                              <About mod={mod} />
                            </div>
                          </td>
                        </tr>
                      )}
                    </Fragment>
                  );
                })}
              </tbody>
            </table>
            {beside && shownMod && <Panel mod={shownMod} />}
          </div>
        )}
        {old && old.files.length + old.folders.length > 0 && (
          // last: it comes after the mods are read and must not move them
          <div data-testid="old-mods" className="flex flex-wrap items-center gap-x-6 gap-y-3">
            <p className="m-0">An older Open-XY left {oldCount(old)} that nothing uses.</p>
            <Button disabled={working} onClick={() => removeOld.mutate()}>
              Remove
            </Button>
          </div>
        )}
      </div>
    </div>
  );
}

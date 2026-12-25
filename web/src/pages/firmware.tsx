// Firmware: the OP-XY's firmware library. The startup pick is saved as the OP-XY's own Firmware page saves it
// (setStartup: the next start switches to it, its content included); a firmware added here
// (a bare os.ldr or an Open-XY .zip, checked as the OP-XY checks one it boots) is named, replaced (chosen, or dropped
// on its row) and renamed. Firmware .tfw files are queued unchanged. Firmware other than the protected 1.2.1 entry can be marked for
// deletion (the one that ran too: the next start switches first, then deletes it), saved at once as the OP-XY's own Firmware page saves it (the next start deletes it; Keep takes the mark away).
import { useState } from 'react';
import type { DragEvent, KeyboardEvent } from 'react';
import {
  addFirmware,
  addFirmwareTfw,
  importQueuedFirmware,
  firmwareInboxSupported,
  firmwareTfw,
  addOpenXyFirmware,
  defaultOpenXyName,
  firmwareName,
  firmwareRefusal,
  isZipData,
  nameRefusal,
  packMarked,
  parseOpenXyZip,
  recoverySupported,
  renameFirmware,
  setStartup,
  STOCK_ID,
} from 'xy-forever';
import type { FirmwareStage, OpenXyBundle } from 'xy-forever';
import { addCore, coreRefusal, readCore, readXymod } from 'xy-forever/app';
import type { OpenXyCore } from 'xy-forever/app';
import { Button } from '@/components/ui/button.tsx';
import { Input } from '@/components/ui/input.tsx';
import { ArrowRightLeft } from '@/components/icons.tsx';
import {
  ChooseFile,
  DropZone,
  IconButton,
  PageTitle,
  ProgressPanel,
  Reading,
  Refused,
  useFileDrop,
} from '@/components/kit.tsx';
import { OpXy } from '@/components/op-xy.tsx';
import { useSending } from '@/lib/use-sending.ts';
import { cn, sentence } from '@/lib/utils.ts';
import { savePack, useLibrary } from '@/manage/data.ts';
import { reread, rereadStopped, showChange } from '@/manage/shown.ts';
import type { FirmwareRow, Library } from '@/manage/data.ts';
import { device, linkLost, queryClient, useAction } from '@/link/device.ts';
import { uploadSender } from '@/link/fast-upload.ts';

/** The most characters a name field takes (a firmware's name: 47 bytes). */
const NAME_MAX = 47;
const WARNING = "XY Forever doesn't check what this firmware does. Only install firmware from someone you trust.";

/** A file chosen or dropped: to add (replace: null) or to put in place of an added firmware's image. */
interface Chosen {
  file: string;
  official: boolean;
  data: Uint8Array;
  bundle: OpenXyBundle | null;
  /** A core.xymod: it replaces the one on the OP-XY. */
  core: OpenXyCore | null;
  replace: FirmwareRow | null;
  refusal: string | null;
}

const plural = (count: number, word: string): string => `${count} ${word}${count === 1 ? '' : 's'}`;

const coreName = ({ version }: { version: string }): string => (version ? `core ${version}` : 'core');

/** Concise one-line summary of what an Open-XY .zip holds. */
function bundleSummary(bundle: OpenXyBundle): string {
  const parts: string[] = [];
  if (bundle.version) parts.push(`Open-XY ${bundle.version}`);
  if (bundle.machines.length) parts.push(plural(bundle.machines.length, 'machine'));
  if (bundle.extensions.length) parts.push(plural(bundle.extensions.length, 'extension'));
  parts.push(plural(bundle.content.size, 'content file'));
  if (bundle.core) parts.push(coreName(bundle.core));
  if (bundle.mods.size) parts.push(plural(bundle.mods.size, 'mod file'));
  return parts.join(' · ');
}

/** Parses and checks a dropped/chosen firmware file (.tfw, .ldr or Open-XY .zip) or Open-XY's core.xymod. entries: the library. */
async function inspectFile(
  file: string,
  data: Uint8Array,
  entries: readonly FirmwareRow[],
): Promise<{ bundle: OpenXyBundle | null; core?: OpenXyCore; refusal: string | null }> {
  if (String.fromCharCode(...data.subarray(0, 4)) === 'XYMD' || /\.xymod$/i.test(file)) {
    const core = readCore(data);
    if ('why' in core)
      return { bundle: null, refusal: 'id' in readXymod(data) ? 'Add mods on the Mods page.' : sentence(core.why) };
    const why = coreRefusal(
      core,
      entries.flatMap((e) => e.core ?? []),
    );
    return { bundle: null, core, refusal: why && sentence(why) };
  }
  const tfw = data.length >= 4 && [0xba, 0xbe, 0xca, 0xfe].every((b, i) => data[i] === b);
  if (tfw || /\.tfw$/i.test(file))
    return {
      bundle: null,
      refusal: !firmwareTfw(data)
        ? 'Choose an OP-XY firmware .tfw file. Add sound packs on the Content page.'
        : !firmwareInboxSupported(device())
          ? 'Update XY Forever to add firmware .tfw files.'
          : null,
    };
  if (isZipData(data) || /\.zip$/i.test(file)) {
    try {
      return { bundle: await parseOpenXyZip(data), refusal: null };
    } catch (error) {
      return { bundle: null, refusal: (error as Error).message };
    }
  }
  const why = firmwareRefusal(data);
  return { bundle: null, refusal: why && `It isn't an OP-XY firmware: ${why}` };
}

export default function FirmwarePage() {
  const libQuery = useLibrary();
  const lib = libQuery.data;
  const [chosen, setChosen] = useState<Chosen | null>(null);
  const [name, setName] = useState('');
  const { sending, sendingAt, sent } = useSending();
  const [renaming, setRenaming] = useState<{ id: string; draft: string } | null>(null);
  const [dropRow, setDropRow] = useState<string | null>(null);
  const [done, setDone] = useState('');

  const take = async (file: File, replace: FirmwareRow | null = null): Promise<void> => {
    const data = new Uint8Array(await file.arrayBuffer());
    const { bundle, core = null, refusal } = await inspectFile(file.name, data, lib?.entries ?? []);
    setDone('');
    const preview = firmwareTfw(data);
    setName(preview?.name ?? (!replace && bundle ? defaultOpenXyName(bundle) : ''));
    setChosen({
      file: file.name,
      data,
      bundle,
      core,
      replace,
      official: !!preview,
      refusal:
        refusal ?? (replace && preview ? 'A firmware .tfw has its own name. Drop it in Add firmware instead.' : null),
    });
  };
  const install = useAction(
    async ({
      data,
      bundle,
      replace,
      name,
    }: {
      data: Uint8Array;
      bundle: OpenXyBundle | null;
      replace: FirmwareRow | null;
      name: string;
    }) => {
      const sender = await uploadSender(true); // this click asks for the USB permission (MTP), once
      const label = replace?.name ?? name;
      const onStage = (stage: FirmwareStage): void => {
        if (stage.kind === 'restore-official') sendingAt('Restoring official content', stage.fraction);
        else if (stage.kind === 'install-content') sendingAt(`Putting ${label}'s content in place`, stage.fraction);
        else if (stage.kind === 'core') sendingAt(`Sending ${label}'s core`, stage.done / stage.total);
        else if (stage.kind === 'mods') sendingAt(`Sending ${label}'s mods`, stage.done / stage.total);
        else sendingAt(`Sending ${label}`, stage.total ? stage.done / stage.total : 0);
      };
      const client = device();
      sendingAt(`Sending ${label}`, 0);
      try {
        if (firmwareTfw(data)) {
          const result = await addFirmwareTfw(client, data, {
            sender,
            onProgress: (done, total) => sendingAt(`Sending ${label}`, total ? done / total : null),
            onCheck: () => sendingAt(`Checking ${label}`, null),
          });
          const left =
            result.outcome === 'installed' || result.outcome === 'repair'
              ? null
              : await importQueuedFirmware(client, result.id, {
                  onProgress: (fraction) => sendingAt(`Unpacking ${label}`, fraction),
                });
          setChosen(null);
          setDone(
            result.outcome === 'installed'
              ? `${result.name} is already installed.`
              : result.outcome === 'repair'
                ? `${result.name} has missing or damaged files. The next start repairs it.`
                : left?.ready
                  ? `${result.name} is ready. Select it under Startup to boot it.`
                  : left?.reason
                    ? `${result.name} was not ${left.queued ? 'unpacked' : 'added'}. ${left.reason}${left.remove ? ` To add it again, remove ${left.remove} from system/xy-forever/inbox in Files first.` : ''}`
                    : result.outcome === 'pending'
                      ? `${result.name} is already queued for the next start.`
                      : `${result.name} will install at the next start. Select it under Startup to boot it then.`,
          );
          return;
        }
        const target = replace ? { replace: replace.id } : { name };
        const result = bundle
          ? await addOpenXyFirmware(client, bundle, target, { sender, onStage })
          : await addFirmware(client, data, target, { sender, onStage });
        setChosen(null);
        const kept =
          'mods' in result && result.mods === 'kept'
            ? " Its mods weren't turned on: open-xy/settings.json is from a newer Open-XY and was left as it was."
            : '';
        setDone(
          (result.replaced
            ? 'switched' in result && result.switched
              ? `${result.name} is replaced and its content is in place.`
              : `${result.name} is replaced: your OP-XY starts the new one the next time it starts ${result.name}.`
            : `${result.name} is on your OP-XY.`) + kept,
        );
      } catch (error) {
        throw linkLost(client, error, `adding ${label}`) ?? error;
      } finally {
        sent();
        if (client.connected) await reread('firmware', 'space', 'files', 'mods');
      }
    },
  );
  const replaceCore = useAction(async (core: OpenXyCore) => {
    const client = device();
    const label = `Open-XY's ${coreName(core)}`;
    const progress = (done: number): void => sendingAt(`Sending ${label}`, done / core.data.length);
    progress(0);
    try {
      await addCore(client, core, { onProgress: progress });
      setChosen(null);
      setDone(`${label} is on your OP-XY. Open-XY uses it the next time it starts.`);
    } catch (error) {
      throw linkLost(client, error, `adding ${label}`) ?? error;
    } finally {
      sent();
      if (client.connected) await reread('firmware', 'space', 'files');
    }
  });
  /** The library as shown, changed at once (a save that fails reads it again). */
  const show = (change: (lib: Library) => Library): void => {
    queryClient.setQueryData<Library>(['firmware'], (lib) => lib && change(lib));
  };
  /** The end of a change shown at once: what it stopped is read again, or, when it fails, the library. */
  const saving = async (save: Promise<unknown>): Promise<void> => {
    try {
      await save;
      void rereadStopped();
    } catch (error) {
      await reread('firmware');
      throw error;
    }
  };
  const pick = useAction(async (row: FirmwareRow) => {
    setDone('');
    await saving(setStartup(device(), row.id));
  });
  const choose = (row: FirmwareRow): void =>
    showChange(
      ['firmware'],
      () => show((lib) => ({ ...lib, saved: { ...lib.saved, base: row.id } })), // shown at once, saved meanwhile
      () => pick.mutate(row),
    );
  const mark = (row: FirmwareRow, keep: boolean): void =>
    savePack({ id: row.id, source: '', where: 'retained' }, keep ? 'keep' : 'delete');
  const rename = useAction(({ row, name }: { row: FirmwareRow; name: string }) =>
    saving(renameFirmware(device(), row.id, name)),
  );
  const saveName = (row: FirmwareRow, name: string): void => {
    setRenaming(null);
    // shown at once; the OP-XY lists the new name once it reads its library again
    showChange(
      ['firmware'],
      () => show((lib) => ({ ...lib, entries: lib.entries.map((e) => (e.id === row.id ? { ...e, name } : e)) })),
      () => rename.mutate({ row, name }),
    );
  };

  const working = install.isPending || replaceCore.isPending;
  const drop = useFileDrop((file) => void take(file), !working);
  if (!lib)
    return (
      <>
        <PageTitle>Firmware</PageTitle>
        <Reading query={libQuery} what="the firmware library" />
      </>
    );
  const supportsInbox = firmwareInboxSupported(device());
  const marked = (row: FirmwareRow) => packMarked({ id: row.id, source: '' }, lib.saved.packs);
  const nameWhy = chosen && !chosen.replace && name ? nameRefusal(name) : null;

  const saveRename = (row: FirmwareRow): void => {
    const next = renaming?.draft.trim() ?? '';
    if (!next || next === row.name) setRenaming(null);
    else saveName(row, next);
  };
  const renameKey = (row: FirmwareRow) => (e: KeyboardEvent<HTMLInputElement>) => {
    if (e.key === 'Enter') saveRename(row);
    if (e.key === 'Escape') setRenaming(null);
  };
  /** A file dragged over an added firmware's row replaces it. */
  const rowDrop = (row: FirmwareRow) => {
    const can = row.own && !marked(row) && !working;
    return {
      onDragEnter: () => {
        if (can) setDropRow(row.id);
      },
      onDragLeave: (e: DragEvent) => {
        if (!e.currentTarget.contains(e.relatedTarget as Node | null)) setDropRow((r) => (r === row.id ? null : r));
      },
      onDrop: (e: DragEvent) => {
        setDropRow(null);
        const file = e.dataTransfer.files[0];
        if (!can || !file) return;
        e.preventDefault();
        e.stopPropagation();
        drop.reset();
        void take(file, row);
      },
    };
  };

  return (
    <div {...drop.handlers} className="relative flex-1" data-testid="firmware">
      <PageTitle>Firmware</PageTitle>
      <div className="flex max-w-[920px] flex-col gap-8">
        <table className="t w-full">
          <thead>
            <tr>
              <th scope="col" className="w-28 px-2 text-center whitespace-nowrap">
                Startup
              </th>
              <th scope="col" className="w-[46%]">
                Name
              </th>
              <th scope="col" className="w-[14%]">
                <span className="sr-only">State</span>
              </th>
              <th scope="col">
                <span className="sr-only">Actions</span>
              </th>
            </tr>
          </thead>
          <tbody role="radiogroup" aria-label="Startup firmware">
            {lib.entries.map((row) => {
              const next = row.id === lib.saved.base;
              const deleting = marked(row);
              const here = dropRow === row.id;
              const editing = renaming?.id === row.id;
              const protectedStock = row.id === STOCK_ID && !row.pending && recoverySupported(device());
              const deletable = !protectedStock && (supportsInbox || (!next && row.id !== STOCK_ID));
              return (
                <tr
                  key={row.id}
                  data-firmware={row.id}
                  {...rowDrop(row)}
                  className={cn(here && 'bg-[#1a1206] outline-2 -outline-offset-2 outline-primary outline-dashed')}
                >
                  <td className="py-2.5">
                    <label
                      title={deleting ? 'Marked for deletion: keep it to pick it.' : undefined}
                      className={cn(
                        'group flex min-h-11 min-w-11 cursor-pointer items-center justify-center focus-within:outline-none',
                        'has-disabled:cursor-default has-disabled:not-has-checked:opacity-35',
                      )}
                    >
                      <input
                        type="radio"
                        name="startup"
                        className="peer sr-only outline-none"
                        aria-label={`Start up with ${firmwareName(row)}`}
                        checked={next}
                        disabled={working || deleting}
                        onChange={() => choose(row)}
                      />
                      <span
                        aria-hidden
                        className={cn(
                          'grid size-[22px] place-items-center rounded-full border-2 peer-focus-visible:outline-2 peer-focus-visible:outline-offset-2 peer-focus-visible:outline-ring',
                          next ? 'border-primary' : 'border-input group-hover:border-soft',
                        )}
                      >
                        {next && <span className="size-2.5 rounded-full bg-primary" />}
                      </span>
                    </label>
                  </td>
                  <th scope="row" colSpan={editing ? 2 : 1} className="py-2.5 text-left font-normal">
                    {editing ? (
                      <input
                        autoFocus
                        aria-label="Name"
                        onFocus={(e) => e.target.select()}
                        value={renaming.draft}
                        maxLength={NAME_MAX}
                        onChange={(e) => setRenaming({ id: row.id, draft: e.target.value })}
                        onKeyDown={renameKey(row)}
                        className="-my-px -ml-[11px] block min-h-11 w-[calc(100%+11px)] border border-primary bg-background px-2.5 py-1 text-xl outline-none focus-visible:outline-none"
                      />
                    ) : (
                      <span className={cn('text-xl', deleting ? 'text-muted-foreground' : 'text-soft')}>
                        {firmwareName(row)}
                        {row.core && row.core === lib.core?.firmware && lib.core.version && (
                          <span className="ml-3 text-sm text-muted-foreground">{coreName(lib.core)}</span>
                        )}
                      </span>
                    )}
                  </th>
                  {!editing && (
                    <td
                      className={cn('py-2.5', here || deleting || row.pending ? 'text-primary' : 'text-soft')}
                      data-state
                    >
                      {here ? 'replace' : deleting ? 'delete' : row.pending ? 'queued' : ''}
                    </td>
                  )}
                  <td className="py-2.5">
                    <div className="flex justify-end gap-1">
                      {editing ? (
                        <>
                          <IconButton icon="save" tone="ok" label="Save name" onClick={() => saveRename(row)} />
                          <IconButton icon="cancel" label="Cancel rename" onClick={() => setRenaming(null)} />
                        </>
                      ) : deleting ? (
                        <IconButton
                          icon="keep"
                          label={`Keep ${firmwareName(row)}`}
                          disabled={working}
                          onClick={() => mark(row, true)}
                        />
                      ) : (
                        !working && (
                          <>
                            {row.own && (
                              <label
                                className="ib"
                                aria-label={`Replace ${firmwareName(row)} with another .ldr or .zip`}
                                title="Replace"
                              >
                                <ArrowRightLeft aria-hidden size={26} />
                                <input
                                  type="file"
                                  accept=".ldr,.zip"
                                  className="sr-only"
                                  onChange={(e) => {
                                    const file = e.target.files?.[0];
                                    e.target.value = '';
                                    if (file) void take(file, row);
                                  }}
                                />
                              </label>
                            )}
                            {row.own && (
                              <IconButton
                                icon="rename"
                                label={`Rename ${firmwareName(row)}`}
                                onClick={() => setRenaming({ id: row.id, draft: row.name })}
                              />
                            )}
                            {deletable && (
                              <IconButton
                                icon="remove"
                                tone="del"
                                label={`Delete ${firmwareName(row)}`}
                                onClick={() => mark(row, false)}
                              />
                            )}
                          </>
                        )
                      )}
                    </div>
                  </td>
                </tr>
              );
            })}
          </tbody>
        </table>
        {lib.entries.some(marked) && (
          <p className="-mt-4 m-0 text-muted-foreground">
            Firmware marked <span className="text-primary">delete</span> is deleted the next time your <OpXy /> starts.
            {lib.entries.some((row) => row.id === lib.saved.base && marked(row)) &&
              ' Choose another startup firmware or your OP-XY will open the menu.'}
            {lib.entries.some((row) => row.id === STOCK_ID && marked(row)) &&
              ' You may need to add the OP-XY 1.2.1 .tfw again before uninstalling XY Forever.'}
          </p>
        )}

        {sending ? (
          <ProgressPanel title={sending.title} fraction={sending.fraction} />
        ) : chosen?.refusal ? (
          <Refused
            title={`${chosen.file} can't be added`}
            actions={
              <>
                <ChooseFile
                  label="Choose another file"
                  accept={chosen.replace ? '.ldr,.zip' : '.tfw,.ldr,.zip,.xymod'}
                  onFile={(f) => void take(f, chosen.replace)}
                />
                <Button variant="ghost" onClick={() => setChosen(null)}>
                  Cancel
                </Button>
              </>
            }
          >
            {chosen.refusal}
          </Refused>
        ) : chosen?.core ? (
          <section
            aria-labelledby="fw-core"
            data-testid="replace-core"
            className="flex flex-col gap-[18px] border border-foreground px-8 py-7"
          >
            <div className="flex flex-col gap-1">
              <h2 id="fw-core" className="m-0 text-[22px] font-normal">
                Replace Open-XY's core with {chosen.file}
              </h2>
              {chosen.core.version && <p className="m-0 text-sm text-muted-foreground">Core {chosen.core.version}</p>}
            </div>
            <p className="m-0 max-w-[620px] text-pretty text-soft">{WARNING}</p>
            <div className="flex gap-3">
              <Button variant="default" onClick={() => replaceCore.mutate(chosen.core!)}>
                Replace
              </Button>
              <Button onClick={() => setChosen(null)}>Cancel</Button>
            </div>
          </section>
        ) : chosen ? (
          <section
            aria-labelledby="fw-add"
            data-testid="add-firmware"
            className="flex flex-col gap-[18px] border border-foreground px-8 py-7"
          >
            <div className="flex flex-col gap-1">
              <h2 id="fw-add" className="m-0 text-[22px] font-normal">
                {chosen.replace ? `Replace ${chosen.replace.name} with ${chosen.file}` : `Add ${chosen.file}`}
              </h2>
              {chosen.bundle && (
                <p className="m-0 text-sm text-muted-foreground" data-testid="bundle-summary">
                  {bundleSummary(chosen.bundle)}
                </p>
              )}
            </div>
            {chosen.official && <p className="m-0 text-lg">{name}</p>}
            {!chosen.replace && !chosen.official && (
              <label className="flex max-w-[420px] flex-col gap-1.5 focus-within:outline-none">
                <span className="text-sm text-muted-foreground">Name it</span>
                <Input
                  value={name}
                  placeholder={chosen.bundle ? defaultOpenXyName(chosen.bundle) : 'My build'}
                  maxLength={NAME_MAX}
                  onChange={(e) => setName(e.target.value)}
                />
              </label>
            )}
            {nameWhy && <p className="m-0 text-destructive">{nameWhy}</p>}
            <p className="m-0 max-w-[620px] text-pretty text-soft">
              {chosen.replace ? `It keeps the name ${chosen.replace.name}. ` : ''}
              {chosen.official
                ? 'Your OP-XY checks and unpacks the firmware and its factory content. '
                : chosen.bundle
                  ? 'XY Forever manages its content automatically when you switch to or from it. '
                  : !chosen.replace
                    ? 'XY Forever starts it exactly as it is. '
                    : ''}
              {WARNING}
            </p>
            <div className="flex gap-3">
              <Button
                variant="default"
                disabled={!chosen.replace && (!name.trim() || !!nameWhy)}
                onClick={() =>
                  install.mutate({
                    data: chosen.data,
                    bundle: chosen.bundle,
                    replace: chosen.replace,
                    name: name.trim(),
                  })
                }
              >
                {chosen.replace ? 'Replace' : 'Add'}
              </Button>
              <Button onClick={() => setChosen(null)}>Cancel</Button>
            </div>
          </section>
        ) : (
          <DropZone
            over={drop.over && !dropRow}
            label="Add firmware"
            accept=".tfw,.ldr,.zip,.xymod"
            onFile={(f) => void take(f)}
            disabled={working}
            text={
              supportsInbox
                ? 'Drop an OP-XY .tfw, Open-XY .zip or .ldr file here to add it'
                : 'Drop an Open-XY .zip or .ldr file here to add it'
            }
          />
        )}
        <p role="status" data-testid="firmware-status" className="m-0 empty:hidden">
          {done}
        </p>
      </div>
    </div>
  );
}

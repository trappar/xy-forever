// Files: browse the OP-XY's two storages, system (/yaffs2) and user (/fat32), named as MTP names them; download,
// upload, new folder, rename/move, copy, delete. A folder opens by its name (its path in the address: ?dir=) or unfolds
// in place by its chevron. Changes are allowed only in the write area (manage/model.ts: the device refuses the rest too);
// removals ask first.
import { Fragment, useState } from 'react';
import type { ReactNode } from 'react';
import { useQuery } from '@tanstack/react-query';
import { useNavigate, useSearch } from '@tanstack/react-router';
import { inWriteArea, type DirEntry } from 'xy-forever';
import type { KeyboardEvent } from 'react';
import { Button } from '@/components/ui/button.tsx';
import { ChevronRight } from '@/components/icons.tsx';
import { ChooseFile, IconButton, PageTitle, ProgressPanel, Reading } from '@/components/kit.tsx';
import { bytesText } from '@/lib/size.ts';
import { useSending } from '@/lib/use-sending.ts';
import { cn } from '@/lib/utils.ts';
import { downloadBlob } from '@/lib/download.ts';
import { confirmAction, promptText } from '@/app/ask.tsx';
import { filesChanged, foundPacksChanged } from '@/manage/data.ts';
import { device, linkLost, useAction } from '@/link/device.ts';
import {
  STORAGES,
  TOP,
  WRITE_RULE,
  changeRefusal,
  folderWritable,
  joinPath,
  nameProblem,
  parentOf,
  storageOf,
} from '@/manage/model.ts';

async function list(path: string): Promise<DirEntry[]> {
  if (path === TOP)
    return STORAGES.map((s) => ({
      kind: 'folder',
      name: s.name,
      nameBytes: new TextEncoder().encode(s.name),
      size: 0,
    }));
  const entries = await device().listDir(path);
  return entries.sort(
    (a, b) => Number(a.kind !== 'folder') - Number(b.kind !== 'folder') || a.name.localeCompare(b.name),
  );
}
/** What a change at paths made old, read again. */
const refresh = (...paths: string[]): Promise<unknown> => {
  paths.forEach(foundPacksChanged);
  return filesChanged(...paths);
};
const refuse = (why: string | null): void => {
  if (why) throw new Error(why);
};

/** What the breadcrumbs call TOP. */
const TOP_NAME = 'OP-XY';
/** The folder for ?dir= ("system/content": the storage's name, then the path inside it; none: TOP), and back. */
const folderOf = (dir: string | undefined): string => {
  const [name = '', ...rest] = (dir ?? '').split('/');
  const storage = STORAGES.find((s) => s.name === name);
  return storage ? [storage.path, ...rest].join('/') : TOP;
};
const dirOf = (path: string): string | undefined => {
  const storage = storageOf(path);
  return storage && storage.name + path.slice(storage.path.length).replace(/\/+$/, '');
};

export default function FilesPage() {
  const { dir } = useSearch({ from: '/manage/files' });
  const navigate = useNavigate();
  const cwd = folderOf(dir);
  /** The folders unfolded in place, by full path. */
  const [unfolded, setUnfolded] = useState<ReadonlySet<string>>(new Set());
  const { sending, sendingAt, sent } = useSending();
  const folder = useQuery({ queryKey: ['files', cwd], queryFn: () => list(cwd) });
  const entries = folder.data;
  const open = (path: string): void =>
    void navigate({
      to: '/manage/files/',
      search: ({ dir: _was, ...prev }) => {
        const dir = dirOf(path);
        return dir ? { ...prev, dir } : prev;
      },
    });
  const fold = (path: string): void =>
    setUnfolded((now) => {
      const next = new Set(now);
      if (!next.delete(path)) next.add(path);
      return next;
    });
  const writable = folderWritable(cwd);
  /** The breadcrumbs: TOP, then the storage by its name, then each folder inside it. */
  const crumbs = [{ name: TOP_NAME, path: TOP }];
  for (let at = cwd; at !== TOP; at = parentOf(at)) {
    const storage = STORAGES.find((s) => s.path === at);
    crumbs.splice(1, 0, { name: storage ? storage.name : at.slice(at.lastIndexOf('/') + 1), path: at });
  }

  const progressAt = (title: string, done: number, total: number | null): void =>
    sendingAt(title, total ? done / total : null);
  const download = useAction(async ({ path, e }: { path: string; e: DirEntry }) => {
    progressAt('Downloading', 0, e.size);
    try {
      const data = await device().readFile(path, { onProgress: (done) => progressAt('Downloading', done, e.size) });
      downloadBlob(new Blob([data as BlobPart]), e.name);
    } finally {
      sent();
    }
  });
  const upload = useAction(async (files: File[]) => {
    // Check the whole selection before offering replacements or sending the first file.
    for (const f of files) {
      const why = changeRefusal(joinPath(cwd, f.name));
      if (why) throw new Error(`No files were sent. ${why}`);
    }
    const existing = new Set((await device().listDir(cwd)).map((e) => e.name));
    const replaced = files.filter((f) => existing.has(f.name)).map((f) => f.name);
    if (
      replaced.length &&
      !(await confirmAction(
        'Replace files?',
        `This replaces these files on your OP-XY:\n${replaced.join('\n')}`,
        'Replace',
      ))
    )
      return;
    const client = device();
    try {
      for (const f of files) {
        const target = joinPath(cwd, f.name);
        try {
          await client.writeFile(target, new Uint8Array(await f.arrayBuffer()), {
            onProgress: (done, total) => progressAt('Uploading', done, total),
            onCheck: () => sendingAt(`Checking ${f.name}`, null), // the OP-XY reads it back: no measure
          });
          sendingAt('Uploading', null); // until the next file's first bytes
        } catch (error) {
          throw linkLost(client, error, `uploading ${f.name}`) ?? error;
        }
      }
    } finally {
      sent();
      if (client.connected) await refresh(...files.map((f) => joinPath(cwd, f.name))); // (some sent before a failure)
    }
  });
  const newFolder = useAction(async () => {
    const name = await promptText('New folder', `In ${cwd}`, '', 'Create');
    if (name === null) return;
    const path = joinPath(cwd, name);
    refuse(nameProblem(name) ?? changeRefusal(path, true));
    await device().makeDir(path);
    await filesChanged(path); // (an empty folder: no pack's size changes)
  });
  /** Rename or move: the row's name becomes its full path, to change in place (nothing is replaced). */
  const [renaming, setRenaming] = useState<{ path: string; draft: string } | null>(null);
  const move = useAction(async ({ path, target }: { path: string; target: string }) => {
    if (target !== path) {
      refuse(changeRefusal(target));
      await device().renamePath(path, target);
      await refresh(path, target);
    }
    setRenaming(null);
  });
  const renameKey = (e: KeyboardEvent<HTMLInputElement>): void => {
    if (e.key === 'Escape') setRenaming(null);
    if (e.key === 'Enter' && renaming) move.mutate({ path: renaming.path, target: renaming.draft.trim() });
  };
  const copy = useAction(async ({ path, e }: { path: string; e: DirEntry }) => {
    const suggestion = folderWritable(parentOf(path)) ? `${path}-copy` : joinPath('/yaffs2/content', e.name);
    const target = await promptText(
      `Copy ${e.kind}`,
      `Type the full path of the copy. It must be ${WRITE_RULE}.`,
      suggestion,
      'Copy',
    );
    if (target === null) return;
    refuse(changeRefusal(target));
    await device().copyTree(path, target);
    await refresh(target);
  });
  const remove = useAction(async ({ path, e }: { path: string; e: DirEntry }) => {
    if (e.kind === 'folder' && (await device().listDir(path)).length)
      throw new Error(`${e.name} isn't empty. First, delete the files in it.`);
    if (!(await confirmAction(`Delete ${e.name}?`, "This deletes it from your OP-XY. You can't undo this.", 'Delete')))
      return;
    if (e.kind === 'folder') await device().removeDir(path);
    else await device().deleteFile(path);
    await refresh(path);
  });

  return (
    <section className="flex max-w-[1040px] flex-col gap-6">
      <PageTitle>Files</PageTitle>
      <div className="flex flex-wrap items-center gap-4">
        <nav aria-label="Folder" className="flex flex-1 flex-wrap items-center gap-1 font-mono text-[15px]">
          {crumbs.map((c, i) => (
            <span key={c.path} className="contents">
              {i > 0 && <span className="text-muted-foreground">/</span>}
              {i === crumbs.length - 1 ? (
                <span aria-current="page">{c.name}</span>
              ) : (
                <button
                  type="button"
                  className="cursor-pointer border-0 bg-transparent p-0 font-mono text-soft hover:text-primary"
                  onClick={() => open(c.path)}
                >
                  {c.name}
                </button>
              )}
            </span>
          ))}
        </nav>
        {cwd === TOP ? null : writable ? (
          <>
            <ChooseFile label="Upload" multiple onFile={(_, files) => upload.mutate(files)} />
            <Button onClick={() => newFolder.mutate()}>New folder</Button>
          </>
        ) : (
          <span
            className="text-muted-foreground"
            data-testid="files-rules"
            title={`You can make changes ${WRITE_RULE}.`}
          >
            Read-only folder
          </span>
        )}
      </div>
      {sending && <ProgressPanel title={sending.title} fraction={sending.fraction} />}
      <table className="t w-full">
        <thead>
          <tr>
            <th scope="col" className="w-[52%]">
              Name
            </th>
            <th scope="col" className="w-[14%] max-md:hidden">
              Size
            </th>
            <th scope="col">
              <span className="sr-only">Actions</span>
            </th>
          </tr>
        </thead>
        <tbody id="files-body">
          {cwd !== TOP && (
            <tr>
              <td colSpan={3} className="py-2.5">
                <button
                  type="button"
                  className="cursor-pointer border-0 bg-transparent p-0 text-lg text-soft hover:text-primary"
                  onClick={() => open(parentOf(cwd))}
                >
                  .. (up)
                </button>
              </td>
            </tr>
          )}
          {entries && (
            <Rows
              entries={entries}
              parent={cwd}
              depth={0}
              row={(e, path, depth, children) => {
                const editing = renaming?.path === path;
                const canChange = e.kind !== 'other' && inWriteArea(path);
                const storage = parentOf(path) === TOP;
                const open_ = unfolded.has(path);
                return (
                  <>
                    <tr
                      key={path}
                      data-name={e.name}
                      data-path={path}
                      data-kind={e.kind}
                      data-size={e.kind === 'file' ? e.size : undefined}
                    >
                      <td className="py-2 text-lg">
                        <div className="flex items-center gap-1" style={{ paddingLeft: depth * 28 }}>
                          {e.kind === 'folder' ? (
                            <button
                              type="button"
                              aria-label={`${open_ ? 'Fold' : 'Unfold'} ${e.name}`}
                              aria-expanded={open_}
                              onClick={() => fold(path)}
                              className="-ml-2 grid size-8 shrink-0 cursor-pointer place-items-center border-0 bg-transparent p-0 text-soft hover:text-primary"
                            >
                              <ChevronRight
                                aria-hidden
                                size={16}
                                className={cn('transition-transform', open_ && 'rotate-90')}
                              />
                            </button>
                          ) : (
                            <span aria-hidden className="-ml-2 size-8 shrink-0" />
                          )}
                          {editing ? (
                            <label className="-ml-[11px] flex flex-1 focus-within:outline-none">
                              <span className="sr-only">New full path</span>
                              <input
                                autoFocus
                                value={renaming.draft}
                                onChange={(ev) => setRenaming({ path, draft: ev.target.value })}
                                onKeyDown={renameKey}
                                disabled={move.isPending}
                                className="min-h-11 w-full border border-primary bg-background px-2.5 font-mono text-[15px] outline-none focus-visible:outline-none"
                              />
                            </label>
                          ) : e.kind === 'folder' ? (
                            <button
                              type="button"
                              className="cursor-pointer border-0 bg-transparent p-0 text-left text-foreground hover:text-primary"
                              onClick={() => open(path)}
                            >
                              {e.name}/
                            </button>
                          ) : (
                            <span className="text-soft">{e.name}</span>
                          )}
                        </div>
                      </td>
                      <td className="py-2 text-soft tabular-nums max-md:hidden">
                        {e.kind === 'file' ? bytesText(e.size) : ''}
                      </td>
                      <td className="py-2">
                        <div className="flex justify-end gap-1">
                          {editing ? (
                            <>
                              <IconButton
                                icon="save"
                                tone="ok"
                                label="Save"
                                onClick={() => move.mutate({ path, target: renaming.draft.trim() })}
                              />
                              <IconButton icon="cancel" label="Cancel" onClick={() => setRenaming(null)} />
                            </>
                          ) : (
                            <>
                              {e.kind === 'file' && (
                                <IconButton
                                  icon="download"
                                  label={`Download ${e.name}`}
                                  onClick={() => download.mutate({ path, e })}
                                />
                              )}
                              {e.kind !== 'other' && !storage && (
                                <IconButton
                                  icon="copy"
                                  label={`Duplicate ${e.name}`}
                                  onClick={() => copy.mutate({ path, e })}
                                />
                              )}
                              {canChange && (
                                <>
                                  <IconButton
                                    icon="rename"
                                    label={`Rename or move ${e.name}`}
                                    onClick={() => setRenaming({ path, draft: path })}
                                  />
                                  <IconButton
                                    icon="remove"
                                    tone="del"
                                    label={`Delete ${e.name}`}
                                    onClick={() => remove.mutate({ path, e })}
                                  />
                                </>
                              )}
                            </>
                          )}
                        </div>
                      </td>
                    </tr>
                    {open_ && children}
                  </>
                );
              }}
            />
          )}
          {entries?.length === 0 && (
            <tr>
              <td colSpan={3} className="py-4 text-muted-foreground">
                This folder is empty.
              </td>
            </tr>
          )}
        </tbody>
      </table>
      {!entries && <Reading query={folder} what="this folder" />}
    </section>
  );
}

type RowOf = (e: DirEntry, path: string, depth: number, children: ReactNode) => ReactNode;

/** A folder's rows (entries: read already), each unfolded folder's own rows under it, one step further in. */
function Rows({ entries, parent, depth, row }: { entries: DirEntry[]; parent: string; depth: number; row: RowOf }) {
  return entries.map((e) => {
    const path = joinPath(parent, e.name);
    return (
      <Fragment key={path}>
        {row(e, path, depth, e.kind === 'folder' && <Unfolded path={path} depth={depth + 1} row={row} />)}
      </Fragment>
    );
  });
}

/** A folder unfolded in place: its rows once read, or that it is empty. */
function Unfolded({ path, depth, row }: { path: string; depth: number; row: RowOf }) {
  const { data } = useQuery({ queryKey: ['files', path], queryFn: () => list(path) });
  if (!data) return null;
  if (!data.length)
    return (
      <tr>
        <td colSpan={3} className="py-2 text-muted-foreground" style={{ paddingLeft: depth * 28 + 24 }}>
          Empty
        </td>
      </tr>
    );
  return <Rows entries={data} parent={path} depth={depth} row={row} />;
}

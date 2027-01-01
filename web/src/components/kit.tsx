// The pieces the Manage pages share: row icons, the switch, a progress panel, the drop zone with "Choose a
// file", and dropping a file anywhere on a page.
import { useRef, useState } from 'react';
import type { ChangeEvent, DragEvent, ReactNode } from 'react';
import { ArrowRightLeft, Check, Copy, Download, Pencil, Trash2, Undo2, Upload, X } from '@/components/icons.tsx';
import type { UseQueryResult } from '@tanstack/react-query';
import { Button } from '@/components/ui/button.tsx';
import { Progress, progressPercent } from '@/components/ui/progress.tsx';
import { cn } from '@/lib/utils.ts';
import { errorText } from '@/link/device.ts';

const ICONS = {
  replace: ArrowRightLeft,
  rename: Pencil,
  remove: Trash2,
  keep: Undo2,
  save: Check,
  cancel: X,
  download: Download,
  copy: Copy,
} as const;
export type IconName = keyof typeof ICONS;

/** A row's icon button: label names it for screen readers and as its tooltip. */
export function IconButton({
  icon,
  label,
  onClick,
  tone,
  disabled,
}: {
  icon: IconName;
  label: string;
  onClick: () => void;
  tone?: 'del' | 'ok';
  disabled?: boolean | undefined;
}) {
  const Shown = ICONS[icon];
  return (
    <button
      type="button"
      className={cn('ib', tone)}
      aria-label={label}
      title={label}
      onClick={onClick}
      disabled={disabled}
    >
      <Shown aria-hidden size={26} />
    </button>
  );
}

/** An on/off switch (role switch); changed: the saved value differs from what runs now (orange). */
export function Switch({
  on,
  label,
  onChange,
  disabled,
  changed = false,
  children,
}: {
  on: boolean;
  label?: string;
  onChange: (on: boolean) => void;
  disabled?: boolean | undefined;
  changed?: boolean;
  children?: ReactNode;
}) {
  return (
    <button
      type="button"
      role="switch"
      aria-checked={on}
      aria-label={label}
      disabled={disabled}
      onClick={() => onChange(!on)}
      className="group flex min-h-11 min-w-11 cursor-pointer items-center gap-3 border-0 bg-transparent p-0 text-[15px] text-soft disabled:cursor-default disabled:text-muted-foreground"
    >
      <span
        aria-hidden
        className={cn(
          'relative block h-[22px] w-10 border group-disabled:opacity-35',
          on ? (changed ? 'border-primary bg-primary' : 'border-foreground bg-foreground') : 'bg-background',
          !on && (changed ? 'border-primary' : 'border-input'),
        )}
      >
        <span
          className={cn(
            'absolute top-0.5 size-4 transition-[left]',
            on ? 'left-5 bg-background' : 'left-0.5 bg-muted-foreground', // orange fills only an on switch
          )}
        />
      </span>
      {children}
    </button>
  );
}

/** A panel of work under way: what, its percent and bar (fraction null: no measure yet), and a line under it. */
export function ProgressPanel({
  title,
  fraction,
  note = 'Keep your OP-XY connected.',
}: {
  title: string;
  fraction: number | null;
  note?: ReactNode;
}) {
  const pct = progressPercent(fraction);
  return (
    <section
      aria-label={title}
      aria-live="polite"
      data-testid="progress"
      className="flex flex-col gap-[18px] border border-line px-8 py-7"
    >
      <div className="flex items-baseline justify-between gap-6">
        <span className="text-xl">{title}</span>
        {pct !== null && <span className="text-xl text-primary tabular-nums">{pct}%</span>}
      </div>
      <Progress label={title} value={pct} />
      <span className="text-muted-foreground">{note}</span>
    </section>
  );
}

/** A file input behind a label styled as a button ("Choose a file"). */
export function ChooseFile({
  label = 'Choose a file',
  accept,
  onFile,
  disabled,
  multiple,
  primary,
}: {
  label?: string | undefined;
  accept?: string | undefined;
  /** files: every one chosen (multiple). */
  onFile: (file: File, files: File[]) => void;
  disabled?: boolean | undefined;
  multiple?: boolean | undefined;
  /** The main button of its place. */
  primary?: boolean | undefined;
}) {
  const pick = (event: ChangeEvent<HTMLInputElement>): void => {
    const files = [...(event.target.files ?? [])];
    event.target.value = '';
    if (files[0]) onFile(files[0], files);
  };
  return (
    <label
      className={cn(
        'flex min-h-11 shrink-0 cursor-pointer items-center justify-center border px-[18px]',
        primary
          ? 'border-primary bg-primary text-base font-medium text-primary-foreground hover:bg-primary/90'
          : 'border-input text-[15px] hover:border-foreground',
        disabled && 'pointer-events-none opacity-45',
      )}
    >
      {label}
      <input type="file" accept={accept} multiple={multiple} className="sr-only" onChange={pick} disabled={disabled} />
    </label>
  );
}

/** The dashed area that takes a file: dropped on the page, or chosen; over: a file is dragged over the page (a drop
 * anywhere on it lands here). */
export function DropZone({
  label,
  text,
  accept,
  onFile,
  disabled,
  multiple,
  over = false,
  compact = false,
  extra,
}: {
  label: string;
  text: string;
  accept?: string | undefined;
  /** files: every one chosen (multiple). */
  onFile: (file: File, files: File[]) => void;
  disabled?: boolean | undefined;
  multiple?: boolean;
  over?: boolean;
  /** One row: the icon (not on a phone, which has no room for it), the text and the button side by side. */
  compact?: boolean;
  /** Below the button: one small line at most. */
  extra?: ReactNode;
}) {
  return (
    <section
      aria-label={label}
      data-testid="drop-zone"
      data-over={over || undefined}
      className={cn(
        'flex items-center border border-dashed',
        compact ? 'gap-4 py-2.5 pr-2.5 pl-4' : 'flex-col gap-3.5 px-8 py-9 text-center',
        over ? 'border-primary bg-[#1a1206] text-primary' : 'border-input',
      )}
    >
      <Upload aria-hidden size={compact ? 20 : 28} className={cn('shrink-0', compact && 'max-md:hidden')} />
      <p className={cn('m-0', compact ? 'flex-1' : 'text-lg')}>{text}</p>
      <ChooseFile
        label={multiple ? 'Choose files' : undefined}
        accept={accept}
        onFile={onFile}
        disabled={disabled}
        multiple={multiple}
      />
      {extra}
    </section>
  );
}

const hasFiles = (e: DragEvent): boolean => [...e.dataTransfer.types].includes('Files');

/**
 * Dropping a file anywhere on a page: the handlers for its main element, and whether a file is over it now (its drop
 * zone shows it). files: every file dropped. A drop while off (work under way) does nothing.
 */
export function useFileDrop(onFile: (file: File, files: File[]) => void, on: boolean) {
  const [over, setOver] = useState(false);
  const depth = useRef(0);
  const handlers = {
    onDragEnter: (e: DragEvent) => {
      if (!hasFiles(e)) return;
      e.preventDefault();
      depth.current += 1;
      if (on) setOver(true);
    },
    onDragOver: (e: DragEvent) => {
      if (!hasFiles(e)) return;
      e.preventDefault();
      e.dataTransfer.dropEffect = on ? 'copy' : 'none';
    },
    onDragLeave: (e: DragEvent) => {
      if (!hasFiles(e)) return;
      depth.current = Math.max(0, depth.current - 1);
      if (depth.current === 0) setOver(false);
    },
    onDrop: (e: DragEvent) => {
      if (!hasFiles(e)) return;
      e.preventDefault();
      depth.current = 0;
      setOver(false);
      const files = [...e.dataTransfer.files];
      if (on && files[0]) onFile(files[0], files);
    },
  };
  const reset = (): void => {
    depth.current = 0;
    setOver(false);
  };
  return { handlers, over, reset };
}

/** A refusal: what was wrong with the file and why, with a way on. */
export function Refused({ title, children, actions }: { title: string; children: ReactNode; actions: ReactNode }) {
  return (
    <section role="alert" aria-label={title} className="flex flex-col gap-[18px] border border-destructive px-8 py-7">
      <div className="flex flex-col gap-1.5">
        <h2 className="m-0 text-[22px] font-normal text-destructive">{title}</h2>
        <p className="m-0 max-w-[640px] text-pretty text-soft">{children}</p>
      </div>
      <div className="flex gap-3">{actions}</div>
    </section>
  );
}

/** A visually hidden page heading (the sidebar names the page). */
export const PageTitle = ({ children }: { children: string }) => <h1 className="sr-only">{children}</h1>;

/** A page's first read of the OP-XY, until it lands: one quiet line, or why it failed with Try again. */
export function Reading({
  query,
  what,
}: {
  query: Pick<UseQueryResult, 'error' | 'isFetching' | 'refetch'>;
  what: string;
}) {
  if (!query.error)
    return (
      <p role="status" className="m-0 text-muted-foreground">
        Reading {what}…
      </p>
    );
  return (
    <div role="alert" className="flex flex-col items-start gap-3">
      <p className="m-0">
        Couldn't read {what}: {errorText(query.error)}
      </p>
      <Button size="sm" disabled={query.isFetching} onClick={() => void query.refetch()}>
        Try again
      </Button>
    </div>
  );
}

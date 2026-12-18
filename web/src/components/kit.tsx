// The pieces the Manage pages share (#457): row icons, the switch, a progress panel, the drop zone with "Choose a
// file", and dropping a file anywhere on a page.
import { useRef, useState } from 'react';
import type { ChangeEvent, DragEvent, ReactNode } from 'react';
import { cn } from '@/lib/utils.ts';

const PATHS = {
  replace: 'M4 9h13l-3-3M20 15H7l3 3',
  rename: 'M4 20h4L19 9l-4-4L4 16v4zM13 7l4 4',
  remove: 'M4 7h16M10 7V4h4v3M6 7l1 13h10l1-13M10 11v6M14 11v6',
  keep: 'M9 14L4 9l5-5M4 9h10a6 6 0 0 1 0 12h-3',
  save: 'M5 12l5 5 9-10',
  cancel: 'M6 6l12 12M18 6L6 18',
  download: 'M12 4v12M7 11l5 5 5-5M5 20h14',
  copy: 'M9 9h11v11H9zM5 15V4h11M14.5 12v5M12 14.5h5',
} as const;
export type IconName = keyof typeof PATHS;

export const Icon = ({ name, size = 26 }: { name: IconName; size?: number }) => (
  <svg
    aria-hidden
    width={size}
    height={size}
    viewBox="0 0 24 24"
    fill="none"
    stroke="currentColor"
    strokeWidth="1.75"
    strokeLinecap="round"
    strokeLinejoin="round"
  >
    <path d={PATHS[name]} />
  </svg>
);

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
  return (
    <button
      type="button"
      className={cn('ib', tone)}
      aria-label={label}
      title={label}
      onClick={onClick}
      disabled={disabled}
    >
      <Icon name={icon} />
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
      className="flex min-h-11 min-w-11 cursor-pointer items-center gap-3 border-0 bg-transparent p-0 text-[15px] text-soft disabled:cursor-default disabled:opacity-35"
    >
      <span
        aria-hidden
        className={cn(
          'relative block h-[22px] w-10 border',
          on ? (changed ? 'border-primary bg-primary' : 'border-foreground bg-foreground') : 'bg-background',
          !on && (changed ? 'border-primary' : 'border-input'),
        )}
      >
        <span
          className={cn(
            'absolute top-0.5 size-4 transition-[left]',
            on ? 'left-5 bg-background' : changed ? 'left-0.5 bg-primary' : 'left-0.5 bg-muted-foreground',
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
  const pct = fraction === null ? null : Math.floor(fraction * 100);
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
      <div
        role="progressbar"
        aria-label={title}
        aria-valuemin={0}
        aria-valuemax={100}
        aria-valuenow={pct ?? undefined}
        className="h-1.5 overflow-hidden bg-muted"
      >
        <div
          className={cn('h-1.5 bg-primary transition-[width] duration-100', pct === null && 'pulse-dot')}
          style={{ width: `${pct === null ? 100 : Math.max(1, (fraction ?? 0) * 100)}%` }}
        />
      </div>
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
}: {
  label?: string;
  accept?: string | undefined;
  onFile: (file: File) => void;
  disabled?: boolean | undefined;
}) {
  const pick = (event: ChangeEvent<HTMLInputElement>): void => {
    const file = event.target.files?.[0];
    event.target.value = '';
    if (file) onFile(file);
  };
  return (
    <label
      className={cn(
        'flex min-h-11 cursor-pointer items-center border border-input px-[18px] text-[15px] hover:border-foreground',
        disabled && 'pointer-events-none opacity-45',
      )}
    >
      {label}
      <input type="file" accept={accept} className="sr-only" onChange={pick} disabled={disabled} />
    </label>
  );
}

const Upload = () => (
  <svg aria-hidden width="28" height="28" viewBox="0 0 28 28" fill="none" stroke="currentColor" strokeWidth="1.5">
    <path d="M14 19V5M8 11l6-6 6 6M5 23h18" />
  </svg>
);

/** The dashed area that takes a file: dropped on the page, or chosen. */
export function DropZone({
  label,
  text,
  accept,
  onFile,
  disabled,
}: {
  label: string;
  text: string;
  accept?: string | undefined;
  onFile: (file: File) => void;
  disabled?: boolean | undefined;
}) {
  return (
    <section
      aria-label={label}
      data-testid="drop-zone"
      className="flex flex-col items-center gap-3.5 border border-dashed border-input px-8 py-9 text-center"
    >
      <Upload />
      <p className="m-0 text-lg">{text}</p>
      <ChooseFile accept={accept} onFile={onFile} disabled={disabled} />
    </section>
  );
}

const hasFiles = (e: DragEvent): boolean => [...e.dataTransfer.types].includes('Files');

/**
 * Dropping a file anywhere on a page: the handlers for its main element, whether a file is over it now, and the overlay
 * that says what a drop does. A drop while off (work under way) does nothing.
 */
export function useFileDrop(onFile: (file: File) => void, on: boolean) {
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
      const file = e.dataTransfer.files[0];
      if (on && file) onFile(file);
    },
  };
  const reset = (): void => {
    depth.current = 0;
    setOver(false);
  };
  return { handlers, over, reset };
}

/** What a drop does, over the whole page while a file is dragged over it. */
export const DropOverlay = ({ text }: { text: string }) => (
  <div
    data-testid="drop-overlay"
    className="pointer-events-none absolute inset-6 z-20 flex items-center justify-center border-2 border-dashed border-primary bg-black/94"
  >
    <span className="text-[32px] tracking-[-0.02em]">{text}</span>
  </div>
);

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

// The live checklist's pieces: a step with its state, its rows (a key cap, or the tick of one that is done), a progress
// bar, and the step's help behind one closed line. The Install page uses them.
import type { ComponentType, ReactNode } from 'react';
import { Check, ChevronRight } from '@/components/icons.tsx';
import { kept } from '@/components/op-xy.tsx';
import { Progress, progressPercent } from '@/components/ui/progress.tsx';
import { cn } from '@/lib/utils.ts';

export type StepState = 'done' | 'now' | 'work' | 'bad' | 'todo';

const Key = ({ children }: { children: ReactNode }) => (
  <kbd className="mx-0.5 inline-grid h-6 min-w-[26px] place-items-center border border-b-[3px] border-input px-1.5 align-[1px] font-mono text-[13px] leading-none font-bold">
    {children}
  </kbd>
);

/** A row of a step: a key to press (or an icon, or none) and what it does; done: dimmed, with a tick in the icon's place.
 * The keys' column is there when a row of the list has one. */
export const Do = ({
  k,
  icon: Icon,
  done = false,
  children,
}: {
  k?: string;
  icon?: ComponentType<{ size: number; className: string; 'aria-hidden': true }>;
  done?: boolean;
  children: ReactNode;
}) => (
  <li
    data-done={done || undefined}
    className={cn(
      'grid items-baseline gap-3 group-has-data-mark/dos:grid-cols-[56px_minmax(0,1fr)]',
      done && 'text-muted-foreground',
    )}
  >
    <span data-mark={k || done || !!Icon || undefined} className="hidden group-has-data-mark/dos:block">
      {k ? (
        <Key>{k}</Key>
      ) : done ? (
        <Check role="img" aria-label="check mark" size={18} className="ml-1.5 inline align-[-3px]" />
      ) : (
        Icon && <Icon aria-hidden size={18} className="ml-1.5 inline align-[-3px]" />
      )}
    </span>
    <span>{children}</span>
  </li>
);
export const Dos = ({ children }: { children: ReactNode }) => (
  <ol className="group/dos m-0 flex list-none flex-col gap-2.5 p-0">{children}</ol>
);

export function Step({
  n,
  state,
  title,
  tag,
  children,
}: {
  n: number;
  state: StepState;
  title: ReactNode;
  /** Beside the title while the step is current, or below it where both don't fit. */
  tag?: string | undefined;
  children?: ReactNode;
}) {
  const current = state === 'now' || state === 'work';
  return (
    <li data-step={n} data-state={state} className="grid grid-cols-[28px_minmax(0,1fr)] gap-x-5 gap-y-1 border-t py-6">
      <span
        aria-hidden
        className={cn(
          // round, unlike the square key caps the steps show
          'grid size-7 place-items-center rounded-full border border-line text-sm text-[#6e6e6e]',
          state === 'done' && 'border-foreground bg-foreground text-background',
          current && 'border-primary text-primary',
          state === 'bad' && 'border-destructive text-destructive',
        )}
      >
        {state === 'done' ? <Check size={16} className="translate-y-[0.33px]" /> : state === 'bad' ? '!' : n}
      </span>
      <div
        className={cn(
          'flex min-w-0 flex-col gap-3',
          state === 'todo' && 'text-[#6e6e6e]',
          state === 'done' && 'text-muted-foreground',
        )}
      >
        <h2 className="m-0 flex min-h-7 flex-wrap items-center gap-x-3 gap-y-1.5 text-xl font-normal">
          <span>{title}</span>
          {current && tag && (
            <span className="shrink-0 border border-primary px-1.5 text-[13px] leading-5 text-primary">{tag}</span>
          )}
        </h2>
        {children}
      </div>
    </li>
  );
}

export const Steps = ({ label, children }: { label: string; children: ReactNode }) => (
  <ol aria-label={label} className="m-0 flex list-none flex-col border-b p-0">
    {children}
  </ol>
);

/** More rows under a step's done ones, set apart. */
export const Next = ({ testid, children }: { testid: string; children: ReactNode }) => (
  <div data-testid={testid} className="flex flex-col gap-2.5 border-l-2 border-primary pl-4">
    {children}
  </div>
);

/** Work with its bar: fraction null shows no measure, undefined no bar (the owner's turn). */
export function Bar({ label, fraction }: { label: string; fraction: number | null | undefined }) {
  const pct = progressPercent(fraction ?? null);
  return (
    <div role="status" data-testid="bar" className="flex flex-col gap-3 pt-2">
      <div className="flex justify-between gap-6">
        <span>{kept(label)}</span>
        <span className="shrink-0 text-primary tabular-nums">{pct !== null && `${pct}%`}</span>
      </div>
      {fraction !== undefined && <Progress label={label} value={pct} />}
    </div>
  );
}

/** What to do when a step does not go as it says: closed until asked. */
export const Help = ({ children }: { children: ReactNode }) => (
  <details data-testid="help" className="group text-sm text-soft">
    <summary className="flex min-h-11 w-fit cursor-pointer list-none items-center gap-2 text-[15px] text-muted-foreground [&::-webkit-details-marker]:hidden">
      <ChevronRight aria-hidden size={14} className="transition-transform group-open:rotate-90" />
      <span>Need help?</span>
    </summary>
    <div className="flex flex-col gap-2 text-pretty">{children}</div>
  </details>
);

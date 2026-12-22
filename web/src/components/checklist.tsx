// The live checklist's pieces: a step with its state, ticks the page sets when it sees something happen, a key
// cap, the help that opens by itself when a step stalls, and a progress bar. The Install page and the update use them.
import { useEffect, useState } from 'react';
import type { ReactNode } from 'react';
import { ChevronRight } from '@/components/icons.tsx';
import { OpXy } from '@/components/op-xy.tsx';
import { Progress, progressPercent } from '@/components/ui/progress.tsx';
import { cn } from '@/lib/utils.ts';

export type StepState = 'done' | 'now' | 'work' | 'bad' | 'todo';

/** The time now, again every ms (the stall help follows it). */
function useNow(ms = 1000): number {
  const [now, setNow] = useState(() => Date.now());
  useEffect(() => {
    const timer = setInterval(() => setNow(Date.now()), ms);
    return () => clearInterval(timer);
  }, [ms]);
  return now;
}

export const Key = ({ children }: { children: ReactNode }) => (
  <kbd className="mx-0.5 inline-grid h-6 min-w-[26px] place-items-center border border-b-[3px] border-input px-1.5 align-[1px] font-mono text-[13px] leading-none font-bold">
    {children}
  </kbd>
);

/** A row of a step: a key to press (or none) and what it does. */
export const Do = ({ k, children }: { k?: string; children: ReactNode }) => (
  <li className="grid grid-cols-[56px_minmax(0,1fr)] items-baseline gap-3">
    <span>{k && <Key>{k}</Key>}</span>
    <span>{children}</span>
  </li>
);
export const Dos = ({ children }: { children: ReactNode }) => (
  <ol className="m-0 flex list-none flex-col gap-2.5 p-0">{children}</ol>
);

export function Step({
  n,
  state,
  title,
  tag = 'Your turn',
  children,
}: {
  n: number;
  state: StepState;
  title: string;
  /** What the current step waits on: the owner (Your turn) or the OP-XY. */
  tag?: string;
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
        {state === 'done' ? '\u2713' : state === 'bad' ? '!' : n}
      </span>
      <div
        className={cn(
          'flex min-w-0 flex-col gap-3',
          state === 'todo' && 'text-[#6e6e6e]',
          state === 'done' && 'text-muted-foreground',
        )}
      >
        <h2 className="m-0 flex min-h-7 items-center gap-3 text-xl font-normal">
          {title}
          {current && <span className="border border-primary px-1.5 text-[13px] leading-5 text-primary">{tag}</span>}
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

export const Ticks = ({ children }: { children: ReactNode }) => (
  <ul className="m-0 flex list-none flex-col gap-1 p-0 text-sm">{children}</ul>
);

/** A tick the page sets itself; note: how it knows. */
export const Tick = ({ ok, children, note }: { ok: boolean; children: ReactNode; note?: string | undefined }) => (
  <li data-tick={ok ? 'done' : 'open'} className={cn('flex items-baseline gap-2', !ok && 'text-muted-foreground')}>
    <span
      aria-hidden
      className={cn(
        'flex size-3.5 shrink-0 translate-y-0.5 items-center justify-center border text-[10px] leading-none font-bold',
        ok ? 'border-foreground bg-foreground text-background' : 'border-input',
      )}
    >
      {ok ? '\u2713' : ''}
    </span>
    <span>
      {children}
      {note && <i className="ml-1 text-xs text-muted-foreground not-italic">{note}</i>}
    </span>
  </li>
);

/** Work with its bar: fraction null shows no measure, undefined no bar (the owner's turn); silentMs past 2 s says the OP-XY stopped answering. */
export function Bar({
  label,
  fraction,
  detail,
  silentMs = 0,
}: {
  label: string;
  fraction: number | null | undefined;
  detail?: string | undefined;
  silentMs?: number;
}) {
  const pct = progressPercent(fraction ?? null);
  return (
    <div role="status" data-testid="bar" className="flex flex-col gap-3 pt-2">
      <div className="flex justify-between gap-6">
        <span>{label}</span>
        <span className="text-primary tabular-nums">{detail ?? (pct !== null ? `${pct}%` : '')}</span>
      </div>
      {fraction !== undefined && <Progress label={label} value={pct} />}
      {silentMs > 2000 && (
        <p data-testid="silent" className="m-0 text-sm text-primary">
          Your <OpXy /> stopped answering {Math.floor(silentMs / 1000)} s ago. Keep it connected: this page waits.
        </p>
      )}
    </div>
  );
}

/** "Taking a while?": closed until asked, open by itself once the step has taken STALL_MS. */
export function StallHelp({ since, stallMs, children }: { since: number; stallMs: number; children: ReactNode }) {
  const now = useNow(1000);
  const [choice, setChoice] = useState<boolean | null>(null); // the owner's own open or close, once made
  const open = choice ?? now - since >= stallMs;
  return (
    <Disclosure summary="Taking a while?" open={open} onToggle={setChoice} testId="stall-help">
      {children}
    </Disclosure>
  );
}

/** A step's help behind one quiet line (summary), opened by the owner; open (with onToggle) to drive it. */
export function Disclosure({
  summary,
  open,
  onToggle,
  testId,
  children,
}: {
  summary: string;
  open?: boolean;
  onToggle?: (open: boolean) => void;
  testId: string;
  children: ReactNode;
}) {
  return (
    <details
      data-testid={testId}
      open={open}
      onToggle={(e) => {
        const now = (e.target as HTMLDetailsElement).open;
        if (onToggle && now !== open) onToggle(now);
      }}
      className="group text-sm text-soft"
    >
      <summary className="flex min-h-11 w-fit cursor-pointer list-none items-center gap-2 text-[15px] text-muted-foreground [&::-webkit-details-marker]:hidden">
        <ChevronRight aria-hidden size={14} className="transition-transform group-open:rotate-90" />
        {summary}
      </summary>
      <div className="flex flex-col gap-2 text-pretty">{children}</div>
    </details>
  );
}

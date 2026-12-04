// The live checklist's pieces (#283): a step with its state, ticks the page sets when it sees something happen, a key
// cap, the help that opens by itself when a step stalls, and a progress bar. The Install page and the update use them.
import { useEffect, useState } from 'react';
import type { ReactNode } from 'react';
import { Progress } from '@/components/ui/progress.tsx';
import { cn } from '@/lib/utils.ts';

export type StepState = 'done' | 'now' | 'work' | 'bad' | 'todo';

/** The time now, again every ms while on (the stall help and the silence note follow it). */
export function useNow(ms = 1000, on = true): number {
  const [now, setNow] = useState(() => Date.now());
  useEffect(() => {
    if (!on) return;
    const timer = setInterval(() => setNow(Date.now()), ms);
    return () => clearInterval(timer);
  }, [ms, on]);
  return now;
}

export const Key = ({ children }: { children: ReactNode }) => (
  <kbd className="mx-px inline-grid h-6 min-w-[26px] place-items-center rounded-[5px] border border-b-[3px] border-border bg-secondary px-1.5 font-mono text-[13px] font-bold leading-none">
    {children}
  </kbd>
);

export function Step({
  n,
  state,
  title,
  children,
}: {
  n: number;
  state: StepState;
  title: string;
  children?: ReactNode;
}) {
  return (
    <li
      data-step={n}
      data-state={state}
      className={cn(
        'grid grid-cols-[28px_minmax(0,1fr)] gap-x-3 gap-y-1 border-t px-4 py-3.5 first:border-t-0',
        (state === 'now' || state === 'work') && 'shadow-[inset_3px_0_0_var(--color-primary)]',
        state === 'bad' && 'shadow-[inset_3px_0_0_var(--color-destructive)]',
      )}
    >
      <span
        aria-hidden
        className={cn(
          'grid size-6 place-items-center rounded-full border-[1.5px] text-xs font-bold text-muted-foreground',
          state === 'done' && 'border-[var(--color-ok,#5ad19a)] bg-[var(--color-ok,#5ad19a)] text-black',
          (state === 'now' || state === 'work') && 'border-primary text-primary',
          state === 'bad' && 'border-destructive text-destructive',
        )}
      >
        {state === 'done' ? '✓' : state === 'bad' ? '!' : n}
      </span>
      <div className={cn('flex min-w-0 flex-col gap-2', state === 'todo' && 'opacity-60')}>
        <h3 className="m-0 text-[15px] font-semibold">
          {title}
          {state === 'now' && (
            <span className="ml-2 rounded-sm border border-primary px-1.5 align-[2px] text-[11.5px] font-semibold tracking-wide text-primary uppercase">
              Your turn
            </span>
          )}
        </h3>
        {children}
      </div>
    </li>
  );
}

export const Steps = ({ label, children }: { label: string; children: ReactNode }) => (
  <ol aria-label={label} className="mb-4 flex list-none flex-col overflow-hidden rounded-lg border bg-card p-0">
    {children}
  </ol>
);

export const Ticks = ({ children }: { children: ReactNode }) => (
  <ul className="m-0 flex list-none flex-col gap-0.5 p-0 text-[13px]">{children}</ul>
);

/** A tick the page sets itself; note: how it knows. */
export const Tick = ({ ok, children, note }: { ok: boolean; children: ReactNode; note?: string | undefined }) => (
  <li data-tick={ok ? 'done' : 'open'} className={cn('flex items-baseline gap-2', !ok && 'text-muted-foreground')}>
    <span
      aria-hidden
      className={cn('size-2.5 shrink-0 rounded-[2px] border-[1.5px]', ok && 'border-primary bg-primary')}
    />
    <span>
      {ok ? '✓ ' : ''}
      {children}
      {note && <i className="ml-1 text-xs text-muted-foreground not-italic">{note}</i>}
    </span>
  </li>
);

/** Work with its bar: fraction null shows no measure; silentMs past 2 s says the OP–XY stopped answering. */
export function Bar({
  label,
  fraction,
  detail,
  silentMs = 0,
}: {
  label: string;
  fraction: number | null;
  detail?: string | undefined;
  silentMs?: number;
}) {
  return (
    <div role="status" data-testid="bar" className="flex flex-col gap-1.5">
      <div className="flex justify-between gap-2.5 text-[13.5px]">
        <b className="font-semibold">{label}</b>
        <span className="font-mono text-muted-foreground">
          {detail ?? (fraction !== null ? `${Math.floor(fraction * 100)}%` : '')}
        </span>
      </div>
      <Progress
        value={fraction === null ? 100 : Math.max(2, fraction * 100)}
        className={cn(fraction === null && 'opacity-50')}
      />
      {silentMs > 2000 && (
        <p data-testid="silent" className="text-[13px] text-warn">
          Your OP–XY stopped answering {Math.floor(silentMs / 1000)} s ago. Keep it connected: this page waits.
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
    <details
      data-testid="stall-help"
      open={open}
      onToggle={(e) => {
        const now = (e.target as HTMLDetailsElement).open;
        if (now !== open) setChoice(now);
      }}
      className="rounded-md border bg-secondary px-3 py-2 text-[13px]"
    >
      <summary className="cursor-pointer font-medium">Taking a while?</summary>
      <div className="mt-2 flex flex-col gap-2">{children}</div>
    </details>
  );
}

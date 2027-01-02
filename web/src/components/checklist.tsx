// The live checklist's pieces: a step with its state, its rows (a button, or the tick of one that is done), a progress
// bar, and the step's help behind one closed line. The Install page uses them.
import type { ComponentType, ReactNode } from 'react';
import { DeviceButton } from '@/components/device-button.tsx';
import type { DeviceButtonName } from '@/components/device-button.tsx';
import { Check, ChevronRight } from '@/components/icons.tsx';
import { kept } from '@/components/op-xy.tsx';
import { Progress, progressPercent } from '@/components/ui/progress.tsx';
import { cn } from '@/lib/utils.ts';

export type StepState = 'done' | 'now' | 'work' | 'bad' | 'todo';

/** A row of a step: a button of the OP-XY (or an icon, or none) and what to do; done: dimmed, with a tick in the icon's
 * place. The buttons' column is there when a row of the list has one. */
export const Do = ({
  button,
  icon: Icon,
  done = false,
  children,
}: {
  button?: DeviceButtonName;
  icon?: ComponentType<{ size: number; className: string; 'aria-hidden': true }>;
  done?: boolean;
  children: ReactNode;
}) => (
  <li
    data-done={done || undefined}
    className={cn(
      'grid items-center gap-3 group-has-data-mark/dos:grid-cols-[56px_minmax(0,1fr)]',
      done && 'text-muted-foreground',
    )}
  >
    <span
      data-mark={button || done || !!Icon || undefined}
      className={cn('hidden group-has-data-mark/dos:block', button && done && 'opacity-55')}
    >
      {button ? (
        <DeviceButton name={button} big />
      ) : done ? (
        <Check role="img" aria-label="check mark" size={18} className="ml-[15px] block" />
      ) : (
        Icon && <Icon aria-hidden size={18} className="ml-[15px] block" />
      )}
    </span>
    <span>{children}</span>
  </li>
);
export const Dos = ({ children }: { children: ReactNode }) => (
  <ol className="group/dos m-0 flex list-none flex-col gap-2.5 p-0">{children}</ol>
);

/** A line to do beside no button: an empty circle, orange when it is the next one; done: a tick. */
export const Task = ({ state, children }: { state: 'done' | 'next' | 'later'; children: ReactNode }) => (
  <li
    data-task={state}
    className={cn(
      'grid grid-cols-[18px_minmax(0,1fr)] gap-3',
      state === 'later' && 'text-soft',
      state === 'done' && 'text-muted-foreground',
    )}
  >
    {state === 'done' ? (
      <Check role="img" aria-label="check mark" size={18} className="mt-1 block" />
    ) : (
      <span
        aria-hidden
        className={cn('mt-1 size-[18px] rounded-full border-2', state === 'next' ? 'border-primary' : 'border-input')}
      />
    )}
    <span>{children}</span>
  </li>
);
export const Tasks = ({ className, children }: { className?: string; children: ReactNode }) => (
  <ol className={cn('m-0 flex list-none flex-col gap-2.5 p-0', className)}>{children}</ol>
);

/** A way past something, below it. */
export const Skip = ({ onClick, children }: { onClick: () => void; children: ReactNode }) => (
  <button
    type="button"
    className="min-h-11 w-fit cursor-pointer border-0 bg-transparent p-0 text-sm text-muted-foreground underline"
    onClick={onClick}
  >
    {children}
  </button>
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

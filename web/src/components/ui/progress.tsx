// Use the same whole percentage for the bar, its accessible value and any visible number.
import { Progress as ProgressPrimitive } from 'radix-ui';
import { cn } from '@/lib/utils.ts';

export function progressPercent(fraction: number | null): number | null {
  if (fraction === null || !Number.isFinite(fraction)) return null;
  return Math.min(100, Math.max(0, Math.floor(fraction * 100)));
}

/** A null value means work without a known total. Keep it distinct from completed work even with motion off. */
export function Progress({ label, value, className }: { label: string; value: number | null; className?: string }) {
  return (
    <ProgressPrimitive.Root
      data-slot="progress"
      aria-label={label}
      value={value}
      className={cn('relative h-1.5 w-full overflow-hidden bg-muted', className)}
    >
      <ProgressPrimitive.Indicator
        className={cn(
          'h-full bg-primary',
          value === null ? 'pulse-dot mx-auto w-1/3' : 'w-full transition-transform duration-100',
        )}
        style={value === null ? undefined : { transform: `translateX(${value - 100}%)` }}
      />
    </ProgressPrimitive.Root>
  );
}

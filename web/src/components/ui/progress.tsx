// Use the same whole percentage for the bar, its accessible value and any visible number.
import { Progress as ProgressPrimitive } from 'radix-ui';
import { cn } from '@/lib/utils.ts';

export function progressPercent(fraction: number | null): number | null {
  if (fraction === null || !Number.isFinite(fraction)) return null;
  return Math.min(100, Math.max(0, Math.floor(fraction * 100)));
}

/** A null value means work without a known total (waiting-bar, index.css). The key: a new indicator between the two, so
 * the bar never slides from where the moving segment was. */
export function Progress({ label, value, className }: { label: string; value: number | null; className?: string }) {
  return (
    <ProgressPrimitive.Root
      data-slot="progress"
      aria-label={label}
      value={value}
      className={cn('relative h-1.5 w-full overflow-hidden bg-muted', className)}
    >
      <ProgressPrimitive.Indicator
        key={value === null ? 'waiting' : 'measured'}
        className={cn('h-full', value === null ? 'waiting-bar' : 'w-full bg-primary transition-transform duration-100')}
        style={value === null ? undefined : { transform: `translateX(${value - 100}%)` }}
      />
    </ProgressPrimitive.Root>
  );
}

// shadcn/ui Input.
import type { ComponentProps } from 'react';
import { cn } from '@/lib/utils.ts';

export function Input({ className, type = 'text', ...props }: ComponentProps<'input'>) {
  return (
    <input
      type={type}
      data-slot="input"
      className={cn(
        'min-h-11 w-full min-w-0 border border-input bg-background px-3 py-2 text-lg outline-none focus-visible:border-primary',
        className,
      )}
      {...props}
    />
  );
}

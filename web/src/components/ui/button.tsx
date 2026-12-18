// shadcn/ui Button.
import { Slot } from 'radix-ui';
import { cva } from 'class-variance-authority';
import type { VariantProps } from 'class-variance-authority';
import type { ComponentProps } from 'react';
import { cn } from '@/lib/utils.ts';

export const buttonVariants = cva(
  'inline-flex shrink-0 cursor-pointer items-center justify-center gap-2 whitespace-nowrap border text-[15px] transition-colors outline-none disabled:pointer-events-none disabled:opacity-45',
  {
    variants: {
      variant: {
        default: 'border-primary bg-primary text-base font-medium text-primary-foreground hover:bg-primary/90',
        destructive: 'border-primary bg-primary text-base font-medium text-primary-foreground hover:bg-primary/90',
        outline: 'border-input bg-transparent text-foreground hover:border-foreground',
        danger: 'border-input bg-transparent text-foreground hover:border-primary hover:text-primary',
        ghost: 'border-transparent bg-transparent text-muted-foreground hover:text-foreground',
        link: 'h-auto border-transparent bg-transparent p-0 text-foreground underline underline-offset-4 hover:text-primary',
      },
      size: { default: 'min-h-11 px-[18px]', sm: 'min-h-8 px-2.5 text-sm' },
    },
    defaultVariants: { variant: 'outline', size: 'default' },
  },
);

export function Button({
  className,
  variant,
  size,
  asChild = false,
  ...props
}: ComponentProps<'button'> & VariantProps<typeof buttonVariants> & { asChild?: boolean }) {
  const Comp = asChild ? Slot.Root : 'button';
  return (
    <Comp data-slot="button" type="button" className={cn(buttonVariants({ variant, size, className }))} {...props} />
  );
}

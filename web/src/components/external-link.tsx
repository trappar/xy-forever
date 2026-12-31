// A link that leaves the site: its words, then the external arrow. Every such link carries it, and nothing else does.
import type { MouseEventHandler, ReactNode } from 'react';
import { ArrowUpRight } from '@/components/icons.tsx';
import { cn } from '@/lib/utils.ts';

export function ExternalLink({
  href,
  children,
  className,
  arrowClassName,
  newTab = false,
  label,
  onClick,
  disabled = false,
}: {
  href: string;
  children: ReactNode;
  className?: string;
  /** The arrow's own classes (the header hides it where an icon stands for the words). */
  arrowClassName?: string;
  /** The accessible name, when the words are hidden at some widths. */
  label?: string;
  /** A download or a page beside this one (the Install page keeps its place). */
  newTab?: boolean;
  onClick?: MouseEventHandler<HTMLAnchorElement>;
  /** Dimmed, and leads nowhere. */
  disabled?: boolean;
}) {
  return (
    <a
      {...(disabled ? { role: 'link', 'aria-disabled': true } : { href, onClick })}
      aria-label={label}
      className={cn('inline-flex items-center gap-1 aria-disabled:opacity-50', className)}
      {...(newTab ? { target: '_blank', rel: 'noopener noreferrer' } : {})}
    >
      {children}
      <ArrowUpRight aria-hidden size={14} className={cn('shrink-0', arrowClassName)} />
    </a>
  );
}

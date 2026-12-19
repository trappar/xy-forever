// The OP-XY's PLAY key as it looks: a round key with a play triangle (an inline SVG, read as "PLAY"). Inline in a line
// of text, or large beside a step.
import { cn } from '@/lib/utils.ts';

export const PlayKey = ({ large = false }: { large?: boolean }) => (
  <kbd
    className={cn(
      'inline-grid shrink-0 place-items-center rounded-full border border-b-[3px] border-input text-foreground',
      large ? 'size-8' : 'mx-0.5 size-6 align-[-6px]',
    )}
  >
    <svg
      role="img"
      aria-label="PLAY"
      width={large ? 12 : 9}
      height={large ? 12 : 9}
      viewBox="0 0 10 10"
      fill="currentColor"
    >
      <path d="M3 1l6 4-6 4z" />
    </svg>
  </kbd>
);

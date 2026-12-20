// The OP-XY's PLAY key as it looks: a round key with a play triangle (an inline SVG, read as "PLAY"). Inline, it is
// sized to the text and centred on the line; large, it stands beside a step.
import { cn } from '@/lib/utils.ts';

export const PlayKey = ({ large = false }: { large?: boolean }) => (
  <kbd
    className={cn(
      'inline-grid shrink-0 place-items-center rounded-full border border-input text-foreground',
      large ? 'size-8 border-b-[3px]' : 'mx-[0.2em] size-[1.2em] align-middle',
    )}
  >
    <svg
      role="img"
      aria-label="PLAY"
      viewBox="0 0 10 10"
      fill="currentColor"
      className={large ? 'size-3' : 'size-[0.5em]'}
    >
      <path d="M3 1l6 4-6 4z" />
    </svg>
  </kbd>
);

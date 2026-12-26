// The OP-XY's PLAY key as it looks: a round key with a play triangle (an inline SVG, read as "PLAY"), sized to the
// text and centred on the line.

export const PlayKey = () => (
  <kbd className="mx-[0.2em] inline-grid size-[1.2em] shrink-0 place-items-center rounded-full border border-input align-middle text-foreground">
    <svg role="img" aria-label="PLAY" viewBox="0 0 10 10" fill="currentColor" className="size-[0.5em]">
      <path d="M3 1l6 4-6 4z" />
    </svg>
  </kbd>
);

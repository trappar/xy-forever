// The OP-XY's buttons as they look: a round button in a square tile, with its print on it. Our own drawings, one set for
// every place that names a physical button. A button's LED is left out: it can't be seen on the real one.
import type { ReactNode } from 'react';
import { cn } from '@/lib/utils.ts';

const print = (text: string | number, x: number, y: number, size: number, weight = 400) => (
  <text x={x} y={y} fontSize={size} fontWeight={weight} textAnchor="middle">
    {text}
  </text>
);
const line = { fill: 'none', stroke: 'currentColor' };
const under = (n: number) => ({ label: `button ${n}`, face: print(n, 24, 31.5, 21) });
const track = (n: number, icon: ReactNode) => ({
  label: `track button ${n}`,
  face: (
    <>
      {print(n, 13.5, 30, 16)}
      {icon}
    </>
  ),
});

/** m1 to m4: under the screen. t2 to t8: the track buttons below the knobs, which TE Boot's numbers mean (the piano
 * keys have numbers too). */
const BUTTONS = {
  com: { label: 'COM', face: print('com', 24, 28, 13) },
  play: { label: 'PLAY', face: <path d="M19 16.5l13 7.5-13 7.5z" /> },
  stop: {
    label: 'STOP',
    face: <path {...line} strokeWidth={1.9} d="M18 21l3-3M18 25.5l7.5-7.5M18 30l12-12M22.5 30l7.5-7.5M27 30l3-3" />,
  },
  m1: under(1),
  m2: under(2),
  m3: under(3),
  m4: under(4),
  t2: track(2, <path d="M22.5 24.5a7 7 0 0 1 14 0zM25.5 26h8v2h-8zM22.5 28.5h14v1.6h-14z" />),
  t3: track(
    3,
    <>
      <g {...line} strokeWidth={1.4}>
        <circle cx={29.5} cy={24.5} r={6.3} />
        <path d="M25.2 24.5h2M31.8 24.5h2M26.5 21.3l1.3 1.3M32.5 21.3l-1.3 1.3M29.5 20v1.9" />
      </g>
      <path d="M28 28.5h3v2.2h-3z" />
    </>,
  ),
  t5: track(
    5,
    <>
      <path d="M21 20.3h2.5v-1.5h7.5l1.5 1.5h4.5v1.6h-4.5l-1.5 1.5h-7.5v-1.5h-2.5z" />
      <circle cx={26} cy={28.5} r={2.3} />
      <circle cx={33} cy={28.5} r={1.8} {...line} strokeWidth={1.2} />
    </>,
  ),
  t8: track(
    8,
    <>
      <rect x={21.5} y={18.5} width={16.5} height={10.5} {...line} strokeWidth={1.3} />
      {print('FX', 29.8, 27, 9.5, 700)}
      <path d="M23.3 32h1.3v5h-1.3zM26 32h1.3v5h-1.3z" />
    </>,
  ),
} satisfies Record<string, { label: string; face: ReactNode }>;

export type DeviceButtonName = keyof typeof BUTTONS;

/** A button in a line of text, sized to it. big: 48 px, on its own. named: its name stands before it ("PLAY ▶"), on the
 * same line, and is read once. */
export function DeviceButton({
  name,
  big = false,
  named = false,
}: {
  name: DeviceButtonName;
  big?: boolean;
  named?: boolean;
}) {
  const { label, face } = BUTTONS[name];
  const drawing = (
    <svg
      viewBox="0 0 48 48"
      {...(named ? { 'aria-hidden': true } : { role: 'img', 'aria-label': label })}
      data-button={name}
      className={cn(
        'text-[#f2f2f2]',
        big ? 'block size-12' : 'mx-[0.05em] -mt-[0.3em] -mb-[0.2em] inline-block size-[1.75em] align-middle',
      )}
    >
      <rect x={0.75} y={0.75} width={46.5} height={46.5} rx={4} fill="#161718" stroke="#55575a" strokeWidth={1.5} />
      <circle cx={24} cy={24} r={20.5} fill="#2b2c2e" stroke="#6b6d70" strokeWidth={1.2} />
      <g fill="currentColor">{face}</g>
    </svg>
  );
  if (!named) return drawing;
  return (
    <span className="whitespace-nowrap">
      {label} {drawing}
    </span>
  );
}

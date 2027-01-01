// The OP-XY from above, 17 by 6 tiles, with the control to use in orange. Our own drawing, made after the official guide's
// layout page. The buttons of a text are device-button.tsx's.
import type { ReactNode } from 'react';

const TILE = 32,
  EDGE = 8,
  WIDTH = 17 * TILE + 2 * EDGE,
  HEIGHT = 6 * TILE + 2 * EDGE;
const at = (column: number, row: number): [number, number] => [EDGE + column * TILE, EDGE + row * TILE];
const KNOBS = ['#3b3d42', '#7b7f87', '#b9bbbd', '#f0f0ed'];
const GREY = '#d0d0d0';
/** The black keys: where each one's tile begins and ends, and its button. */
const BLACK_KEYS = [
  [3, 4.5, 4],
  [4.5, 5.5, 5],
  [5.5, 7, 6],
  [7, 8.5, 8],
  [8.5, 10, 9],
  [10, 11.5, 11],
  [11.5, 12.5, 12],
  [12.5, 14, 13],
  [14, 15.5, 15],
  [15.5, 17, 16],
] as const;

const range = (n: number): number[] => Array.from({ length: n }, (_, i) => i);
const number = (n: number, fill: string) => {
  const [x, y] = at(4.5 + n, 2.5);
  return (
    <text key={`n${n}`} x={x} y={y + 5} textAnchor="middle" fontSize={14} fill={fill}>
      {n + 1}
    </text>
  );
};

function body(): ReactNode {
  const parts: ReactNode[] = [];
  const add = (part: (key: number) => ReactNode): void => void parts.push(part(parts.length));
  const tile = (column: number, row: number, width = 1, height = 1, fill = '#202122'): void => {
    const [x, y] = at(column, row);
    add((key) => (
      <rect
        key={key}
        x={x + 1}
        y={y + 1}
        width={width * TILE - 2}
        height={height * TILE - 2}
        rx={fill === '#000' ? 0 : 2}
        fill={fill}
      />
    ));
  };
  const round = (column: number, row: number, r = 11, fill = '#3a3b3d'): void => {
    const [cx, cy] = at(column, row);
    add((key) => <circle key={key} cx={cx} cy={cy} r={r} fill={fill} />);
  };
  // the speaker, the encoder above two buttons, the screen, the knobs
  tile(0, 0, 2, 2);
  for (const i of range(9))
    for (const j of range(9))
      if (Math.hypot(i - 4, j - 4) < 4.6) round(0.32 + i * 0.17, 0.32 + j * 0.17, 1.2, '#8a8a8a');
  tile(2, 0, 2);
  round(2.5, 0.5, 10, '#8a8a8a');
  for (const column of [2, 3]) {
    tile(column, 1);
    round(column + 0.5, 1.5);
  }
  tile(4, 0, 4, 2, '#000');
  for (const [y, width, fill] of [
    [14, 46, '#777'],
    [29, 78, '#fff'],
    [44, 58, '#777'],
  ] as const)
    add((key) => <rect key={key} x={at(4, 0)[0] + 12} y={EDGE + y} width={width} height={3} fill={fill} />);
  KNOBS.forEach((fill, n) => {
    tile(8 + 2 * n, 0, 2, 2);
    for (const [r, colour] of [
      [19.5, '#0b0b0b'],
      [18, fill],
      [10, '#0b0b0b'],
      [8.5, fill],
    ] as const)
      round(9 + 2 * n, 1, r, colour);
  });
  for (const row of range(6))
    for (const column of range(17)) {
      if (row < 2 && column < 16) continue;
      if (row === 3 && column < 16) {
        const v = 40 + Math.floor(column / 2) * 24;
        tile(column, 3, 1, 1, `rgb(${v},${v},${v})`);
        round(column + 0.5, 3.5, 10, `rgb(${v - 12},${v - 12},${v - 12})`);
      } else if (row !== 4 || column <= 2) {
        tile(column, row);
        round(column + 0.5, row + 0.5);
      }
    }
  for (const [from, to, button] of BLACK_KEYS) {
    tile(from, 4, to - from);
    round(button, 4.5);
  }
  for (const n of range(4)) add(() => number(n, GREY));
  const [x, y] = at(1.5, 4.5);
  add((key) => <path key={key} d={`M${x - 3} ${y - 4.5}l8 4.5-8 4.5z`} fill={GREY} />);
  return parts;
}
const BODY = body();

/** turn and push: a knob; button: one under the screen; power: PLAY and the power switch. */
export type PictureMark = 'turn' | 'push' | 'button' | 'power';

/** n: which knob or button, from the left, from 1. */
function mark(what: PictureMark, n: number): ReactNode {
  if (what === 'button')
    return range(4).map((i) => {
      const [cx, cy] = at(4.5 + i, 2.5),
        on = i === n - 1;
      return (
        <g key={i}>
          <circle
            className={on ? 'picture-pulse' : undefined}
            cx={cx}
            cy={cy}
            r={on ? 15 : 13}
            fill={on ? 'var(--color-primary)' : 'none'}
            stroke={on ? 'var(--color-primary)' : '#bdbdbd'}
            strokeWidth={2.5}
          />
          {on && number(i, '#000')}
        </g>
      );
    });
  if (what === 'power') {
    const [x, y] = at(1.5, 4.5),
      side = EDGE + 4.8 * TILE;
    return (
      <g fill="var(--color-primary)" fontSize={17}>
        <circle className="picture-pulse" cx={x} cy={y} r={17} />
        <path d={`M${x - 5} ${y - 7}l12 7-12 7z`} fill="#000" />
        <text x={x} y={HEIGHT + 20} textAnchor="middle">
          PLAY
        </text>
        <rect x={WIDTH - 3} y={side} width={8} height={26} rx={2} />
        <text x={WIDTH + 4} y={HEIGHT + 20} textAnchor="end">
          power switch
        </text>
        <path
          d={`M${x} ${y + 19}V${HEIGHT + 5}M${WIDTH + 1} ${side + 28}V${HEIGHT + 5}`}
          stroke="var(--color-primary)"
          strokeWidth={2}
        />
      </g>
    );
  }
  const [x, y] = at(7 + 2 * n, 1);
  return (
    <>
      {/* only the knob: the disc around it does not move */}
      <circle className="picture-pulse" cx={x} cy={y} r={9} fill="var(--color-primary)" />
      {what === 'turn' ? (
        <g
          className="picture-turn"
          style={{ transformOrigin: `${x}px ${y}px` }}
          fill="none"
          stroke="var(--color-primary)"
          strokeWidth={3.5}
          strokeLinecap="round"
          strokeLinejoin="round"
        >
          <path d={`M${x - 18} ${y - 21}A27 27 0 0 1 ${x + 18} ${y - 21}`} />
          <path d={`M${x - 17.5} ${y - 29}l-.5 8h8M${x + 17.5} ${y - 29}l.5 8h-8`} />
        </g>
      ) : (
        <g className="picture-push" fill="var(--color-primary)">
          <path d={`M${x - 10} ${y - 34}h20l-10 14z`} />
          <rect x={x - 3} y={y - 50} width={6} height={18} />
        </g>
      )}
    </>
  );
}

export function OpXyPicture({ what, n = 1 }: { what: PictureMark; n?: number }) {
  const top = what === 'turn' || what === 'push' ? -14 : -4,
    bottom = HEIGHT + (what === 'power' ? 28 : 4);
  return (
    <svg
      viewBox={`-4 ${top} ${WIDTH + 14} ${bottom - top}`}
      role="img"
      aria-label="OP-XY"
      data-picture={`${what} ${n}`}
      className="block w-full max-w-[620px]"
    >
      <rect width={WIDTH} height={HEIGHT} rx={8} fill="#141414" stroke="#5a5a5a" strokeWidth={1.5} />
      <rect x={WIDTH} y={EDGE + 4.9 * TILE} width={4} height={20} fill="#5a5a5a" />
      {BODY}
      {mark(what, n)}
    </svg>
  );
}

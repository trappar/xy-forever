// Home's section pictures in the dot field's language: a grid of grey dots that a motif lights orange (or lifts
// toward white for its still parts). Each motif is a function of a dot's place and the time, laid out once per size.

import { DotPaint } from '@/lib/dot-paint.ts';

const TAU = Math.PI * 2;

/** A dot's light: [orange 0..1, white 0..1]. */
type Light = [number, number];
type Shade = (x: number, y: number, t: number) => Light;
type Layout = (w: number, h: number, step: number) => Shade;

const clamp = (v: number) => Math.min(1, Math.max(0, v));
const ease = (v: number) => {
  const t = clamp(v);
  return t * t * (3 - 2 * t);
};

// Three firmware rows, a name and a value each, as the menu lists them; its selection box moves down a row at a time.
const firmware: Layout = (w, h, step) => {
  const rows = [0.24, 0.5, 0.76].map((v) => Math.round((h * v) / step) * step),
    left = w * 0.1,
    right = w * 0.56,
    lap = 1800;
  return (x, y, t) => {
    const at = t / lap,
      i = Math.floor(at) % 3,
      move = ease(((at % 1) - 0.7) / 0.3),
      box = rows[i]! + (rows[(i + 1) % 3]! - rows[i]!) * move,
      dy = Math.abs(y - box),
      inside = x > left - step / 2 && x < right + step / 2 && dy < step * 2.2;
    const edge = inside && (dy > step * 1.4 || Math.abs(x - left) < step / 2 || Math.abs(x - right) < step / 2);
    if (edge) return [0.85, 0];
    const row = rows.findIndex((r) => Math.abs(y - r) < step * 0.9);
    if (row < 0) return [0, 0];
    const name = x > w * 0.16 && x < w * (0.5 - row * 0.06),
      value = x > w * 0.62 && x < w * (0.86 - row * 0.08);
    if (name) return inside ? [1, 0] : [0, 0.5];
    return value ? [0, 0.22] : [0, 0];
  };
};

// A waveform cut into four packs; each pack turns on (orange) or off (grey) in turn and keeps its wave.
const packs: Layout = (w, h, step) => {
  const left = w * 0.1,
    span = w * 0.8,
    gap = step * 1.5,
    part = (span - 3 * gap) / 4;
  const states = [
    [1, 0, 1, 1],
    [1, 1, 1, 1],
    [0, 1, 1, 0],
    [1, 1, 0, 1],
  ];
  const lap = 2400;
  return (x, y, t) => {
    const from = x - left,
      k = Math.floor(from / (part + gap));
    if (from < 0 || k > 3 || from - k * (part + gap) > part) return [0, 0];
    const swell = 0.55 + 0.45 * Math.sin(t * 0.0011 + x * 0.018),
      amp = h * 0.36 * (0.25 + 0.75 * Math.abs(Math.sin(x * 0.05 + k * 1.7)) * swell);
    if (Math.abs(y - h / 2) > amp) return [0, 0];
    const turn = t / lap,
      j = Math.floor(turn),
      now = states[j % 4]![k]!,
      before = states[(j + 3) % 4]![k]!,
      on = before + (now - before) * ease((turn - j) * 5);
    return [on, 0.22 * (1 - on)];
  };
};

/** Lights one dot by column and row; where shapes overlap the brighter light wins. */
type Put = (c: number, r: number, orange: number, white: number) => void;
/** A picture drawn dot by dot: laid out once for its columns and rows, then painted at a time. wipe darkens a dot. */
type Scene = (cols: number, rows: number) => (t: number, put: Put, wipe: (c: number, r: number) => void) => void;

// The renderer lays down one point at half a step and then one per step while inside the canvas.
const countDots = (span: number, step: number) => Math.ceil(span / step - 0.5);
/** A scene as a layout: the whole grid is painted once a frame, then read dot by dot. */
const painted =
  (scene: Scene): Layout =>
  (w, h, step) => {
    const cols = countDots(w, step),
      rows = countDots(h, step),
      orange = new Float32Array(cols * rows),
      white = new Float32Array(cols * rows),
      paint = scene(cols, rows);
    const inside = (c: number, r: number) => c >= 0 && r >= 0 && c < cols && r < rows;
    const put: Put = (c, r, o, l) => {
      if (!inside(c, r)) return;
      const i = r * cols + c;
      orange[i] = Math.max(orange[i]!, o);
      white[i] = Math.max(white[i]!, l);
    };
    const wipe = (c: number, r: number) => {
      if (inside(c, r)) orange[r * cols + c] = white[r * cols + c] = 0;
    };
    let last = -1;
    return (x, y, t) => {
      if (last !== t) {
        last = t;
        orange.fill(0);
        white.fill(0);
        paint(t, put, wipe);
      }
      const i = Math.floor(y / step) * cols + Math.floor(x / step);
      return [clamp(orange[i]!), clamp(white[i]!)];
    };
  };
/** 0 before at, 1 once `over` ms have passed. */
const go = (t: number, at: number, over: number) => ease((t - at) / over);
const block = (put: Put, x: number, y: number, w: number, h: number, o: number, l: number) => {
  for (let r = 0; r < h; r++) for (let c = 0; c < w; c++) put(x + c, y + r, o, l);
};
/** A box's outline, its corners left out. */
const outline = (put: Put, x: number, y: number, w: number, h: number, o: number, l: number) => {
  block(put, x + 1, y, w - 2, 1, o, l);
  block(put, x + 1, y + h - 1, w - 2, 1, o, l);
  block(put, x, y + 1, 1, h - 2, o, l);
  block(put, x + w - 1, y + 1, 1, h - 2, o, l);
};

// Two firmwares' work in progress, a sheet each: the open one in front, the other waiting behind it. The first stops
// half way up a hill of notes, the second is opened and gains two, then the first comes back as it was and is finished.
const workspace = painted((cols, rows) => {
  const n = cols >= 32 ? 7 : cols >= 24 ? 5 : 3,
    levels = rows >= 17 ? 4 : 3,
    pitch = rows >= 23 ? 3 : 2,
    w = n * 3 + 3,
    h = levels * pitch + 3,
    dx = Math.min(6, cols - w - 2),
    dy = Math.min(6, rows - h - 2),
    fx = Math.floor((cols - w - dx) / 2),
    fy = Math.floor((rows - h - dy) / 2) + dy;
  const hill = Array.from({ length: n }, (_, i) => Math.min(i, n - 1 - i)),
    wave = Array.from({ length: n }, (_, i) => (i % 4 < 2 ? levels - 1 : levels - 3));
  const stop = (n + 1) / 2,
    finish = Array.from({ length: n - stop }, (_, i) => 7700 + i * 480),
    lap = 7700 + finish.length * 480 + 2600;
  const count = (t: number, from: number, times: number[]) => from + times.filter((at) => t >= at).length;
  return (time, put, wipe) => {
    const t = time % lap,
      open = go(t, 2500, 850) - go(t, 6100, 850),
      show = go(t, 0, 350) * (1 - go(t, lap - 450, 400)),
      away = t < 5000, // the first switch puts the first sheet away, the second brings it back
      cursor = t % 700 < 400 ? 0.75 : 0.12;
    const sheets = [
      { notes: hill, have: count(t, stop - 2, [700, 1250, ...finish]), back: open, leaving: away },
      { notes: wave, have: count(t, Math.min(2, n - 2), [4500, 5050]), back: 1 - open, leaving: !away },
    ].sort((a, b) => b.back - a.back);
    for (const { notes, have, back, leaving } of sheets) {
      // They circle past each other: one goes up then right, the other down then left.
      const soon = clamp(back * 1.6),
        late = clamp(back * 1.6 - 0.6),
        x = fx + Math.round(dx * (leaving ? late : soon)),
        y = fy - Math.round(dy * (leaving ? soon : late)),
        on = 1 - back;
      for (let r = 0; r < h; r++) for (let c = 0; c < w; c++) wipe(x + c, y + r);
      outline(put, x, y, w, h, on * 0.8 * show, 0.5 * back * show);
      for (const [i, level] of notes.entries()) {
        const nx = x + 2 + i * 3,
          ny = y + 2 + (levels - 1 - level) * pitch;
        if (i < have) block(put, nx, ny, 2, pitch - 1, on * show, 0.5 * back * show);
        else if (i === have && back < 0.5) block(put, nx, ny, 2, pitch - 1, 0, cursor * show);
      }
    }
  };
});

type Pt = [number, number];
/** v moved to the nearest dot's middle (dots sit at step / 2 + k * step). */
const snapper = (step: number) => (v: number) => Math.round((v - step / 2) / step) * step + step / 2;
const span = (v: number, a: number, b: number, pad: number) => v > Math.min(a, b) - pad && v < Math.max(a, b) + pad;
const runs = (path: Pt[]) =>
  path.slice(1).map((b, i) => {
    const a = path[i]!;
    return { a, b, len: Math.abs(b[0] - a[0]) + Math.abs(b[1] - a[1]) };
  });
/** A dot's distance along a path of level and plumb runs, or -1 off it. */
const along = (path: Pt[], step: number) => {
  const half = step / 2,
    parts = runs(path);
  return (x: number, y: number) => {
    let d = 0;
    for (const { a, b, len } of parts) {
      const on =
        a[0] === b[0]
          ? Math.abs(x - a[0]) < half && span(y, a[1], b[1], half)
          : Math.abs(y - a[1]) < half && span(x, a[0], b[0], half);
      if (on) return d + Math.abs(x - a[0]) + Math.abs(y - a[1]);
      d += len;
    }
    return -1;
  };
};

// One cable splits to the system and the user storage, side by side and both lit; each pulse reaches both together
// and lights a row of files in each.
const storages: Layout = (w, h, step) => {
  const at = snapper(step),
    cx = at(w / 2),
    top = at(h * 0.44),
    bottom = at(h * 0.88),
    boxes = [
      [at(w * 0.1), cx - step * 2],
      [cx + step * 2, at(w * 0.9)],
    ] as const,
    plug = at(h * 0.08),
    paths = boxes.map(([l, r]): Pt[] => {
      const mid = at((l + r) / 2);
      return [
        [cx, plug],
        [cx, at(h * 0.26)],
        [mid, at(h * 0.26)],
        [mid, top - step],
      ];
    }),
    on = paths.map((p) => along(p, step)),
    length = runs(paths[0]!).reduce((n, r) => n + r.len, 0),
    rows: number[] = [],
    lengths = [0.86, 0.55, 0.72, 0.4],
    half = step / 2,
    lap = 1800;
  for (let y = top + step * 2; y <= bottom - step * 2 + 0.1; y += step * 2) rows.push(y);
  return (x, y, t) => {
    const turn = t / lap,
      j = Math.floor(turn),
      phase = turn - j,
      d = length * ease(phase / 0.45),
      gone = ease((phase - 0.45) / 0.2),
      arrive = phase > 0.45 ? 1 - ease((phase - 0.45) / 0.4) : 0;
    if (Math.abs(x - cx) < step * 1.5 && Math.abs(y - plug) < half) return [0, 0.45];
    const k = Math.max(on[0]!(x, y), on[1]!(x, y));
    if (k >= 0) return [k <= d ? Math.exp(-(d - k) / (step * 2.5)) * (1 - gone) : 0, 0.3];
    const b = boxes.findIndex(([l, r]) => span(x, l, r, half));
    if (b < 0 || !span(y, top, bottom, half)) return [0, 0];
    const [l, r] = boxes[b]!;
    if (Math.abs(x - l) < half || Math.abs(x - r) < half || Math.abs(y - top) < half || Math.abs(y - bottom) < half)
      return [0.5 + 0.4 * arrive, 0];
    const i = rows.findIndex((v) => Math.abs(y - v) < half);
    if (i < 0 || x < l + step * 1.5 || x > l + step * 1.5 + (r - l - step * 3) * lengths[(i + b * 2) % 4]!)
      return [0, 0];
    const lit =
      i === j % rows.length ? (phase > 0.45 ? ease((phase - 0.45) / 0.1) * (1 - ease((phase - 0.8) / 0.2)) : 0) : 0;
    return [lit, 0.22 * (1 - lit)];
  };
};

// Three switches change, each leaving a hollow mark where it was; then each goes back on its own, out of order, so
// the picture ends exactly as it began.
const UNDO_LAP = 8200;
const changedAt = [800, 1500, 2200] as const;
const undoneAt = [5000, 3800, 6200] as const;
const undo = painted((cols, rows) => {
  const w = cols < 24 ? 8 : 11,
    h = rows < 17 ? 3 : 5,
    gap = rows < 21 ? 1 : 2,
    bar = Math.min(14, cols - w - 5),
    x0 = Math.floor((cols - w - 3 - bar) / 2),
    y0 = Math.floor((rows - 3 * h - 2 * gap) / 2),
    wasOn = [false, true, false],
    lengths = [1, 0.7, 0.85],
    right = w - 4;
  return (time, put) => {
    const t = time % UNDO_LAP;
    for (let i = 0; i < 3; i++) {
      const y = y0 + i * (h + gap),
        o = go(t, changedAt[i]!, 420) - go(t, undoneAt[i]!, 600),
        was = wasOn[i] ? right : 1,
        thumb = was + o * (wasOn[i] ? 1 - right : right - 1);
      outline(put, x0, y, w, h, 0.62 * o, 0.42 * (1 - o));
      for (let r = 1; r < h - 1; r++)
        for (let c = 1; c < w - 1; c++) {
          const near = clamp(2 - Math.abs(c - thumb - 1)),
            mark = c >= was && c < was + 3 && !(r === (h - 1) / 2 && c === was + 1);
          if (near) put(x0 + c, y + r, near * o, near * (1 - o));
          else if (mark) put(x0 + c, y + r, 0, 0.36 * o);
        }
      const length = Math.round(bar * lengths[i]!);
      block(put, x0 + w + 3, y + 1, length, 1, 0.9 * o, 0.5 * (1 - o));
      if (h > 3) block(put, x0 + w + 3, y + 3, Math.round(length * 0.6), 1, 0, 0.2);
    }
  };
});

// An OP-XY that never changes: XY Forever's figure-eight runs out on its screen, and the original system comes up.
const stock = painted((cols, rows) => {
  const keys = Math.min(9, Math.floor((cols - 5) / 3)),
    keyRows = rows < 17 ? 1 : 2,
    sw = keys >= 9 ? 15 : 13,
    sh = rows >= 23 ? 9 : 7,
    w = 3 * keys + 3,
    h = sh + 3 + 3 * keyRows,
    x0 = Math.floor((cols - w) / 2),
    y0 = Math.floor((rows - h) / 2),
    sx = x0 + 1,
    sy = y0 + 1,
    kx = sx + sw + 1,
    knobs = Math.max(0, Math.floor((x0 + w - kx) / 3)),
    pad = Math.floor((x0 + w - 1 - kx - (3 * knobs - 1)) / 2);
  const cx = (sw - 1) / 2,
    cy = (sh - 1) / 2,
    points = 160;
  // Only the head and tail move. Cache the dots each point reaches and let put keep the brightest.
  const trace: { x: number; y: number; at: number; strength: number }[] = [];
  for (let i = 0; i < points; i++) {
    const at = i / points,
      a = at * TAU + Math.PI / 2,
      px = cx + (cx - 1) * Math.cos(a),
      py = cy + (cy - 0.7) * Math.sin(2 * a);
    for (let r = 0; r < sh; r++)
      for (let c = 0; c < sw; c++) {
        const d = (c - px) ** 2 + (r - py) ** 2;
        if (d <= 1.2) trace.push({ x: sx + c, y: sy + r, at, strength: Math.exp(-d / 0.38) });
      }
  }
  const lap = 11000,
    turn = 2300,
    tailLength = 0.9,
    bars = [2, 4, 3, 5, 2, 4, 3];
  return (time, put) => {
    const t = time % lap;
    outline(put, x0, y0, w, h, 0, 0.7);
    block(put, sx, sy, sw, sh, 0, 0.2 * (go(t, 0, 300) - go(t, 6700, 350) + go(t, 7100, 500) - go(t, lap - 500, 400)));
    for (let k = 0; k < knobs; k++) block(put, kx + pad + 3 * k, sy + (sh - 3) / 2, 2, 2, 0, 0.9);
    for (let r = 0; r < keyRows; r++)
      for (let k = 0; k < keys; k++)
        block(put, x0 + 2 + 3 * k, y0 + sh + 2 + 3 * r, 2, 2, 0, r === keyRows - 1 ? 0.9 : 0.5);
    // Turns drawn so far. The head stops, and the tail runs in after it.
    const head = Math.min(t - 250, 5000) / turn,
      tail = Math.max(0, (t - 250) / turn - tailLength);
    if (head > tail) {
      const lapStart = Math.floor(head);
      for (const { x, y, at, strength } of trace) {
        let u = lapStart + at;
        if (u > head) u--;
        if (u < tail) continue;
        const lit = strength * Math.min(1, 0.3 + (1.6 * (u - tail)) / tailLength);
        if (lit > 0.12) put(x, y, lit, 0);
      }
    }
    const up = go(t, 7400, 600) - go(t, lap - 500, 400);
    if (up > 0)
      for (const [i, level] of bars.entries()) {
        const x = 1 + i * 2;
        if (x > sw - 2) break;
        const tall = Math.round((level * (sh === 9 ? 1.35 : 1) + 0.9 * Math.sin(t * 0.004 + i * 1.9)) * up);
        const lit = Math.min(sh - 2, Math.max(1, tall));
        block(put, sx + x, sy + sh - 1 - lit, 1, lit, 0, 0.95 * up);
      }
  };
});

export const motifs = { firmware, packs, workspace, storages, undo, stock };
export type MotifName = keyof typeof motifs;

/** The time of each picture's one still frame, for reduced motion. */
export const stillAt: Record<MotifName, number> = {
  firmware: 4800,
  packs: 4800,
  workspace: 2300, // one sheet half finished, the other behind it
  storages: 4800,
  undo: 4700, // one change undone, two pending
  stock: 3400, // the figure-eight on the screen
};

interface Dot {
  x: number;
  y: number;
  ph: number;
}

export class Motif {
  private w = 0;
  private h = 0;
  private dots: Dot[] = [];
  private shade: Shade = () => [0, 0];
  private readonly paint: DotPaint;

  constructor(
    private readonly ctx: CanvasRenderingContext2D,
    private readonly layout: Layout,
  ) {
    this.paint = new DotPaint(ctx);
  }

  resize(dpr: number): boolean {
    const el = this.ctx.canvas,
      w = el.clientWidth,
      h = el.clientHeight;
    if (!w || !h) return false;
    const width = Math.round(w * dpr),
      height = Math.round(h * dpr);
    if (el.width !== width) el.width = width;
    if (el.height !== height) el.height = height;
    this.ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    if (w === this.w && h === this.h) {
      this.paint.clear(w, h);
      return true;
    }
    this.w = w;
    this.h = h;
    const s = 12; // All six pictures use the same pitch, even on narrow screens.
    this.dots = [];
    for (let y = s / 2; y < h; y += s)
      for (let x = s / 2; x < w; x += s) this.dots.push({ x, y, ph: Math.random() * TAU });
    this.shade = this.layout(w, h, s);
    this.paint.layout(this.dots.length, s);
    this.paint.clear(w, h);
    return true;
  }

  draw(T: number, moving: boolean): void {
    for (const [i, d] of this.dots.entries()) {
      const [o, white] = this.shade(d.x, d.y, T);
      const g = 36 + (moving ? 8 * Math.sin(T * 0.0007 + d.ph) : 0),
        base = g + (225 - g) * white;
      const r = base + (255 - base) * o,
        gr = base + (165 - base) * o,
        b = base * (1 - o);
      this.paint.dot(i, d.x, d.y, r, gr, b, 1.5 + 1.4 * o + 0.3 * white);
    }
  }
}

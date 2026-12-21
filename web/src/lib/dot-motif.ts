// Home's section pictures in the dot field's language: a grid of grey dots that a motif lights orange (or lifts
// toward white for its still parts). Each motif is a function of a dot's place and the time, laid out once per size.
import { trail } from '@/lib/dot-field.ts';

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

const lemniscate = (u: number): [number, number] => [Math.cos(u * TAU), 0.9 * Math.sin(u * TAU) * Math.cos(u * TAU)];
const ring = (u: number): [number, number] => [0.62 * Math.cos(u * TAU), 0.62 * Math.sin(u * TAU)];
const square = (u: number): [number, number] => {
  const c = Math.cos(u * TAU),
    s = Math.sin(u * TAU);
  return [0.6 * Math.sign(c) * Math.abs(c) ** 0.35, 0.6 * Math.sign(s) * Math.abs(s) ** 0.35];
};

// Firmware comes and goes (a figure-eight, a ring, a square, morphing) over a floor that never changes: the bootloader.
// A head traces each shape with the dot field's trail, so no shape ever shows whole.
const safe: Layout = (w, h, step) => {
  const shapes = [lemniscate, ring, square].map((f) => Array.from({ length: 96 }, (_, i) => f(i / 96))),
    r = Math.min(w * 0.3, h * 0.42),
    cx = w / 2,
    cy = h * 0.4,
    floor = h - step * 2.6,
    th2 = (step * 0.75) ** 2,
    lap = 3200;
  return (x, y, t) => {
    if (y > floor) return x > w * 0.1 && x < w * 0.9 ? [0, 0.5] : [0, 0];
    const turn = t / lap,
      j = Math.floor(turn),
      a = shapes[j % 3]!,
      b = shapes[(j + 1) % 3]!,
      m = ease((turn - j - 0.55) / 0.45);
    const head = turn % 1;
    let lit = 0;
    for (let i = 0; i < 96; i++) {
      const dx = x - cx - r * (a[i]![0] + (b[i]![0] - a[i]![0]) * m),
        dy = y - cy - r * (a[i]![1] + (b[i]![1] - a[i]![1]) * m);
      lit = Math.max(
        lit,
        Math.exp(-(dx * dx + dy * dy) / th2) * Math.min(1, 1.6 * trail((((head - i / 96) % 1) + 1) % 1)),
      );
    }
    return [lit, 0];
  };
};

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
/** The point d along a path, and the path's length. */
const walk = (path: Pt[]) => {
  const parts = runs(path),
    length = parts.reduce((n, r) => n + r.len, 0);
  const at = (d: number): Pt => {
    for (const { a, b, len } of parts) {
      if (d <= len) {
        const f = len ? d / len : 0;
        return [a[0] + (b[0] - a[0]) * f, a[1] + (b[1] - a[1]) * f];
      }
      d -= len;
    }
    return path.at(-1)!;
  };
  return { at, length };
};
const near = (x: number, y: number, [px, py]: Pt, r: number) => Math.max(Math.abs(x - px), Math.abs(y - py)) < r;

// A pack drops in and routes around the bootloader (a still block that never lights) to land beside it, left and right
// in turn; the one before stays until the next one lands.
const guard: Layout = (w, h, step) => {
  const at = snapper(step),
    cx = at(w / 2),
    n = Math.max(2, Math.round((w * 0.16) / step)),
    block = { top: at(h * 0.5), bottom: at(h * 0.86) },
    routes = [-1, 1].map((s): Pt[] => {
      const x = cx + s * (n + 3) * step;
      return [
        [cx, at(h * 0.1)],
        [cx, at(h * 0.32)],
        [x, at(h * 0.32)],
        [x, at(h * 0.74)],
      ];
    }),
    on = routes.map((r) => along(r, step)),
    paths = routes.map(walk),
    lap = 2600;
  return (x, y, t) => {
    const turn = t / lap,
      j = Math.floor(turn),
      side = j % 2,
      phase = turn - j,
      { at: point, length } = paths[side]!,
      d = length * ease(phase / 0.7),
      landed = ease((phase - 0.7) / 0.3);
    if (near(x, y, point(d), step * 1.1)) return [1, 0];
    if (near(x, y, routes[1 - side]!.at(-1)!, step * 1.1)) return [0.8 * (1 - landed), 0.25];
    if (Math.abs(x - cx) < n * step + step / 2 && span(y, block.top, block.bottom, step / 2)) return [0, 0.5];
    const k = on[side]!(x, y);
    if (k >= 0 && k <= d) return [Math.exp(-(d - k) / (step * 3)) * (1 - landed), 0.3];
    return on[0]!(x, y) >= 0 || on[1]!(x, y) >= 0 ? [0, 0.3] : [0, 0];
  };
};

// A page of settings on the left drives the OP-XY on the right: a switch flips on the page, a pulse runs across the
// link, and the device's matching row follows.
const browser: Layout = (w, h, step) => {
  const at = snapper(step),
    page = { l: at(w * 0.08), r: at(w * 0.52), top: at(h * 0.16), bottom: at(h * 0.84) },
    rows = [0.44, 0.6, 0.76].map((v) => at(h * v)),
    device = { l: at(w * 0.68), r: at(w * 0.92), top: at(h * 0.3), bottom: at(h * 0.7) },
    screen = [0.38, 0.5, 0.62].map((v) => at(h * v)),
    link = at(h * 0.5),
    half = step / 2,
    states = [
      [1, 0, 1],
      [0, 0, 1],
      [0, 1, 1],
      [0, 1, 0],
      [1, 1, 0],
      [1, 0, 0],
    ],
    lap = 2400;
  const edge = (x: number, y: number, b: typeof page) =>
    ((Math.abs(x - b.l) < half || Math.abs(x - b.r) < half) && span(y, b.top, b.bottom, half)) ||
    ((Math.abs(y - b.top) < half || Math.abs(y - b.bottom) < half) && span(x, b.l, b.r, half));
  return (x, y, t) => {
    const turn = t / lap,
      j = Math.floor(turn),
      phase = turn - j,
      now = states[j % 6]!,
      before = states[(j + 5) % 6]!,
      k = now.findIndex((v, i) => v !== before[i]),
      flip = (i: number, from: number) =>
        i === k ? before[i]! + (now[i]! - before[i]!) * ease((phase - from) / 0.12) : now[i]!;
    if (edge(x, y, page) || edge(x, y, device)) return [0, 0.5];
    if (x > page.l && x < page.r && y > page.top && y < page.bottom) {
      if (Math.abs(y - (page.top + step * 2)) < half) return [0, 0.35];
      if (Math.abs(y - (page.top + step)) < half) return x < page.l + step * 3.5 ? [0, 0.6] : [0, 0];
      const i = rows.findIndex((r) => Math.abs(y - r) < half);
      if (i < 0) return [0, 0];
      if (x > page.r - step * 4.5 && x < page.r - step * 1.5) {
        const v = flip(i, 0);
        return [v, 0.3 * (1 - v)];
      }
      return x > page.l + step * 1.5 && x < page.l + (page.r - page.l) * 0.6 - i * step
        ? [0, i === k ? 0.5 : 0.25]
        : [0, 0];
    }
    if (Math.abs(y - link) < half && x > page.r && x < device.l) {
      const p = page.r + (device.l - page.r) * ease((phase - 0.12) / 0.4),
        pulse = phase > 0.12 && phase < 0.6 ? Math.exp(-(((x - p) / (step * 1.5)) ** 2)) : 0;
      return [pulse, 0.25];
    }
    const i = screen.findIndex((r) => Math.abs(y - r) < half);
    if (i >= 0 && x > device.l + step * 1.5 && x < device.r - step * 1.5) {
      const v = flip(i, 0.5);
      return [v, 0.2 * (1 - v)];
    }
    return [0, 0];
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
    { length } = walk(paths[0]!),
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

export const motifs = { firmware, packs, safe, guard, browser, storages };
export type MotifName = keyof typeof motifs;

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

  constructor(
    private readonly ctx: CanvasRenderingContext2D,
    private readonly layout: Layout,
    private readonly step = 12,
  ) {}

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
    if (w === this.w && h === this.h) return true;
    this.w = w;
    this.h = h;
    const s = this.step;
    this.dots = [];
    for (let y = s / 2; y < h; y += s)
      for (let x = s / 2; x < w; x += s) this.dots.push({ x, y, ph: Math.random() * TAU });
    this.shade = this.layout(w, h, s);
    return true;
  }

  draw(T: number, moving: boolean): void {
    const ctx = this.ctx;
    ctx.fillStyle = '#000000';
    ctx.fillRect(0, 0, this.w, this.h);
    for (const d of this.dots) {
      const [o, white] = this.shade(d.x, d.y, T);
      const g = 36 + (moving ? 8 * Math.sin(T * 0.0007 + d.ph) : 0),
        base = g + (225 - g) * white;
      const r = base + (255 - base) * o,
        gr = base + (165 - base) * o,
        b = base * (1 - o);
      ctx.fillStyle = `rgb(${r | 0},${gr | 0},${b | 0})`;
      ctx.beginPath();
      ctx.arc(d.x, d.y, 1.5 + 1.4 * o + 0.3 * white, 0, TAU);
      ctx.fill();
    }
  }
}

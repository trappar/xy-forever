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

// A padlock: a still body with its keyhole, and a shackle (lit) that drops closed, rests, and lifts open again.
const lock: Layout = (w, h, step) => {
  const at = snapper(step),
    cx = at(w / 2),
    r = Math.max(2, Math.round((h * 0.14) / step)) * step,
    half = r + step * 2,
    lift = r + step,
    rows = Math.ceil((h - step / 2) / step),
    // The body takes a row more when that leaves the same number of rows above the lifted shackle's crown as below
    // the body's base, so the whole lock sits centred among the grid's rows.
    bodyRows = Math.round((h * 0.34) / step),
    tall = bodyRows + (2 * r) / step + 3,
    body = (bodyRows + ((rows - tall) % 2)) * step,
    crown = step / 2 + Math.floor((rows - tall) / 2) * step,
    top = crown + 2 * r + step * 2,
    bottom = top + body,
    arch = top - step,
    hole = at(top + (bottom - top) * 0.38),
    th2 = (step * 0.7) ** 2,
    lap = 3600;
  /** Distance from (x, y) to the plumb run at px from y a down to y b. */
  const leg = (x: number, y: number, px: number, a: number, b: number) =>
    Math.hypot(x - px, y < a ? a - y : y > b ? y - b : 0);
  return (x, y, t) => {
    if (Math.abs(x - cx) < half + step / 2 && span(y, top, bottom, step / 2)) {
      const keyhole =
        Math.hypot(x - cx, y - hole) < step * 1.1 ||
        (Math.abs(x - cx) < step / 2 && span(y, hole, hole + step * 2.5, 0));
      return keyhole ? [0, 0] : [0, 0.7];
    }
    const phase = (t / lap) % 1,
      open = phase < 0.6 ? 1 - ease((phase - 0.45) / 0.12) : ease((phase - 0.85) / 0.12),
      cy = arch - lift * open,
      d =
        y < cy
          ? Math.abs(Math.hypot(x - cx, y - cy) - r)
          : Math.min(leg(x, y, cx - r, cy, top + step * 4), leg(x, y, cx + r, cy, cy + top - arch + step / 2));
    return [Math.exp(-(d * d) / th2), 0];
  };
};

// One setting, changed in either place: a browser window (title bar with its three dots) where the pointer clicks
// the switch on, then an OP-XY (screen, four knobs, two key rows) where a knob turns the same switch off. Each
// drawing dissolves into the other, sweeping from the top left.
const browser: Layout = (w, h, step) => {
  const at = snapper(step),
    half = step / 2,
    page = { l: at(w * 0.06), r: at(w * 0.94), top: at(h * 0.06), bottom: at(h * 0.94) },
    bar = page.top + step * 2,
    sy = at((bar + page.bottom) / 2),
    sx = at(w * 0.55),
    len = step * 2,
    rad = step * 2,
    home: Pt = [at(w * 0.82), sy + rad],
    press: Pt = [sx, sy + rad],
    scene = 3200,
    blend = 1000,
    lap = 2 * (scene + blend);
  const arrow = ['X', 'XX', 'XXX', 'XXXX', 'XXXXX', 'XXX', '  XX', '   X'];
  /** 1 on the pointer whose tip is at p, 0.5 on its dark rim, 0 elsewhere. */
  const pointer = (x: number, y: number, [px, py]: Pt) => {
    const u = Math.round((x - px) / step),
      v = Math.round((y - py) / step),
      on = (a: number, b: number) => arrow[b]?.[a] === 'X';
    if (on(u, v)) return 1;
    for (const [a, b] of [
      [-1, 0],
      [1, 0],
      [0, -1],
      [0, 1],
    ] as const)
      if (on(u + a, v + b)) return 0.5;
    return 0;
  };
  /** The browser at phase 0..1: the switch goes from off to on. */
  const web = (x: number, y: number, phase: number): Light => {
    const on = ease((phase - 0.3) / 0.1),
      go = ease((phase - 0.06) / 0.22) * (1 - ease((phase - 0.5) / 0.25)),
      tip: Pt = [at(home[0] + (press[0] - home[0]) * go), at(home[1] + (press[1] - home[1]) * go)],
      p = pointer(x, y, tip);
    if (p === 1) return [0, 1];
    if (p) return [0, 0];
    if (
      ((Math.abs(x - page.l) < half || Math.abs(x - page.r) < half) && span(y, page.top, page.bottom, half)) ||
      ((Math.abs(y - page.top) < half || Math.abs(y - page.bottom) < half) && span(x, page.l, page.r, half))
    )
      return [0, 0.5];
    if (Math.abs(y - (page.top + step)) < half)
      return [0, [1, 2, 3].some((k) => Math.abs(x - page.l - k * step) < half) ? 0.7 : 0];
    if (Math.abs(y - bar) < half && span(x, page.l, page.r, half)) return [0, 0.5];
    if (Math.max(Math.abs(x - (sx - len + 2 * len * on)), Math.abs(y - sy)) < step * 1.5) return [0, 1];
    const track = Math.hypot(Math.max(0, Math.abs(x - sx) - len), y - sy);
    if (track < rad - half) return [0.9 * on, 0];
    if (track < rad + half) return [0.9 * on, 0.6 * (1 - on)];
    if (Math.abs(y - sy) < half && x > page.l + step * 1.5 && x < sx - len - rad - step * 1.5) return [0, 0.35];
    return [0, 0];
  };
  // The OP-XY, laid out in whole dots (c, r) from its body's top left corner; it shares the window's sides.
  const cols = Math.round((page.r - page.l) / step),
    rows = 12,
    top = at(h / 2 - (rows * step) / 2),
    knobs = Math.min(4, Math.floor((cols - 12) / 4)),
    first = 13 + Math.floor((cols - 13 - (4 * knobs - 1)) / 2),
    turned = 0,
    onAngle = -Math.PI / 4,
    offAngle = (-3 * Math.PI) / 4,
    idle = [onAngle, -Math.PI / 2, (-5 * Math.PI) / 6, -Math.PI / 6];
  /** The OP-XY at phase 0..1: a knob turns back and the switch goes from on to off. */
  const device = (x: number, y: number, phase: number): Light => {
    const c = Math.round((x - page.l) / step),
      r = Math.round((y - top) / step);
    if (c < 0 || c > cols || r < 0 || r > rows) return [0, 0];
    const corner = (c === 0 || c === cols) && (r === 0 || r === rows);
    if (c === 0 || c === cols || r === 0 || r === rows) return corner ? [0, 0] : [0, 0.5];
    const turn = ease((phase - 0.25) / 0.15),
      on = 1 - ease((phase - 0.3) / 0.1),
      lit = ease((phase - 0.1) / 0.12) * (1 - ease((phase - 0.55) / 0.15));
    // The screen, with the switch on it: a rounded track and a round thumb.
    if (c >= 2 && c <= 10 && r >= 2 && r <= 6) {
      const dr = r - 4,
        thumb = 4 + 4 * on;
      if (Math.abs(dr) <= 1 && Math.abs(c - thumb) + Math.abs(dr) <= 1) return [0, 1];
      if (Math.abs(dr) <= 1 && c >= 3 && c <= 9 && !(Math.abs(dr) === 1 && (c === 3 || c === 9))) return [0.9 * on, 0];
      return [0, 0.3];
    }
    // The knobs: a ring of eight dots, each with a bright mark at its angle.
    const k = Math.floor((c - first + 0.5) / 4);
    if (k >= 0 && k < knobs && Math.max(Math.abs(r - 4), Math.abs(c - (first + 1 + 4 * k))) === 1) {
      const angle = k === turned ? onAngle + (offAngle - onAngle) * turn : idle[k]!,
        dx = x - (page.l + (first + 1 + 4 * k) * step) - step * 1.2 * Math.cos(angle),
        dy = y - (top + 4 * step) - step * 1.2 * Math.sin(angle),
        mark = Math.exp(-(dx * dx + dy * dy) / (step * 0.6) ** 2);
      if (k === turned) return [mark * lit, 0.45 + 0.55 * mark * (1 - lit)];
      return [0, 0.45 + 0.55 * mark];
    }
    // Two rows of keys, two dots wide each.
    return (r === 8 || r === 10) && c >= 2 && c <= cols - 2 && (c - 2) % 3 < 2 ? [0, 0.45] : [0, 0];
  };
  return (x, y, t) => {
    const p = t % lap,
      sweep = (x + y) / (w + h),
      mix = (a: Light, b: Light, m: number): Light => [a[0] + (b[0] - a[0]) * m, a[1] + (b[1] - a[1]) * m];
    if (p < scene) return web(x, y, p / scene);
    if (p < scene + blend) return mix(web(x, y, 1), device(x, y, 0), ease(((p - scene) / blend - 0.4 * sweep) / 0.6));
    if (p < 2 * scene + blend) return device(x, y, (p - scene - blend) / scene);
    return mix(device(x, y, 1), web(x, y, 0), ease(((p - 2 * scene - blend) / blend - 0.4 * sweep) / 0.6));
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

export const motifs = { firmware, packs, safe, lock, browser, storages };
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

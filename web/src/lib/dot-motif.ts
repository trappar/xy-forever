// Home's section pictures in the dot field's language (#457): a grid of grey dots that a motif lights orange (or lifts
// toward white for its still parts). Each motif is a function of a dot's place and the time, laid out once per size.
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
    let best = Infinity;
    for (let i = 0; i < 96; i++) {
      const dx = x - cx - r * (a[i]![0] + (b[i]![0] - a[i]![0]) * m),
        dy = y - cy - r * (a[i]![1] + (b[i]![1] - a[i]![1]) * m);
      best = Math.min(best, dx * dx + dy * dy);
    }
    return [Math.exp(-best / th2), 0];
  };
};

// A terminal printing: a scanline moves down, lines of output appear behind it and fade; the cursor blinks at its end.
const scan: Layout = (w, h, step) => {
  const random = (n: number) => {
    const s = Math.sin(n * 127.1) * 43758.5453;
    return s - Math.floor(s);
  };
  const margin = Math.max(step * 2, w * 0.06),
    lap = 6000,
    travel = h + step * 4;
  return (x, y, t) => {
    const line = Math.round((y - step / 2) / step),
      end = margin + (0.12 + 0.55 * random(line + 1)) * (w - 2 * margin),
      text = line % 2 === 1 && x >= margin && x <= end && random(line * 7 + Math.floor(x / (step * 5))) > 0.18,
      head = ((t / lap) % 1) * travel - step * 2,
      age = (head - y) / travel;
    const near = Math.exp(-(((y - head) / (step * 0.8)) ** 2));
    const cursor =
      line % 2 === 1 && Math.abs(y - head) < step * 1.2 && x > end + step && x < end + step * 2.6 && t % 1060 < 530;
    if (cursor) return [1, 0];
    if (text && age >= 0) return [near * 0.6, 0.7 * (1 - age) ** 1.5];
    return [near * 0.25, 0];
  };
};

export const motifs = { firmware, packs, safe, scan };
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

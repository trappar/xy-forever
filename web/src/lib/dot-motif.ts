// Home's section pictures in the dot field's language: a grid of grey dots that a motif lights orange (or lifts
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

// A 3x5 alphabet. One row per project, both kept in view while their edits persist.
const letters: Record<string, string[]> = {
  '1': ['010', '110', '010', '010', '111'],
  '.': ['0', '0', '0', '0', '1'],
  '2': ['111', '001', '111', '100', '111'],
  '6': ['111', '100', '111', '101', '111'],
  O: ['111', '101', '101', '101', '111'],
  P: ['111', '101', '111', '100', '100'],
  E: ['111', '100', '110', '100', '111'],
  N: ['1001', '1101', '1011', '1001', '1001'],
  '-': ['00', '00', '11', '00', '00'],
  X: ['101', '101', '010', '101', '101'],
  Y: ['101', '101', '010', '010', '010'],
};
const label = (text: string) => Array.from({ length: 5 }, (_, y) => [...text].map((k) => letters[k]![y]).join('0'));
// The renderer lays down one point at half a step and then one per step while inside the canvas.
const countDots = (span: number, step: number) => Math.ceil(span / step - 0.5);
const workspace: Layout = (w, h, step) => {
  const cols = countDots(w, step),
    rows = countDots(h, step);
  const side = rows < 21 || cols < 29;
  const compact = cols < 22;
  // Put the label to the left when there is no room for two full titles above the notes.
  const titles = (side ? [compact ? 'XY' : '1.2.6', 'OXY'] : ['1.2.6', 'OPEN-XY']).map(label);
  if (side && !compact) titles[0] = titles[0]!.map((row) => '1' + row.slice(3)); // a narrow numeral one
  const pitch = !side && rows >= 28 ? 2 : 1;
  const gap = Math.min(pitch === 2 ? 15 : 12, Math.floor(rows / 2));
  const y0 = Math.floor((rows - gap - (side ? 5 : 7 + pitch * 2)) / 2);
  const small = side && cols < 28;
  // Each note has a pitch and an edit number. Zero means it was in the project to begin with.
  const notes = small
    ? [
        [2, 1, 0, 2],
        [0, 2, 1, 0],
      ]
    : [
        [2, 1, 0, 2, 1, 0],
        [0, 2, 1, 1, 0, 2],
      ];
  const edits = small
    ? [
        [0, 0, 0, 1],
        [0, 1, 0, 0],
      ]
    : [
        [0, 0, 0, 0, 1, 2],
        [0, 0, 1, 2, 0, 0],
      ];
  const scale = side ? 2 : 4;
  const span = small ? 5 : scale * 6 - 1;
  const blockWidth = Math.max(...titles.map((rows) => rows[0]!.length));
  const margin = Math.floor((cols - span - (side ? blockWidth + (cols === 19 ? 1 : 2) : 0)) / 2);
  const left = cols - margin - span;
  const headingLeft = titles.map(
    (title) => Math.floor(((side ? blockWidth : cols) - title[0]!.length) / 2) + (side ? Math.max(1, margin) : 0),
  );
  return (x, y, t) => {
    const c = Math.floor(x / step),
      r = Math.floor(y / step);
    const track = r < y0 + gap ? 0 : 1;
    const dy = r - y0 - track * gap;
    const phase = t % 9600;
    const second = ease((phase - 2950) / 420) - ease((phase - 6250) / 420);
    const active = track ? second : 1 - second;
    if (titles[track]![dy]?.[c - headingLeft[track]!] === '1') return [active, 0.92 * (1 - active)];
    const u = c - left,
      v = dy - (side ? 1 : 6);
    if (u < 0 || u >= span || (small ? u === 2 : u % scale === scale - 1)) return [0, 0];
    const index = small ? u - (u > 2 ? 1 : 0) : Math.floor(u / scale);
    if (v !== notes[track]![index]! * pitch) return [0, 0];
    const edit = edits[track]![index]!;
    const born = 1050 + 3350 * track + 820 * (edit - 1);
    const show = edit ? ease((phase - born) / 200) - ease((phase - 8590) / 820) : 1;
    const flash = edit ? ease((phase - born) / 180) - ease((phase - born - 270) / 410) : 0;
    return [active * show * (1 - flash), show * (0.9 * (1 - active) + flash * active)];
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

// Two controls change in turn. A single ramp restores both positions and their colours together.
const sliderEdit = (t: number, track: number) => {
  const phase = t % 8000;
  return track < 2 ? ease((phase - (track ? 2100 : 900)) / 700) - ease((phase - 5200) / 800) : 0;
};

const undo: Layout = (w, h, step) => {
  const cols = Math.round(w / step),
    rows = Math.round(h / step);
  const mid = Math.floor((rows - 1) / 2);
  const gap = Math.max(4, Math.round(rows * 0.23));
  const end = Math.round(cols * 0.52),
    start = 2;
  const cx = Math.round(cols * 0.78) - 1;
  const radius = Math.max(2, Math.min(Math.floor((cols - end - 4) / 2), mid - 3, 5));
  const initial = [0.27, 0.81, 0.48];
  const changed = [0.8, 0.24, 0.48];
  return (x, y, t) => {
    const c = Math.floor(x / step),
      r = Math.floor(y / step) - mid;
    const phase = t % 8000;
    if (c <= end + 1) {
      const track = 1 + Math.round(r / gap);
      const dy = Math.abs(r - (track - 1) * gap);
      if (track < 0 || track > 2 || dy > 1) return [0, 0];
      const edited = sliderEdit(t, track);
      const from = Math.round((end - start) * initial[track]!);
      const to = Math.round((end - start) * changed[track]!);
      const thumb = start + from + edited * (to - from);
      const strength = clamp(2.2 - Math.abs(c - thumb));
      if (strength) return [strength * edited, strength * (1 - edited)];
      if (dy || c < start || c > end) return [0, 0];
      return [c < thumb ? 0.68 * edited : 0, c < thumb ? 0.68 : 0.39];
    }
    // Start near the lower left. Carry the light around the curve, then left across the top.
    const dx = c - cx;
    const sweep = ease((phase - 3500) / 1200);
    const fade = 1 - ease((phase - 6750) / 650);
    const angle = (((Math.PI * 0.8 - Math.atan2(r, dx)) % TAU) + TAU) % TAU;
    const arc = Math.PI * 1.3;
    const stroke = clamp(1.62 - Math.abs(Math.hypot(dx, r) - radius));
    const curve = angle <= arc + 0.08 ? stroke : 0;
    const tip = -Math.max(2, Math.round(radius * 0.6));
    const stem = dx >= tip && dx <= 0 && r === -radius;
    const arm = dx - tip;
    const point = arm >= 0 && arm <= -tip && Math.abs(r + radius) === arm;
    const head = point || stem ? 1 : 0;
    const mask = Math.max(curve, head);
    const lit = Math.max(curve * clamp((sweep * arc - angle) * radius), head * ease((phase - 4460) / 300)) * fade;
    return [lit, 0.97 * mask * (1 - lit)];
  };
};

// A single line draws the infinity sign. Its top and bottom edges then stretch out
// to make the keyboard case. The remaining points form the controls and keys.
const stock: Layout = (w, h, step) => {
  const cols = countDots(w, step),
    rows = countDots(h, step);
  const rx = Math.min(12, Math.floor((cols - 3) / 2)),
    ry = Math.min(5, Math.floor((rows - 4) / 2));
  const cx = Math.floor((cols - 1) / 2),
    cy = Math.floor((rows - 1) / 2);
  const marks: { x: number; y: number; key: number; amber: number }[] = [];
  const put = (x: number, y: number, key = -1, amber = 0) => marks.push({ x, y, key, amber });
  for (let x = -rx + 1; x < rx; x++) {
    put(x, -ry);
    put(x, ry);
  }
  for (let y = -ry + 1; y < ry; y++) {
    put(-rx, y);
    put(rx, y);
  }
  for (let i = 0; i < 4; i++) put(rx - 8 + 2 * i, -ry + 2, -1, 1);
  for (let x = -rx + 2; x <= -rx + 5; x++) put(x, -ry + 2);
  const count = rx - 1;
  for (let key = 0; key < count; key++) {
    const x = -rx + 2 + key * 2;
    const tall = [0, 3, 7, 10].includes(key);
    for (let y = tall ? -ry + 4 : -ry + 5; y < ry - 1; y++) put(x, y, key);
  }
  // Divide the eight into four arcs. Every point lands on a specific key or edge.
  // A rank along each arc controls when it comes on as the loop is drawn.
  const dots = marks.map((p) => {
    const sx = p.x === 0 ? (p.y < 0 ? -1 : 1) : Math.sign(p.x);
    const sy = p.y === 0 ? sx : Math.sign(p.y);
    const quadrant = (sx < 0 ? 2 : 0) + (sy > 0 ? 1 : 0);
    const rank = Math.abs(p.x) + (p.y === 0 ? 1 : 0) * 0.8 - Math.abs(p.y) * 0.08;
    return { ...p, quadrant, rank, fx: 0, fy: 0, birth: 0 };
  });
  for (let i = 0; i < 4; i++) {
    const arc = dots.filter((p) => p.quadrant === i).sort((a, b) => a.rank - b.rank);
    for (const [j, p] of arc.entries()) {
      const f = (j + 0.5) / arc.length;
      const a = (f * Math.PI) / 2;
      p.fx = (i < 2 ? 1 : -1) * rx * Math.sin(a);
      p.fy = (i % 2 ? 1 : -1) * ry * Math.sin(2 * a);
      p.birth = (i + (i % 2 ? 1 - f : f)) / 4;
    }
  }
  const phrase = [1, 3, 5, Math.min(count - 1, 7), 5, 3];
  const orange = new Float32Array(cols * rows),
    white = new Float32Array(cols * rows);
  let last = -1;
  const frame = (t: number) => {
    orange.fill(0);
    white.fill(0);
    const phase = t % 9600;
    const drawn = (phase + 45) / 1940;
    const morph = ease((phase - 3000) / 1250);
    const shade = ease((phase - 3440) / 880);
    const fade = 1 - ease((phase - 8500) / 1100);
    const beat = (phase - 4650) / 580;
    const key = phrase[Math.floor(beat)];
    const light = ease((beat % 1) * 6) - ease(((beat % 1) - 0.68) * 3.5);
    for (const p of dots) {
      const strength = ease((drawn - p.birth) / 0.038) * fade;
      const x = cx + p.fx + morph * (p.x - p.fx);
      const y = cy + p.fy + morph * (p.y - p.fy);
      const lit = key === p.key ? light : 0;
      const amber = 1 - shade * (1 - p.amber) * (1 - lit);
      // Distribute a moving point between neighbouring dots. Draw the whole grid once per frame.
      for (let v = Math.floor(y); v <= Math.ceil(y); v++)
        for (let u = Math.floor(x); u <= Math.ceil(x); u++) {
          const index = v * cols + u;
          const weight = strength * (1 - Math.abs(x - u)) * (1 - Math.abs(y - v));
          orange[index]! += weight * amber;
          white[index]! += weight * (1 - amber) * 0.9;
        }
    }
  };
  return (x, y, t) => {
    if (last !== t) {
      last = t;
      frame(t);
    }
    const index = Math.floor(y / step) * cols + Math.floor(x / step);
    return [clamp(orange[index]!), clamp(white[index]!)];
  };
};

export const motifs = { firmware, packs, workspace, storages, undo, stock };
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
    const s = 12; // All six pictures use the same pitch, even on narrow screens.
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

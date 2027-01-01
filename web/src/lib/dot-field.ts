// The Device page's canvas. Cache the figure-eight and the random sparkle of each dot until the canvas changes size.
import { DotPaint } from '@/lib/dot-paint.ts';

const LAP = 8000,
  TAU = Math.PI * 2;

interface Dot {
  x: number;
  y: number;
  /** [Strength, fraction of a lap] for each half of the curve that reaches this dot. */
  trace: [number, number][];
  quiet: number;
  ph: number;
  sp: number;
}

/** How lit the curve is a fraction of a lap behind its head: the trail fades out over 55% of the lap, so the whole
 * figure-eight never shows at once. */
const trail = (behind: number): number => Math.pow(Math.max(0, 1 - behind / 0.55), 1.6);

export class Field {
  private w = 0;
  private h = 0;
  private traceHeight = 0;
  private traceMiddle = 0;
  private a = 0;
  private cx = 0;
  private cy = 0;
  private dots: Dot[] = [];
  private wave = new Float64Array();
  private readonly paint: DotPaint;

  constructor(
    private readonly ctx: CanvasRenderingContext2D,
    private readonly hero = false,
  ) {
    this.paint = new DotPaint(ctx);
  }

  private curve(u: number): [number, number] {
    const t = u * TAU;
    return [this.cx + this.a * Math.cos(t), this.cy + this.a * 0.9 * Math.sin(t) * Math.cos(t)];
  }

  /** traceMiddle: where the wide homepage trace centres vertically (its copy's middle); half traceHeight by default. */
  resize(
    quiet: readonly DOMRect[],
    dpr: number,
    traceHeight = this.ctx.canvas.clientHeight,
    traceMiddle = traceHeight / 2,
  ): boolean {
    const el = this.ctx.canvas,
      w = el.clientWidth,
      h = el.clientHeight;
    if (!w || !h) return false;
    const width = Math.round(w * dpr),
      height = Math.round(h * dpr);
    if (el.width !== width) el.width = width;
    if (el.height !== height) el.height = height;
    this.ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    // Only the CSS dimensions affect the curve. Text and pixel density can change independently.
    if (w !== this.w || h !== this.h || traceHeight !== this.traceHeight || traceMiddle !== this.traceMiddle)
      this.layout(w, h, traceHeight, traceMiddle);
    this.shade(quiet);
    this.paint.clear(w, h);
    return true;
  }

  private layout(w: number, h: number, traceHeight: number, traceMiddle: number): void {
    this.traceHeight = traceHeight;
    this.traceMiddle = traceMiddle;
    this.w = w;
    this.h = h;
    this.a = Math.min(w * 0.36, h * 0.58);
    this.cx = w * 0.5;
    this.cy = h * 0.35;
    // Leave the left of the wide homepage field free for copy. On phones the copy sits below the trace.
    if (this.hero) {
      const wide = w >= 820;
      this.a = wide ? Math.min(w * 0.192, traceHeight * 0.67) : Math.min(w * 0.37, 230);
      this.cx = wide ? w * 0.74 : w / 2;
      this.cy = wide ? traceMiddle : this.a * 0.8;
    }
    const N = 640,
      pts = Array.from({ length: N }, (_, i) => this.curve(i / N));
    const step = this.hero && w < 600 ? 11 : 16,
      th = this.a * 0.075,
      lim = 9 * th * th;
    this.dots = [];
    for (let y = step / 2; y < h; y += step) {
      // Vertical distance alone rules out most samples for the entire row.
      const near: { x: number; dy2: number; at: number }[][] = [[], []];
      for (let i = 0; i < N; i++) {
        const [px, py] = pts[i]!;
        const dy = y - py;
        if (dy * dy < lim) near[i < N / 2 ? 0 : 1]!.push({ x: px, dy2: dy * dy, at: i / N });
      }
      for (let x = step / 2; x < w; x += step) {
        const trace: Dot['trace'] = [];
        for (const half of near) {
          let best = lim,
            at = 0;
          for (const sample of half) {
            const dx = x - sample.x,
              q = dx * dx + sample.dy2;
            if (q < best) {
              best = q;
              at = sample.at;
            }
          }
          if (best < lim) {
            const strength = Math.exp(-best / (th * th));
            if (strength > 0.03) trace.push([strength, at]);
          }
        }
        this.dots.push({
          x,
          y,
          trace,
          quiet: 0,
          ph: Math.random() * TAU,
          sp: 0.0004 + Math.random() * 0.0008,
        });
      }
    }
    this.wave = new Float64Array(Math.ceil((w - step / 2) / step));
    this.paint.layout(this.dots.length, step);
  }

  private shade(quiet: readonly DOMRect[]): void {
    const ss = (lo: number, hi: number, v: number) => {
      const t = Math.min(1, Math.max(0, (v - lo) / (hi - lo)));
      return t * t * (3 - 2 * t);
    };
    // Shade the trace near the text and controls, leaving the open parts of each row bright.
    const canvas = this.ctx.canvas.getBoundingClientRect();
    for (const dot of this.dots) {
      const x = canvas.left + dot.x,
        y = canvas.top + dot.y;
      let distance = Infinity;
      for (const box of quiet) {
        const dx = Math.max(box.left - x, 0, x - box.right),
          dy = Math.max(box.top - y, 0, y - box.bottom);
        distance = Math.min(distance, dx * dx + dy * dy);
      }
      dot.quiet = 1 - ss(12, 104, Math.sqrt(distance));
    }
  }

  draw(T: number, moving: boolean): void {
    const p = (T / LAP) % 1,
      hd = this.curve(p),
      hs = this.a * 0.09,
      hs2 = 2 * hs * hs;
    const wave = this.wave;
    let row = 0;
    for (let i = 0; i < this.dots.length; ++i) {
      const d = this.dots[i]!;
      let g = 40 - 16 * d.quiet,
        spark = 0;
      if (moving) {
        // The first row sets the horizontal wave for every row of this frame.
        const column = i % wave.length;
        if (i < wave.length) wave[i] = Math.sin(d.x * 0.011 + T * 0.0005);
        if (!column) row = Math.sin(d.y * 0.014 - T * 0.00035);
        g += 10 * (1 - d.quiet) * wave[column]! * row;
        if (d.quiet < 0.3) {
          const sv = Math.sin(T * d.sp + d.ph);
          if (sv > 0.994) spark = (0.7 * (sv - 0.994)) / 0.006;
        }
      }
      let o = 0,
        glow = 0;
      if (d.trace.length) {
        const hx = d.x - hd[0],
          hy = d.y - hd[1],
          hb = Math.exp(-(hx * hx + hy * hy) / hs2);
        for (const [f, at] of d.trace) {
          const behind = (((p - at) % 1) + 1) % 1,
            du = Math.min(behind, 1 - behind),
            hk = f * hb * Math.exp(-(du * du) / 0.0009);
          const tr = trail(behind);
          o = Math.max(o, hk, f * Math.min(1, tr * 1.1));
          glow = Math.max(glow, 2.8 * hk, f * 2.8 * tr);
        }
      }
      o *= 1 - 0.84 * d.quiet;
      glow *= 1 - 0.5 * d.quiet;
      const r = 1.7 + glow + 0.8 * spark;
      let cr = g + (255 - g) * o,
        cg = g + (165 - g) * o,
        cb = g * (1 - o);
      const lift = Math.min(1, spark * 0.45);
      cr += (255 - cr) * lift;
      cg += (236 - cg) * lift;
      cb += (200 - cb) * lift;
      this.paint.dot(i, d.x, d.y, cr, cg, cb, r);
    }
  }
}

// The Device page's figure (#457): a field of grey dots with an orange figure-eight traced through it, its head going
// round once every eight seconds, the dots shimmering and now and then sparking. With reduced motion: one still frame.
import { useEffect, useRef } from 'react';

const LAP = 8000,
  TAU = Math.PI * 2;

interface Dot {
  x: number;
  y: number;
  /** Nearness to the curve's first and second half: [strength, where on the curve 0..1]. */
  b: [number, number][];
  quiet: number;
  ph: number;
  sp: number;
}

class Field {
  private readonly ctx: CanvasRenderingContext2D;
  private w = 0;
  private h = 0;
  private a = 0;
  private cx = 0;
  private cy = 0;
  private dots: Dot[] = [];

  constructor(
    private readonly canvas: HTMLCanvasElement,
    private readonly quietEl: HTMLElement | null,
  ) {
    this.ctx = canvas.getContext('2d')!;
  }

  private curve(u: number): [number, number] {
    const t = u * TAU;
    return [this.cx + this.a * Math.cos(t), this.cy + this.a * 0.9 * Math.sin(t) * Math.cos(t)];
  }

  resize(): boolean {
    const el = this.canvas,
      w = el.clientWidth,
      h = el.clientHeight,
      dpr = window.devicePixelRatio || 1;
    if (!w || !h) return false;
    el.width = Math.round(w * dpr);
    el.height = Math.round(h * dpr);
    this.ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    this.w = w;
    this.h = h;
    this.a = Math.min(w * 0.36, h * 0.58);
    this.cx = w * 0.5;
    this.cy = h * 0.35;
    const N = 640,
      pts = Array.from({ length: N }, (_, i) => this.curve(i / N));
    const step = 16,
      th = this.a * 0.075,
      lim = 9 * th * th;
    const ss = (lo: number, hi: number, v: number) => {
      const t = Math.min(1, Math.max(0, (v - lo) / (hi - lo)));
      return t * t * (3 - 2 * t);
    };
    // the quiet zone: the text block, padded, falling off smoothly over 120 px outside it
    const box = this.quietEl?.getBoundingClientRect(),
      cr = el.getBoundingClientRect(),
      pad = 32,
      fall = 120,
      qx0 = box ? box.left - cr.left - pad : 0,
      qx1 = box ? box.right - cr.left + pad : 0,
      qy0 = box ? box.top - cr.top - pad : 0,
      qy1 = box ? box.bottom - cr.top + pad : 0;
    this.dots = [];
    for (let y = step / 2; y < h; y += step)
      for (let x = step / 2; x < w; x += step) {
        const best = [Infinity, Infinity],
          bi = [0, 0];
        for (let i = 0; i < N; i++) {
          const dx = x - pts[i]![0],
            dy = y - pts[i]![1],
            q = dx * dx + dy * dy,
            k = i < N / 2 ? 0 : 1;
          if (q < best[k]!) {
            best[k] = q;
            bi[k] = i;
          }
        }
        const fs = best.map((q) => {
          const f = q < lim ? Math.exp(-q / (th * th)) : 0;
          return f > 0.03 ? f : 0;
        });
        this.dots.push({
          x,
          y,
          b: [
            [fs[0]!, bi[0]! / N],
            [fs[1]!, bi[1]! / N],
          ],
          quiet: box ? 1 - ss(0, fall, Math.hypot(Math.max(qx0 - x, 0, x - qx1), Math.max(qy0 - y, 0, y - qy1))) : 0,
          ph: Math.random() * TAU,
          sp: 0.0004 + Math.random() * 0.0008,
        });
      }
    return true;
  }

  draw(T: number, moving: boolean): void {
    const ctx = this.ctx;
    ctx.fillStyle = '#000000';
    ctx.fillRect(0, 0, this.w, this.h);
    const p = (T / LAP) % 1,
      hd = this.curve(p),
      hs = this.a * 0.09,
      hs2 = 2 * hs * hs;
    for (const d of this.dots) {
      let g = 40 - 16 * d.quiet,
        spark = 0;
      if (moving) {
        g += 10 * (1 - d.quiet) * Math.sin(d.x * 0.011 + T * 0.0005) * Math.sin(d.y * 0.014 - T * 0.00035);
        if (d.quiet < 0.3) {
          const sv = Math.sin(T * d.sp + d.ph);
          if (sv > 0.994) spark = (0.7 * (sv - 0.994)) / 0.006;
        }
      }
      const hx = d.x - hd[0],
        hy = d.y - hd[1],
        hb = Math.exp(-(hx * hx + hy * hy) / hs2);
      let o = 0,
        glow = 0;
      for (const [f, at] of d.b) {
        if (!f) continue;
        const behind = (((p - at) % 1) + 1) % 1,
          du = Math.min(behind, 1 - behind),
          hk = f * hb * Math.exp(-(du * du) / 0.0009);
        const tr = Math.pow(Math.max(0, 1 - behind / 0.55), 1.6);
        o = Math.max(o, hk, f * Math.min(1, tr * 1.1));
        glow = Math.max(glow, 2.8 * hk, f * 2.8 * tr);
      }
      const r = 1.7 + glow + 0.8 * spark;
      let cr = g + (255 - g) * o,
        cg = g + (165 - g) * o,
        cb = g * (1 - o);
      const lift = Math.min(1, spark * 0.45);
      cr += (255 - cr) * lift;
      cg += (236 - cg) * lift;
      cb += (200 - cb) * lift;
      ctx.fillStyle = `rgb(${cr | 0},${cg | 0},${cb | 0})`;
      ctx.beginPath();
      ctx.arc(d.x, d.y, r, 0, TAU);
      ctx.fill();
    }
  }
}

export function DotField({ quiet = null }: { quiet?: HTMLElement | null }) {
  const ref = useRef<HTMLCanvasElement>(null);
  useEffect(() => {
    const canvas = ref.current;
    if (!canvas?.getContext('2d')) return;
    const field = new Field(canvas, quiet);
    const still = window.matchMedia('(prefers-reduced-motion: reduce)');
    let raf = 0;
    const frame = (T: number) => {
      field.draw(T, true);
      raf = requestAnimationFrame(frame);
    };
    const run = () => {
      cancelAnimationFrame(raf);
      if (!field.resize()) return;
      if (still.matches) field.draw(1600, false);
      else raf = requestAnimationFrame(frame);
    };
    const observer = new ResizeObserver(run);
    observer.observe(canvas);
    if (quiet) observer.observe(quiet);
    still.addEventListener('change', run);
    return () => {
      cancelAnimationFrame(raf);
      observer.disconnect();
      still.removeEventListener('change', run);
    };
  }, [quiet]);
  return <canvas ref={ref} aria-hidden className="absolute inset-0 block size-full" />;
}

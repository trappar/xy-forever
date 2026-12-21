// A Home section's dot picture (src/lib/dot-motif.ts): it moves only while in view; with reduced motion, one still frame.
import { useEffect, useRef } from 'react';
import { Motif, motifs, type MotifName } from '@/lib/dot-motif.ts';

const STILL_AT = 4800; // Both edits, the undo arrow and the keyboard are visible.

export function DotMotif({ motif }: { motif: MotifName }) {
  const ref = useRef<HTMLCanvasElement>(null);
  useEffect(() => {
    const canvas = ref.current;
    const ctx = canvas?.getContext('2d');
    if (!canvas || !ctx) return;
    const picture = new Motif(ctx, motifs[motif]);
    const still = window.matchMedia('(prefers-reduced-motion: reduce)');
    let visible = false;
    let raf = 0;
    const frame = (T: number) => {
      picture.draw(T, true);
      raf = requestAnimationFrame(frame);
    };
    const run = () => {
      cancelAnimationFrame(raf);
      if (!picture.resize(window.devicePixelRatio || 1)) return;
      if (still.matches || !visible) picture.draw(STILL_AT, false);
      else raf = requestAnimationFrame(frame);
    };
    const visibility = new IntersectionObserver(([entry]) => {
      if (!entry || visible === entry.isIntersecting) return;
      visible = entry.isIntersecting;
      run();
    });
    visibility.observe(canvas);
    const observer = new ResizeObserver(run);
    observer.observe(canvas);
    still.addEventListener('change', run);
    return () => {
      cancelAnimationFrame(raf);
      visibility.disconnect();
      observer.disconnect();
      still.removeEventListener('change', run);
    };
  }, [motif]);
  return <canvas ref={ref} aria-hidden className="absolute inset-0 block size-full" />;
}

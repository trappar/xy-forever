// A Home section's dot picture (src/lib/dot-motif.ts): it moves only while in view, from its beginning once enough of it
// shows; with reduced motion, one still frame.
import { useEffect, useRef } from 'react';
import { Motif, motifs, stillAt, type MotifName } from '@/lib/dot-motif.ts';

const ENOUGH = 0.4; // of the picture in view, for its story to start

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
    let begun = false;
    let start: number | null = null;
    const frame = (T: number) => {
      if (begun) start ??= T;
      picture.draw(start === null ? 0 : T - start, true);
      raf = requestAnimationFrame(frame);
    };
    const run = () => {
      cancelAnimationFrame(raf);
      if (!picture.resize(window.devicePixelRatio || 1)) return;
      if (still.matches || !visible) picture.draw(stillAt[motif], false);
      else raf = requestAnimationFrame(frame);
    };
    const visibility = new IntersectionObserver(
      (entries) => {
        const entry = entries.at(-1);
        if (!entry) return;
        if (!entry.isIntersecting) {
          begun = false;
          start = null;
        } else if (entry.intersectionRatio >= ENOUGH) begun = true;
        if (visible === entry.isIntersecting) return;
        visible = entry.isIntersecting;
        run();
      },
      { threshold: [0, ENOUGH] },
    );
    visibility.observe(canvas);
    const observer = new ResizeObserver(run);
    observer.observe(canvas);
    still.addEventListener('change', run);
    canvas.addEventListener('contextrestored', run); // the browser dropped the canvas's content: drawn whole again
    return () => {
      cancelAnimationFrame(raf);
      visibility.disconnect();
      observer.disconnect();
      still.removeEventListener('change', run);
      canvas.removeEventListener('contextrestored', run);
    };
  }, [motif]);
  return <canvas ref={ref} aria-hidden className="absolute inset-0 block size-full" />;
}

// The Device page's figure (#457): a field of grey dots with an orange figure-eight traced through it, its head going
// round once every eight seconds, the dots shimmering and now and then sparking. With reduced motion: one still frame.
import { useEffect, useRef } from 'react';
import { Field } from '@/lib/dot-field.ts';

export function DotField({ quiet = null }: { quiet?: HTMLElement | null }) {
  const ref = useRef<HTMLCanvasElement>(null);
  const fieldRef = useRef<Field | null>(null);
  useEffect(() => {
    const canvas = ref.current;
    const ctx = canvas?.getContext('2d');
    if (!canvas || !ctx) return;
    const field = (fieldRef.current ??= new Field(ctx));
    const still = window.matchMedia('(prefers-reduced-motion: reduce)');
    let raf = 0;
    const frame = (T: number) => {
      field.draw(T, true);
      raf = requestAnimationFrame(frame);
    };
    const run = () => {
      cancelAnimationFrame(raf);
      if (!field.resize(quiet, window.devicePixelRatio || 1)) return;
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

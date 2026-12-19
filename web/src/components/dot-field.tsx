// The Device and Home pages’ figure (#457): a field of grey dots with an orange figure-eight traced through it, its head going
// round once every eight seconds, the dots shimmering and now and then sparking. With reduced motion: one still frame.
import { useEffect, useRef, type RefObject } from 'react';
import { Field } from '@/lib/dot-field.ts';

export function DotField({ quiet = null, hero }: { quiet?: HTMLElement | null; hero?: RefObject<HTMLElement | null> }) {
  const ref = useRef<HTMLCanvasElement>(null);
  const fieldRef = useRef<Field | null>(null);
  useEffect(() => {
    const canvas = ref.current;
    const ctx = canvas?.getContext('2d');
    if (!canvas || !ctx) return;
    const field = (fieldRef.current ??= new Field(ctx, !!hero));
    const traceArea = hero?.current;
    const still = window.matchMedia('(prefers-reduced-motion: reduce)');
    let visible = true;
    let raf = 0;
    const frame = (T: number) => {
      field.draw(T, true);
      raf = requestAnimationFrame(frame);
    };
    // The trace centres on the middle of the trace area's content box, where its copy is centred.
    const middle = (area: HTMLElement) => {
      const style = getComputedStyle(area),
        top = parseFloat(style.paddingTop),
        bottom = parseFloat(style.paddingBottom);
      return top + (area.clientHeight - top - bottom) / 2;
    };
    const run = () => {
      cancelAnimationFrame(raf);
      const dpr = window.devicePixelRatio || 1;
      if (!visible || !field.resize(quiet, dpr, traceArea?.clientHeight, traceArea ? middle(traceArea) : undefined))
        return;
      if (still.matches) field.draw(1600, false);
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
    if (traceArea) observer.observe(traceArea);
    if (quiet) observer.observe(quiet);
    still.addEventListener('change', run);
    return () => {
      cancelAnimationFrame(raf);
      visibility.disconnect();
      observer.disconnect();
      still.removeEventListener('change', run);
    };
  }, [quiet, hero]);
  return <canvas ref={ref} aria-hidden className="absolute inset-0 block size-full" />;
}

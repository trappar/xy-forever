// The Device and Home pages’ figure: a field of grey dots with an orange figure-eight traced through it, its head going
// round once every eight seconds, the dots shimmering and now and then sparking. With reduced motion: one still frame.
import { useEffect, useRef, type RefObject } from 'react';
import { Field } from '@/lib/dot-field.ts';

// Measure only what covers the field, including individual lines of wrapped copy. The rest of the
// layout can be much wider than the words, particularly on Device. Never read layout on animation frames.
function foreground(area: HTMLElement): DOMRect[] {
  const rects = [...area.querySelectorAll('button, [role="progressbar"]')].map((e) => e.getBoundingClientRect());
  const words = document.createTreeWalker(area, NodeFilter.SHOW_TEXT);
  const range = document.createRange();
  for (let node = words.nextNode(); node; node = words.nextNode()) {
    if (!node.textContent?.trim()) continue;
    range.selectNodeContents(node);
    rects.push(...range.getClientRects());
  }
  return rects;
}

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
      if (
        !visible ||
        !field.resize(
          quiet ? foreground(quiet) : [],
          dpr,
          traceArea?.clientHeight,
          traceArea ? middle(traceArea) : undefined,
        )
      )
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
    const changes = quiet && new MutationObserver(run);
    if (quiet && changes) {
      observer.observe(quiet);
      // A new startup name or verification result can have the same height as the previous one.
      changes.observe(quiet, { childList: true, subtree: true, characterData: true });
    }
    still.addEventListener('change', run);
    canvas.addEventListener('contextrestored', run); // the browser dropped the canvas's content: drawn whole again
    return () => {
      cancelAnimationFrame(raf);
      visibility.disconnect();
      observer.disconnect();
      changes?.disconnect();
      still.removeEventListener('change', run);
      canvas.removeEventListener('contextrestored', run);
    };
  }, [quiet, hero]);
  return <canvas ref={ref} aria-hidden className="absolute inset-0 block size-full" />;
}

import { expect, it, vi } from 'vitest';
import { Field } from '@/lib/dot-field.ts';
import { dotCanvas } from './dot-canvas.ts';

it('reshades the same dots when text moves and rebuilds the grid when the canvas grows', () => {
  const { canvas, ctx, colours } = dotCanvas({ clientWidth: 320, clientHeight: 160 });
  const field = new Field(ctx);
  const render = (quiet: DOMRect[], dpr = 1, time = 1600) => {
    field.resize(quiet, dpr);
    field.draw(time, true);
    return colours();
  };
  const text = [{ left: 10, top: 10, right: 30, bottom: 30 } as DOMRect];
  const first = render([]);
  const shaded = render(text);
  expect(shaded[0]).toBe('rgb(24,24,24)');
  expect(shaded.at(-1)).toBe(first.at(-1));
  // Sweep the head through both loops and the crossing. Even the brightest moving dot fades
  // behind a foreground control, and an unrelated patch of the field stays bright.
  for (let time = 0; time < 8000; time += 250) {
    const visible = render([], 1, time);
    const red = (color: string) => parseInt(color.slice(4), 10);
    const head = visible.reduce((best, color, i) => (red(color) > red(visible[best]!) ? i : best), 0);
    expect(red(visible[head]!)).toBeGreaterThan(100);
    const x = 18 + 16 * (head % 20),
      y = 18 + 16 * Math.floor(head / 20);
    const covered = render([{ left: x - 5, top: y - 5, right: x + 5, bottom: y + 5 } as DOMRect], 1, time);
    expect(red(covered[head]!)).toBeLessThan(62);
    const far = x > 170 ? 0 : 19;
    expect(covered[far]).toEqual(visible[far]);
  }
  expect(render([], 2)).toEqual(first);
  expect([canvas.width, canvas.height]).toEqual([640, 320]);
  canvas.clientWidth *= 2;
  expect(render([])).toHaveLength(first.length * 2);
});

it('draws only the dots that changed, and the canvas looks as if every one was drawn', () => {
  const { ctx, dots } = dotCanvas({ clientWidth: 640, clientHeight: 320 });
  const field = new Field(ctx);
  field.resize([], 1);
  field.draw(0, true);
  const all = ctx.drawn;
  expect(all).toBe(40 * 20);
  for (let frame = 1; frame <= 10; frame++) field.draw((frame * 1000) / 60, true);
  expect(ctx.drawn - all).toBeLessThan(10 * all * 0.3);
  const changed = dots();
  field.resize([], 1); // clears the canvas: the next frame draws every dot
  expect(dots()).toEqual([]);
  field.draw(10_000 / 60, true);
  expect(dots().join('\n')).toBe(changed.join('\n'));
});

it('keeps the wave aligned when a resize adds a column', () => {
  const { canvas, ctx, colours, columns } = dotCanvas({ clientWidth: 40, clientHeight: 160 });
  const field = new Field(ctx);
  for (const width of [40, 41]) {
    canvas.clientWidth = width;
    const random = vi.spyOn(Math, 'random').mockReturnValue(0); // no sparkle at these times
    try {
      field.resize([], 1);
    } finally {
      random.mockRestore();
    }
    for (const time of [1000, 2000]) {
      field.draw(time, true);
      // The last row is well below the trace.
      const xs = width === 40 ? [8, 24] : [8, 24, 40];
      expect(columns()).toEqual(xs);
      const expected = xs.map((x) => {
        const g = Math.floor(40 + 10 * Math.sin(x * 0.011 + time * 0.0005) * Math.sin(152 * 0.014 - time * 0.00035));
        return 'rgb(' + [g, g, g].join(',') + ')';
      });
      expect(colours().slice(-expected.length)).toEqual(expected);
    }
  }
});

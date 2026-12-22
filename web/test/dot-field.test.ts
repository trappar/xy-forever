import { expect, it } from 'vitest';
import { Field } from '@/lib/dot-field.ts';

it('reshades the same dots when text moves and rebuilds the grid when the canvas grows', () => {
  const canvas = {
    clientWidth: 320,
    clientHeight: 160,
    width: 0,
    height: 0,
    getBoundingClientRect: () => ({ left: 10, top: 10 }),
  };
  const colors: string[] = [];
  const ctx = {
    canvas,
    fillStyle: '',
    setTransform() {},
    fillRect() {},
    beginPath() {},
    arc() {},
    fill() {
      colors.push(this.fillStyle);
    },
  };
  const field = new Field(ctx as unknown as CanvasRenderingContext2D);
  const render = (quiet: DOMRect[], dpr = 1, time = 1600) => {
    field.resize(quiet, dpr);
    field.draw(time, true);
    return colors.splice(0);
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

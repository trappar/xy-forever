import { expect, it } from 'vitest';
import { Field } from '../src/lib/dot-field.ts';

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
  const render = (quiet: HTMLElement | null, dpr = 1) => {
    field.resize(quiet, dpr);
    field.draw(1600, true);
    return colors.splice(0);
  };
  const text = { getBoundingClientRect: () => ({ left: 10, top: 10, right: 30, bottom: 30 }) } as HTMLElement;
  const first = render(null);
  const shaded = render(text);
  expect(shaded[0]).toBe('rgb(24,24,24)');
  expect(shaded.at(-1)).toBe(first.at(-1));
  expect(render(null, 2)).toEqual(first);
  expect([canvas.width, canvas.height]).toEqual([640, 320]);
  canvas.clientWidth *= 2;
  expect(render(null)).toHaveLength(first.length * 2);
});

import { expect, it } from 'vitest';
import { Motif, motifs, type MotifName } from '@/lib/dot-motif.ts';

it('lights part of each picture orange and draws every dot in a real colour', () => {
  for (const name of Object.keys(motifs) as MotifName[]) {
    const colors: string[] = [];
    const columns: number[] = [];
    const canvas = { clientWidth: 360, clientHeight: 270, width: 0, height: 0 };
    const ctx = {
      canvas,
      fillStyle: '',
      setTransform() {},
      fillRect() {},
      beginPath() {},
      arc(x: number, y: number) {
        if (y === 6) columns.push(x);
      },
      fill() {
        colors.push(this.fillStyle);
      },
    };
    const picture = new Motif(ctx as unknown as CanvasRenderingContext2D, motifs[name]);
    expect(picture.resize(2)).toBe(true);
    picture.draw(4800, false);
    expect(columns, name).toEqual(Array.from({ length: 30 }, (_, i) => 6 + 12 * i));
    for (const T of [0, 1300, 5000]) picture.draw(T, true);
    expect(
      colors.filter((c) => !/^rgb\(\d+,\d+,\d+\)$/.test(c)),
      name,
    ).toEqual([]);
    const orange = colors.some((c) => {
      const [r, , b] = c.slice(4, -1).split(',').map(Number);
      return r! > 200 && b! < 60;
    });
    expect(orange, name).toBe(true);
  }
});

/** Sample the same dot centres as the cards, independent of background shimmer. */
function frame(name: MotifName, cols: number, rows: number) {
  const shade = motifs[name](cols * 12, rows * 12, 12);
  return (t: number) =>
    Array.from({ length: rows }, (_, r) => Array.from({ length: cols }, (_, c) => shade(6 + c * 12, 6 + r * 12, t)[0]));
}

it('keeps the first workspace edits intact while the second project changes, including on compact layouts', () => {
  for (const [cols, rows] of [
    [33, 25],
    [28, 19],
    [19, 14],
  ] as const) {
    const draw = frame('workspace', cols, rows);
    const lit = (t: number) =>
      draw(t)
        .flat()
        .filter((x) => x > 0.9).length;
    expect(lit(2800)).toBeGreaterThan(lit(0));
    expect(lit(6200)).toBeGreaterThan(lit(3600));
    expect(draw(7600)).toEqual(draw(2800));
    expect(draw(9600)).toEqual(draw(0));
  }
});

it('changes the controls individually and clears both together as the undo arrow lights', () => {
  const draw = frame('undo', 33, 25);
  const sliders = (t: number) => {
    const dots = draw(t);
    return [6, 12].map((r) => Math.max(...dots[r]!.slice(0, 18)));
  };
  expect(sliders(1800)).toEqual([1, 0]);
  expect(sliders(4800)).toEqual([1, 1]);
  expect(sliders(5600)).toEqual([0.5, 0.5]);
  expect(sliders(6000)).toEqual([0, 0]);
});

it('draws the infinity sign before the keyboard lights up and returns to the start', () => {
  const draw = frame('stock', 33, 25);
  const lit = (t: number) =>
    draw(t)
      .flat()
      .filter((x) => x > 0.8).length;
  expect(lit(2300)).toBeGreaterThan(lit(900));
  expect(lit(2300)).toBeGreaterThan(lit(4800));
  expect(draw(4800)).not.toEqual(draw(6200));
  expect(draw(9600)).toEqual(draw(0));
});

import { expect, it, vi } from 'vitest';
import { Motif, motifs, stillAt, type MotifName } from '@/lib/dot-motif.ts';
import { dotCanvas } from './dot-canvas.ts';

it('leaves a hidden canvas alone and redraws the same grid at a new density', () => {
  const { canvas, ctx, dots } = dotCanvas({ clientWidth: 0, clientHeight: 143 });
  const transform = vi.spyOn(ctx, 'setTransform');
  const picture = new Motif(ctx, motifs.workspace);
  expect(picture.resize(1.25)).toBe(false);
  expect(transform).not.toHaveBeenCalled();
  canvas.clientWidth = 203;
  expect(picture.resize(1.25)).toBe(true);
  expect([canvas.width, canvas.height]).toEqual([254, 179]);
  expect(transform).toHaveBeenLastCalledWith(1.25, 0, 0, 1.25, 0, 0);
  picture.draw(420, true);
  const first = dots();
  expect(picture.resize(2)).toBe(true);
  expect(dots()).toEqual([]);
  picture.draw(420, true);
  expect(dots()).toEqual(first);
});

it('lights part of each picture orange and draws every dot in a real colour', () => {
  for (const name of Object.keys(motifs) as MotifName[]) {
    const { ctx, columns, colours, dots } = dotCanvas({ clientWidth: 360, clientHeight: 270 });
    const picture = new Motif(ctx, motifs[name]);
    expect(picture.resize(2)).toBe(true);
    picture.draw(stillAt[name], false);
    expect(columns(), name).toEqual(Array.from({ length: 30 }, (_, i) => 6 + 12 * i));
    const colors = colours();
    for (const T of [0, 1300, 5000]) picture.draw(T, true);
    colors.push(...colours());
    const changed = dots().join('\n');
    picture.resize(2); // drawn whole: the same picture as by its changes
    picture.draw(5000, true);
    expect(dots().join('\n'), name).toBe(changed);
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

/** The orange and white of every dot, at the cards' own dot centres. */
function frame(name: MotifName, cols: number, rows: number) {
  const shade = motifs[name](cols * 12, rows * 12, 12);
  return (t: number) =>
    Array.from({ length: rows }, (_, r) => Array.from({ length: cols }, (_, c) => shade(6 + c * 12, 6 + r * 12, t)));
}
const sizes = [
  [33, 24],
  [28, 19],
  [19, 14],
  [17, 13],
] as const;

it('brings the first work in progress back exactly as it was left, then adds to it', () => {
  for (const [cols, rows] of sizes) {
    const draw = frame('workspace', cols, rows);
    const orange = (t: number) => draw(t).map((row) => row.map(([o]) => o));
    const lit = (t: number) =>
      orange(t)
        .flat()
        .filter((o) => o > 0.9).length;
    expect(orange(4000), `${cols}x${rows}`).not.toEqual(orange(2400));
    expect(orange(7600), `${cols}x${rows}`).toEqual(orange(2400));
    expect(lit(8000)).toBeGreaterThan(lit(7600));
  }
});

it('lights both cable ends just above the storage boxes, then the boxes', () => {
  const draw = frame('storages', 30, 23);
  const start = draw(0),
    arrived = draw(810),
    fading = draw(1170);
  for (const col of [8, 22]) {
    expect(start[9]![col]).toEqual([0, 0.3]);
    expect(arrived[9]![col]).toEqual([1, 0.3]);
    expect(arrived[10]![col]).toEqual([0.5, 0]);
    expect(fading[9]![col]).toEqual([0, 0.3]);
    expect(fading[10]![col]![0]).toBeGreaterThan(0.5);
  }
});

it('undoes the changes one at a time and ends exactly as it began', () => {
  for (const [cols, rows] of sizes) {
    const draw = frame('undo', cols, rows);
    const pending = (t: number) =>
      draw(t)
        .flat()
        .filter(([o]) => o > 0.85).length;
    const counts = [3500, 4700, 5900, 7000].map(pending);
    expect(counts, `${cols}x${rows}`).toEqual([...counts].sort((a, b) => b - a));
    expect(new Set(counts).size).toBe(4);
    expect(draw(7000)).toEqual(draw(0));
  }
});

it('leaves no orange on the OP-XY once the original system is up', () => {
  for (const [cols, rows] of sizes) {
    const draw = frame('stock', cols, rows);
    const orange = (t: number) => draw(t).some((row) => row.some(([o]) => o > 0));
    expect(orange(3400), `${cols}x${rows}`).toBe(true);
    expect(orange(9000), `${cols}x${rows}`).toBe(false);
    expect(draw(9000)).not.toEqual(draw(7000));
  }
});

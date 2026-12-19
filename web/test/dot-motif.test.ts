import { expect, it } from 'vitest';
import { Motif, motifs, type MotifName } from '../src/lib/dot-motif.ts';

it('lights part of each picture orange and draws every dot in a real colour', () => {
  for (const name of Object.keys(motifs) as MotifName[]) {
    const colors: string[] = [];
    const canvas = { clientWidth: 360, clientHeight: 270, width: 0, height: 0 };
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
    const picture = new Motif(ctx as unknown as CanvasRenderingContext2D, motifs[name]);
    expect(picture.resize(2)).toBe(true);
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

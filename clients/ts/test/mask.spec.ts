// The masked replies of file.read_stream (protocol 1.53): every length and content comes back, no byte is 0xFF, and a
// Mac's serial queue (tty.ts) drops nothing of them, small replies back to back included.
import { expect, test } from 'vitest';
import { unmask } from '../src/mask.ts';
import * as v1 from '../src/v1.ts';
import { macTty, mask } from './tty.ts';

const contents: Record<string, (i: number) => number> = {
  'all 0xFF': () => 0xff,
  'every value': (i) => 255 - (i % 256),
  'all but one': (i) => 255 - (i % 251), // 251 values in a block of 252
};

test.each(Object.entries(contents))('%s: lengths 0 to 600 and around the groups, without a 0xFF', (_, byte) => {
  const lengths = [...Array(601).keys(), 1007, 1008, 1009, 1012, 1013, 2016, 2017, 4095, 4096];
  for (const n of lengths) {
    const data = Uint8Array.from({ length: n }, (_, i) => byte(i));
    const sent = mask(data);
    expect(sent.includes(0xff)).toBe(false);
    expect(sent.length).toBe(n + 4 * Math.ceil(n / 1008));
    expect(unmask(sent)).toEqual(data);
  }
});

test('a length no masked reply has is refused', () => {
  for (const n of [1, 4, 1013, 1016]) expect(() => unmask(new Uint8Array(n))).toThrow('a masked reply');
});

test('small replies back to back: only seq, length and CRC can still be 0xFF, and nothing is dropped', () => {
  const full = new Uint8Array(600).fill(0xff);
  for (const n of [0, 1, 200, 235, 236, 600]) {
    const frames = Array.from({ length: 255 }, (_, seq) =>
      v1.encodeFrame(
        v1.TYPE['file.read_stream'] | v1.REPLY,
        seq + 1,
        Uint8Array.of(0, 0, 0, 0, ...mask(full.subarray(0, n))),
      ),
    );
    const stream = Uint8Array.from(frames.flatMap((f) => [...f]));
    // As many at once as a transfer has in flight, from every reply on.
    for (let i = 0; i + v1.MAX_PIPE <= frames.length; i++) {
      const burst = stream.subarray(i * frames[0]!.length, (i + v1.MAX_PIPE) * frames[0]!.length);
      expect(macTty(burst).length).toBe(burst.length);
    }
  }
});

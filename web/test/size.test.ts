import { expect, it } from 'vitest';
import { bytesText, explorerSize } from '../src/lib/size.ts';

it.each([
  [0, '0 B'],
  [1023, '1023 B'],
  [1024, '1.0 KiB'],
  [1536, '1.5 KiB'],
  [1 << 20, '1.0 MiB'],
  [100 << 20, '100 MiB'],
  [1024 << 20, '1,024 MiB'],
] as const)('shows %i bytes as %s', (bytes, expected) => {
  expect(bytesText(bytes)).toBe(expected);
});

it('rounds up to whole KB for the Windows copy steps', () => {
  expect(explorerSize(1024)).toBe('1 KB');
  expect(explorerSize(1025)).toBe('2 KB');
});

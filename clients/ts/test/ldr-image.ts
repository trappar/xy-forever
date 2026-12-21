/** A synthetic loader with a single block at the entry, four bytes by default. */
export function ldrImage(size = 4): Uint8Array {
  const data = new Uint8Array(48 + size);
  const view = new DataView(data.buffer);
  const header = (at: number, flags: number, target: number, count: number, argument: number) => {
    view.setUint32(at, (0xad000000 | flags) >>> 0, true);
    view.setUint32(at + 4, target, true);
    view.setUint32(at + 8, count, true);
    view.setUint32(at + 12, argument, true);
    data[at + 2] = data.subarray(at, at + 16).reduce((x, b) => x ^ b, 0);
  };
  header(0, 0x5004, 0x11a00000, 0, 32 + size);
  header(16, 4, 0x11a00000, size, 0);
  header(32 + size, 0x8004, 0x11a00000, 0, 0);
  return data;
}

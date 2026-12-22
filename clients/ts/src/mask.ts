// A masked file.read_stream reply (protocol 1.53): no byte of it is 0xFF. While Chrome has the port open, macOS stores
// each 0xFF twice in a queue of 1,024 bytes and drops what no longer fits, so replies with many of them lost their ends.
import { XyfError } from './errors.ts';

/** The first protocol minor whose file.read_stream takes `masked`. */
export const MASKED_SINCE = 53;
const BLOCK = 252;

/** The file bytes: one mask for each BLOCK of them, padded to a multiple of 4, then the bytes XOR their block's mask. */
export function unmask(data: Uint8Array): Uint8Array {
  const masks = Math.ceil(data.length / (4 * BLOCK + 4)) * 4;
  const out = data.slice(masks);
  if (masks > 0 && out.length <= (masks - 4) * BLOCK)
    throw new XyfError('protocol', `a masked reply of ${data.length} bytes`, { command: 'file.read_stream' });
  for (let block = 0, at = 0; at < out.length; block++) {
    const mask = data[block]!;
    const end = Math.min(at + BLOCK, out.length);
    if (mask === 0) at = end;
    else for (; at < end; at++) out[at]! ^= mask;
  }
  return out;
}

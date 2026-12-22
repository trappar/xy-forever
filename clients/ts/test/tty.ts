// How a Mac hands a serial port's bytes to Chrome, and the device's side of a masked reply (the tests' own copy).

/**
 * The bytes Chrome gets of those the port received at once. Chrome marks parity errors (PARMRK), so macOS stores each
 * 0xFF twice in the tty's queue. It takes 1,020 bytes from the port at a time into a queue that holds 1,024, and what
 * no longer fits is dropped without a word.
 */
export function macTty(bytes: Uint8Array): Uint8Array<ArrayBuffer> {
  const kept: number[] = [];
  for (let at = 0; at < bytes.length; at += 1020) {
    let queued = 0;
    for (const b of bytes.subarray(at, at + 1020)) {
      queued += b === 0xff ? 2 : 1;
      if (queued <= 1024) kept.push(b);
    }
  }
  return Uint8Array.from(kept);
}

/** file.read_stream's data with `masked` 1, as the device sends it (target/usb/usb_proto.cpp, mask). */
export function mask(data: Uint8Array): Uint8Array {
  const masks = Math.ceil(data.length / 1008) * 4;
  const out = new Uint8Array(masks + data.length);
  for (let block = 0; block * 252 < data.length; block++) {
    const piece = data.subarray(block * 252, (block + 1) * 252);
    let free = 0xff;
    while (piece.includes(free)) free--;
    out[block] = free ^ 0xff;
    out.set(
      piece.map((b) => b ^ out[block]!),
      masks + block * 252,
    );
  }
  return out;
}

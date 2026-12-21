// A file sent beside the serial service: the web app's MTP over WebUSB, about four times serial's speed on
// a Mac. The serial service still checks it (file.hash) and does everything else; any failure falls back to serial.
import { sha256 } from './client.ts';
import type { Client, TransferOptions } from './client.ts';

/** Sends one file to a /yaffs2 path some other way than serial (missing folders created); throws on any failure. */
export interface FileSender {
  send(path: string, data: Uint8Array, onProgress?: (fraction: number) => void): Promise<void>;
}

/**
 * data put at path by sender, then checked on the OP-XY by SHA-256. True: it is there, whole. False (the sender
 * failed, or the stored file differs): whatever it left at path is deleted, and the caller sends data over serial.
 * onProgress as the serial write reports it; onCheck once the sender is done, while the OP-XY hashes the file.
 */
export async function sendAside(
  client: Client,
  sender: FileSender,
  path: string,
  data: Uint8Array,
  options: TransferOptions = {},
): Promise<boolean> {
  const { onProgress, onCheck, ...call } = options;
  try {
    await sender.send(path, data, (fraction) => onProgress?.(Math.round(fraction * data.length), data.length));
    onCheck?.(); // file.hash reads the whole file before it answers
    const [stored, expected] = await Promise.all([client.fileSha256(path, data.length, call), sha256(data)]);
    if (stored.length === expected.length && stored.every((byte, i) => byte === expected[i])) return true;
  } catch {
    /* sent over serial instead */
  }
  await client.deleteFile(path, call).catch(() => {});
  return false;
}

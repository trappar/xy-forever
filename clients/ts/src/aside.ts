// A file sent beside the serial service: the web app's MTP over WebUSB, about four times serial's speed on
// a Mac. The serial service still checks it (file.hash) and does everything else; any failure falls back to serial.
import { hex, sha256 } from './client.ts';
import type { Client, TransferOptions } from './client.ts';
import { TMP_ROOT } from './paths.ts';

/** Sends one file to a /yaffs2 path some other way than serial (missing folders created); throws on any failure. */
export interface FileSender {
  send(path: string, data: Uint8Array, onProgress?: (fraction: number) => void): Promise<void>;
}

/** A new folder for one upload until it is checked and moved into place. The OP-XY removes tmp/pkg-* folders when its
 * menu starts and after each package session (usb_menu_job_slot.cpp sweep_step), so an interrupted upload never stays.
 * Not pkg-v1-*: a package transaction clears those before it takes the upload. */
export const asideFolder = (): string => `${TMP_ROOT}/pkg-mtp-${hex(crypto.getRandomValues(new Uint8Array(8)))}`;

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

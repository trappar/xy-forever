// A package's manifest.json and its bounded in-memory text view. Hash the original bytes before semantic admission.
import { nativePackageText } from './native-json.ts';
import type { CallOptions, Client } from './client.ts';
import { LIBRARY_ROOT } from './paths.ts';

export const NATIVE_MANIFEST = 'manifest.json';
export function recordName(names: Iterable<string>): string | undefined {
  return new Set(names).has(NATIVE_MANIFEST) ? NATIVE_MANIFEST : undefined;
}
/** The text view of a package record (name: its file, manifest.json); no name: data is the text view already. */
export function packageText(data: Uint8Array, name?: string): Uint8Array {
  return name === undefined ? data : nativePackageText(data);
}
export function packageValues(data: Uint8Array, name: string = NATIVE_MANIFEST): Record<string, string> {
  const out: Record<string, string> = {};
  for (const line of new TextDecoder().decode(packageText(data, name)).split(/\r\n|\r|\n/)) {
    const at = line.indexOf('=');
    if (at >= 0 && !line.startsWith('#')) out[line.slice(0, at)] = line.slice(at + 1);
  }
  return out;
}

function keyValues(text: string): Record<string, string> {
  const out: Record<string, string> = {};
  for (const raw of text.split('\n')) {
    const line = raw.trim();
    const at = line.indexOf('=');
    if (line && !line.startsWith('#') && at > 0) out[line.slice(0, at).trim()] = line.slice(at + 1).trim();
  }
  return out;
}

export async function readLibraryEntry(
  client: Client,
  id: string,
  options: CallOptions,
): Promise<Record<string, string>> {
  const data = await client.readFile(`${LIBRARY_ROOT}/${id}/${NATIVE_MANIFEST}`, options);
  return keyValues(new TextDecoder().decode(packageText(data, NATIVE_MANIFEST)));
}

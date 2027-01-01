// Our os.ldr, served from this app's own origin (release/os.ldr, staged by scripts/web/web_release.py) and pinned here
// by its SHA-256 (release.json, written by that script from a verified build; committed in a release pull request).
// The page refuses any other bytes. Builds are deterministic, so anyone can rebuild the pinned image from its commit.
// Canary and preview: the Pages deploy bakes the commit's built os.ldr (scripts/web/web_canary.py) as
// canary/os.ldr with its pin, canary/release.json (channel 'canary' on main, 'preview' on PR previews), read at run
// time; without one the app offers Stable only.
import pin from '@/install/release.json';
import { sha256Hex } from '@/install/checks.ts';

export interface ReleasePin {
  readonly schema: number;
  readonly version: string;
  readonly image: string;
  readonly sha256: string;
  readonly bytes: number;
  /** The USB protocol the image speaks (its hello's proto; scripts/web/web_release.py reads it from the image). The
   * client's OLDEST_PROTOCOL must not be newer than the stable pin's (a web test holds it). */
  readonly protocol?: string;
  readonly notes?: string;
  /** Set on a canary or preview build: its source commit (full SHA) and that commit's date (ISO 8601, UTC). */
  readonly channel?: OfferedChannel;
  readonly commit?: string;
  readonly date?: string;
}
type OfferedChannel = 'canary' | 'preview';
export type Channel = 'stable' | OfferedChannel;
const CANARY_PIN = `${import.meta.env.BASE_URL}canary/release.json`;
const noStore = (url: string): Promise<Response> => fetch(url, { cache: 'no-store' });

export const channelOf = (release: ReleasePin): Channel =>
  release.channel === 'canary' || release.channel === 'preview' ? release.channel : 'stable';
/** Whether a protocol (hello's proto, a pin's protocol) is 1.minor or later. */
export const speaks = (protocol: string | undefined, minor: number): boolean =>
  !!protocol?.startsWith('1.') && Number(protocol.slice(2)) >= minor;
/** Its XY Forever offers the tutorial once its first setup ended (menu.tutorial). */
export const teaches = (release: ReleasePin | null): boolean => speaks(release?.protocol, 62);
/** Where this origin serves a channel's os.ldr. */
export const releaseUrl = (release: ReleasePin): string =>
  `${import.meta.env.BASE_URL}${channelOf(release) === 'stable' ? 'release' : 'canary'}/os.ldr`;

/** The pin a stable, canary or preview release must have, else null. */
export function validPin(value: unknown): ReleasePin | null {
  const v = value as Partial<ReleasePin> | null;
  if (!v || typeof v !== 'object' || v.schema !== 1 || typeof v.version !== 'string') return null;
  if (typeof v.sha256 !== 'string' || !/^[0-9a-f]{64}$/.test(v.sha256) || v.image !== v.sha256.slice(0, 8)) return null;
  if (typeof v.bytes !== 'number' || !(v.bytes > 0)) return null;
  if (v.channel === undefined) return v as ReleasePin;
  const dated = typeof v.date === 'string' && /^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\dZ$/.test(v.date);
  return (v.channel === 'canary' || v.channel === 'preview') &&
    typeof v.commit === 'string' &&
    /^[0-9a-f]{40}$/.test(v.commit) &&
    dated
    ? (v as ReleasePin)
    : null;
}

/** The canary or preview build this site offers, or null when it has none (or its pin cannot be read). */
export async function fetchCanary(get: (url: string) => Promise<Response> = noStore): Promise<ReleasePin | null> {
  try {
    const response = await get(CANARY_PIN);
    if (!response.ok) return null;
    const pin = validPin(await response.json());
    return pin && channelOf(pin) !== 'stable' ? pin : null;
  } catch {
    return null; // a dev server answers a missing file with the app's HTML
  }
}

let canaryOnce: Promise<ReleasePin | null> | null = null;
/** This site's canary or preview build (fetchCanary), read once per page load. */
export const siteCanary = (): Promise<ReleasePin | null> => (canaryOnce ??= fetchCanary());

/** How the page names a release: "XY Forever 0.1.0", "Canary 2026-11-23 (abc1234)" or "Preview 2026-11-23 (abc1234)". */
export const releaseName = (release: ReleasePin): string => {
  const channel = channelOf(release);
  if (channel === 'preview') return `Preview ${release.date!.slice(0, 10)} (${release.commit!.slice(0, 7)})`;
  if (channel === 'canary') return `Canary ${release.date!.slice(0, 10)} (${release.commit!.slice(0, 7)})`;
  return `XY Forever ${release.version}`;
};

/** The pinned release, or null when this app has none yet (install is then unavailable, and says so). */
export function pinned(value: ReleasePin = pin): ReleasePin | null {
  if (value.schema > 1) throw new Error('release.json is newer than this page reads: update the page');
  return /^[0-9a-f]{64}$/.test(value.sha256) && value.bytes > 0 ? value : null;
}

/** Fetches our os.ldr from this origin and returns it only when its size and SHA-256 equal the pin. */
export async function fetchRelease(
  release: ReleasePin,
  get: (url: string) => Promise<Response> = noStore,
  url = releaseUrl(release),
): Promise<Uint8Array> {
  let response: Response;
  try {
    response = await get(url);
  } catch {
    throw new Error('Could not download XY Forever from this site. Check your connection and try again.');
  }
  if (!response.ok)
    throw new Error(`Could not download XY Forever from this site (HTTP ${response.status}). Try again later.`);
  // a server without the file answers with the app's page (a dev server, a deploy without the release staged)
  if (response.headers.get('content-type')?.startsWith('text/html'))
    throw new Error(`This site has no copy of ${releaseName(release)} to send.`);
  const data = new Uint8Array(await response.arrayBuffer());
  const digest = await sha256Hex(data);
  if (data.length !== release.bytes || digest !== release.sha256) {
    throw new Error(
      `The XY Forever file this site sent is not ${releaseName(release)} (image ${release.image}): its SHA-256 is ${digest.slice(0, 12)}..., ` +
        'not the pinned one. Nothing was copied. Reload the page and try again.',
    );
  }
  return data;
}

/** The last image fetched and checked (or on its way), kept while the page is open. */
let held: { readonly sha256: string; readonly data: Promise<Uint8Array> } | null = null;
let ahead = false;

/** release's os.ldr, checked (fetchRelease): the held one when it is that image, else fetched now. */
export function releaseImage(release: ReleasePin): Promise<Uint8Array> {
  if (held?.sha256 === release.sha256) return held.data;
  const data = fetchRelease(release);
  const mine = (held = { sha256: release.sha256, data });
  data.catch(() => {
    if (held === mine) held = null; // the next ask tries again
  });
  return data;
}

/** Fetches release's os.ldr (about 0.5 MB) before the owner asks for it, so that Send or Update starts at once: one
 * image a page load, none when the browser is set to save data. A failure shows only once the owner asks. */
export function fetchAhead(release: ReleasePin): void {
  const { connection } = navigator as Navigator & { connection?: { saveData?: boolean } };
  if (ahead || connection?.saveData) return;
  ahead = true;
  releaseImage(release).catch(() => {});
}

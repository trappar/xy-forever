// Visitors another site sends here to install XY Forever: ?from=NAME (kept across navigation and reloads:
// app/routing.ts), and where Continue leads them back (app/back.tsx). The link holds only the name; the addresses are
// these alone, never one from the link. Node reads this file with routing.ts: no imports.
interface Site {
  readonly name: string;
  readonly home: string;
}

const SITES: ReadonlyMap<string, Site> = new Map([
  ['open-xy', { name: 'Open-XY', home: 'https://open-xy.com/#connect' }],
  ['open-xy-beta', { name: 'Open-XY', home: 'https://beta.open-xy.com/install#connect' }],
]);

/** The site a ?from value names; undefined for any other value. */
export const siteOf = (from: unknown): Site | undefined => (typeof from === 'string' ? SITES.get(from) : undefined);

// The Device page's "Startup" heading and the names the site shows for firmware: by name and version, never an id.
import { describe, expect, it } from 'vitest';
import type { BaseEntry } from 'xy-forever';
import { startupName, shownEntry, UNNAMED } from '@/manage/startup.ts';

const entry = (over: Partial<BaseEntry>): BaseEntry => ({
  id: 'opxy-121',
  name: 'OP-XY',
  contentList: false,
  kind: 'official',
  source: '',
  version: '1.2.1',
  ...over,
});

describe('startupName', () => {
  it('names the stock entry by name and version, not its id', () => {
    const lib = { entries: [entry({})], saved: { base: 'opxy-121' } };
    expect(startupName(lib)).toBe('OP-XY 1.2.1');
  });
  it('shows a custom name as given', () => {
    const mine = entry({ id: 'my-build', name: 'My build', kind: 'custom', version: 'ab12cd34' });
    expect(startupName({ entries: [entry({}), mine], saved: { base: 'my-build' } })).toBe('My build');
  });
  it('says the menu opens when no default is set', () => {
    expect(startupName({ entries: [entry({})], saved: {} })).toBe('XY Forever menu');
    expect(startupName({ entries: [entry({})], saved: { base: 'gone' } })).toBe('XY Forever menu');
  });
  it('says nothing until the library is read', () => {
    expect(startupName(undefined)).toBe('');
  });
});

describe('shownEntry', () => {
  it('never shows the id the client falls back to as a name', () => {
    const bare = entry({ name: 'opxy-121', kind: '', version: '' });
    expect(shownEntry(bare).name).toBe(UNNAMED);
    expect(shownEntry(entry({})).name).toBe('OP-XY');
  });
});

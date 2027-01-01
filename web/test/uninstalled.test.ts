// After an uninstall the Install page starts over, also one that was open before (src/pages/install.tsx); one that was
// not: e2e/install-sim.e2e.ts.
import { createElement } from 'react';
import { renderToString } from 'react-dom/server';
import { beforeEach, expect, it, vi } from 'vitest';

vi.mock('@/app/back.tsx', () => ({ useFrom: () => null }));
vi.mock('@/app/routing.ts', () => ({ navigatePath: () => {}, sentHere: () => false, simPort: () => null }));
const kept = new Map<string, string>();
vi.stubGlobal('sessionStorage', {
  getItem: (key: string) => kept.get(key) ?? null,
  setItem: (key: string, value: string) => kept.set(key, value),
  removeItem: (key: string) => kept.delete(key),
});
const { uninstalled } = await import('@/link/connection.ts');
const { default: InstallPage } = await import('@/pages/install.tsx');

beforeEach(() => {
  vi.useFakeTimers(); // the page's looks
  return () => void vi.useRealTimers();
});

it('an uninstall takes an Install page that was open back to step 1', () => {
  const open = () => /data-current="(\d)"/.exec(renderToString(createElement(InstallPage)))![1];
  kept.set('xyf.install', JSON.stringify({ copied: true, written: true }));
  expect(open()).toBe('4');
  uninstalled(null); // whether its OS started was not confirmed
  expect(JSON.parse(kept.get('xyf.install')!)).toMatchObject({ copied: false, written: false, devMenu: null });
});

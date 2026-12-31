import { createElement } from 'react';
import { renderToStaticMarkup } from 'react-dom/server';
import { expect, it } from 'vitest';
import { Bar } from '@/components/checklist.tsx';
import { ProgressPanel } from '@/components/kit.tsx';
import { nextSending } from '@/lib/use-sending.ts';

const panels = (fraction: number | null) => [
  renderToStaticMarkup(createElement(Bar, { label: 'Copying', fraction })),
  renderToStaticMarkup(createElement(ProgressPanel, { title: 'Copying', fraction })),
];

it('labels unmeasured work without announcing completion', () => {
  for (const html of panels(null)) {
    expect(html).toContain('role="progressbar"');
    expect(html).toContain('aria-label="Copying"');
    expect(html).toContain('data-state="indeterminate"');
    expect(html).not.toContain('aria-valuenow=');
    expect(html).not.toContain('100%');
    expect(html).toContain('waiting-bar'); // the moving segment, or its still form
  }
});

it("shows the words alone while it is the owner's turn", () => {
  const html = renderToStaticMarkup(createElement(Bar, { label: 'Choose your OP-XY', fraction: undefined }));
  expect(html.replace(/<[^>]*>/g, '')).toBe('Choose your OP-XY');
  expect(html).not.toContain('role="progressbar"');
});

it('keeps a measure, once shown, under one title', () => {
  const half = nextSending(nextSending(null, 'Unpacking', null), 'Unpacking', 0.5);
  expect(half).toEqual({ title: 'Unpacking', fraction: 0.5 });
  expect(nextSending(half, 'Unpacking', null)).toBe(half);
  expect(nextSending(half, 'Unpacking', 0.501)).toBe(half); // the same whole percent
  expect(nextSending(half, 'Checking', null)).toEqual({ title: 'Checking', fraction: null });
});

it.each([
  [0, 0],
  [0.418, 41],
  [1, 100],
  [1.01, 100],
])('shows and announces the same progress for %s', (fraction, pct) => {
  for (const html of panels(fraction)) {
    expect(html).toContain(`aria-valuenow="${pct}"`);
    expect(html).toContain(`>${pct}%<`);
    expect(html).toContain(`translateX(${pct - 100}%)`);
  }
});

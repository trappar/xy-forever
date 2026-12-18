import { createElement } from 'react';
import { renderToStaticMarkup } from 'react-dom/server';
import { expect, it } from 'vitest';
import { Bar } from '../src/components/checklist.tsx';
import { ProgressPanel } from '../src/components/kit.tsx';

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
  }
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

// JSX drops a line break between an element and the text after it: "your <OpXy />" then "starts." on the next
// line reads "your OP-XYstarts.". Such a break needs {' '} at the end of the element's line.
import { readFileSync, readdirSync } from 'node:fs';
import { join } from 'node:path';
import { expect, test } from 'vitest';

const SRC = join(import.meta.dirname, '..', 'src');
/** An element closed at the end of a line (<X />, </x>), then a line that starts with a word. */
const JOINED = /(<[A-Za-z][\w.]*[^<>]*\/>|<\/[A-Za-z][\w.]*>)[ \t]*\n[ \t]*\w/g;

function tsx(dir: string): string[] {
  return readdirSync(dir, { withFileTypes: true }).flatMap((entry) => {
    const path = join(dir, entry.name);
    if (entry.isDirectory()) return entry.name === 'vendor' ? [] : tsx(path);
    return entry.name.endsWith('.tsx') ? [path] : [];
  });
}

test('no element runs into the next line of text', () => {
  const joined = tsx(SRC).flatMap((path) => {
    const source = readFileSync(path, 'utf8');
    return [...source.matchAll(JOINED)].map(
      (m) => `${path.slice(SRC.length + 1)}:${source.slice(0, m.index).split('\n').length}`,
    );
  });
  expect(joined).toEqual([]);
});

// Compare the TypeScript and Python clients on the same JSON fixtures.
import { spawnSync } from 'node:child_process';
import { expect } from 'vitest';
import { PYTHON, REPO } from './simulators.ts';

/** The Python snippet receives one JSON value as 'given' and prints one JSON result. */
export function pythonParity(modules: string) {
  // JSON.stringify escapes embedded newlines. One line gives Python the whole input without waiting for EOF.
  const setup =
    'import json,sys\nfrom xy_forever import ' + modules + '\ngiven = json.loads(sys.stdin.buffer.readline())\n';
  return function python<T>(code: string, input: unknown): T {
    const run = spawnSync(PYTHON, ['-c', setup + code], {
      cwd: REPO,
      input: JSON.stringify(input) + '\n',
      encoding: 'utf8',
      maxBuffer: 1 << 26,
    });
    if (run.error) throw run.error;
    expect(run.status, run.stderr).toBe(0);
    return JSON.parse(run.stdout) as T;
  };
}

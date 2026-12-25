// Open-XY's core on its own (src/open-xy-core.ts): what is one and where it may go, in the words the Python client uses.
import { spawnSync } from 'node:child_process';
import { expect, test } from 'vitest';
import { coreRefusal, readCore } from '../src/open-xy-core.ts';
import { readXymod } from '../src/open-xy-mods.ts';
import { coreXymod, utf8, xymod } from './open-xy-build.ts';
import { PYTHON, REPO } from './simulators.ts';

test('a core and why a file is none, as the Python client says it', () => {
  const core = coreXymod(3, '1.2.0', 100);
  const files = {
    core,
    'no version': coreXymod(1, '', 0, { version: 7 }),
    'cut short': core.slice(0, -16),
    'a mod': xymod('core'),
    'no number': coreXymod(3, '1', 0, { firmware: '3' }),
    'number 0': coreXymod(0),
    'number 65536': coreXymod(65536),
    'another id': coreXymod(3, '1', 0, { id: 'cores' }),
    'not a package': utf8('notes'),
  };
  const said = Object.values(files).map((data) => {
    const read = readCore(data);
    return 'why' in read ? read.why : [read.version, read.firmware];
  });
  expect(said.slice(0, 5)).toEqual([
    ['1.2.0', 3],
    ['', 1],
    'it is damaged (wrong size)',
    "it is a mod, not Open-XY's core",
    'it is damaged (unreadable manifest)',
  ]);
  expect(readXymod(core)).toEqual({ why: "it is Open-XY's core, not a mod" });
  const numbers = [[], [3], [1], [2, 1, 2]];
  const refused = numbers.map((held) => coreRefusal({ firmware: 3 }, held));
  expect(refused[1]).toBeNull();
  expect(refused[3]).toBe('it is for Open-XY firmware 3 and yours is firmware 1 and 2: add the whole Open-XY .zip');
  const code = `import json, sys
from xy_forever import open_xy_core as c
from xy_forever.common import Refused
files, numbers = json.load(sys.stdin)
def said(data):
    try:
        core = c.read(bytes.fromhex(data))
    except Refused as error:
        return str(error)
    return [core.version, core.firmware]
print(json.dumps([[said(f) for f in files], [c.refusal(c.Core(b'', '', 3), n) for n in numbers]]))`;
  const input = JSON.stringify([Object.values(files).map((f) => Buffer.from(f).toString('hex')), numbers]);
  const run = spawnSync(PYTHON, ['-c', code], { cwd: REPO, input, encoding: 'utf8' });
  expect(run.status, run.stderr).toBe(0);
  expect(JSON.parse(run.stdout)).toEqual([said, refused]);
});

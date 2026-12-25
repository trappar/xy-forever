// The published package as another app gets it: `pnpm pack` (prepack builds dist/), the tarball installed with
// npm into a new project outside the repository, then plain tsc on a browser-style file (no Node types) and a Node
// file, and Node importing every published entry, the workspace-only ones (./app, ./test/*) refused. The example page
// (docs/open-xy.mjs) is type-checked against it too, and the one-file browser module (dist/xy-forever.mjs) has to hold the
// public entry, the licence, no import and nothing of Node's.
// node scripts/pack-check.ts [OUT]: OUT keeps the tarball (the publish workflow publishes it); default a temp folder.
import { execFileSync } from 'node:child_process';
import { cpSync, mkdtempSync, readFileSync, readdirSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { gzipSync } from 'node:zlib';

const PKG = resolve(dirname(fileURLToPath(import.meta.url)), '..');
const TSC = join(PKG, 'node_modules', '.bin', 'tsc');
const TYPES = join(PKG, 'node_modules', '@types');
const out = resolve(process.argv[2] ?? mkdtempSync(join(tmpdir(), 'xyf-pack-')));
const app = mkdtempSync(join(tmpdir(), 'xyf-outside-'));
const run = (cmd: string, args: string[], cwd: string): string => {
  try {
    return execFileSync(cmd, args, { cwd, encoding: 'utf-8', stdio: ['ignore', 'pipe', 'inherit'] });
  } catch (error) {
    throw new Error(`${cmd} ${args.join(' ')}:\n${(error as { stdout?: string }).stdout ?? ''}`, { cause: error });
  }
};

try {
  run('pnpm', ['pack', '--pack-destination', out], PKG);
  const tarball = join(
    out,
    readdirSync(out).find((f) => /^xy-forever-.*\.tgz$/.test(f))!,
  );
  const files = run('tar', ['tzf', tarball], out).trim().split('\n').sort();
  const stray = files.filter(
    (f) =>
      !/^package\/(dist\/[\w.-]+\.(js|d\.ts)|dist\/xy-forever\.mjs|docs\/[\w-]+\.(md|mjs)|README\.md|LICENSE|package\.json)$/.test(
        f,
      ),
  );
  if (stray.length)
    throw new Error(`the tarball holds more than the build, docs, README and LICENSE: ${stray.join(', ')}`);
  if (files.some((f) => f.includes('/app.'))) throw new Error('the tarball holds the workspace-only ./app entry');

  writeFileSync(join(app, 'package.json'), '{ "name": "outside", "private": true, "type": "module" }\n');
  run('npm', ['install', '--offline', '--no-audit', '--no-fund', tarball], app);

  const options = { strict: true, noEmit: true, target: 'es2022', skipLibCheck: false };
  const check = (name: string, compilerOptions: object, code: string): void => {
    writeFileSync(join(app, `${name}.ts`), code);
    writeFileSync(
      join(app, `tsconfig.${name}.json`),
      JSON.stringify({ compilerOptions: { ...options, ...compilerOptions }, files: [`${name}.ts`] }),
    );
    run(TSC, ['-p', `tsconfig.${name}.json`], app);
  };
  check(
    'browser',
    { module: 'esnext', moduleResolution: 'bundler', lib: ['es2022', 'dom'], types: [] },
    `import { connectWebSerial, decodeScreen, isXyfError, VERSION } from 'xy-forever';
import type { Client, DeviceInfo } from 'xy-forever';
export async function connect(): Promise<DeviceInfo> {
  const client: Client = await connectWebSerial();
  try { console.log(VERSION, decodeScreen(await client.screenshot()).width); }
  catch (e) { if (!isXyfError(e, 'update_required')) throw e; }
  return client.info;
}
`,
  );
  check(
    'node',
    { module: 'nodenext', moduleResolution: 'nodenext', lib: ['es2022'], types: ['node'], typeRoots: [TYPES] },
    `import { Client, libraryBases, tcpOpener } from 'xy-forever/node';
import { diagStatus } from 'xy-forever/dev';
export async function bases(): Promise<number> {
  const client = await Client.connect(tcpOpener('127.0.0.1:7341'));
  await libraryBases(client);
  return (await diagStatus(client)).length;
}
`,
  );

  const installed = join(app, 'node_modules', 'xy-forever');
  cpSync(join(installed, 'docs', 'open-xy.mjs'), join(app, 'open-xy.mjs'));
  check(
    'example',
    { module: 'esnext', moduleResolution: 'bundler', lib: ['es2022', 'dom'], types: [], allowJs: true },
    `export * from './open-xy.mjs';\n`,
  );

  const single = readFileSync(join(installed, 'dist', 'xy-forever.mjs'), 'utf-8');
  const code = single.replace(/\/\*[^]*?\*\//g, '').replace(/^\s*\/\/.*$/gm, '');
  const outside =
    /^\s*(import\b|export\b.*\bfrom\b).*|\bimport\(.*|\brequire\(.*|\bnode:\w+|\bprocess\.\w+|\bBuffer\./m.exec(code);
  if (outside) throw new Error(`dist/xy-forever.mjs is not one browser file: ${outside[0]}`);
  if (!single.includes(readFileSync(join(installed, 'LICENSE'), 'utf-8').trim()))
    throw new Error('dist/xy-forever.mjs does not hold the licence');

  writeFileSync(
    join(app, 'load.mjs'),
    `const entries = await Promise.all(['xy-forever', 'xy-forever/node', 'xy-forever/dev'].map((e) => import(e)));
for (const hidden of ['xy-forever/app', 'xy-forever/test/relay.ts']) {
  const error = await import(hidden).then(() => null, (e) => e);
  if (error?.code !== 'ERR_PACKAGE_PATH_NOT_EXPORTED') throw new Error(hidden + ' resolves');
}
const names = (module) => Object.keys(module).sort().join();
if (names(await import('./node_modules/xy-forever/dist/xy-forever.mjs')) !== names(entries[0]))
  throw new Error('dist/xy-forever.mjs does not export what the public entry does');
console.log(entries.map((e) => Object.keys(e).length).join(' / ') + ' exports (. / ./node / ./dev)');
`,
  );
  const loaded = run(process.execPath, ['load.mjs'], app).trim();
  const kb = (bytes: number): string => `${Math.round(bytes / 1000)} KB`;
  console.log(`dist/xy-forever.mjs: ${kb(Buffer.byteLength(single))}, ${kb(gzipSync(single).length)} gzipped`);
  console.log(`${tarball}: ${files.length} files; browser and Node types check; Node ${process.version}: ${loaded}`);
} finally {
  rmSync(app, { recursive: true, force: true });
  if (process.argv[2] === undefined) rmSync(out, { recursive: true, force: true });
}

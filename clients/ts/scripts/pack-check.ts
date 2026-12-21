// The published package as another app gets it (#502): `pnpm pack` (prepack builds dist/), the tarball installed with
// npm into a new project outside the repository, then plain tsc on a browser-style file (no Node types) and a Node
// file, and Node importing every published entry, the workspace-only ones (./app, ./test/*) refused.
// node scripts/pack-check.ts [OUT]: OUT keeps the tarball (the publish workflow publishes it); default a temp folder.
import { execFileSync } from 'node:child_process';
import { mkdtempSync, readdirSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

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
    (f) => !/^package\/(dist\/[\w.-]+\.(js|d\.ts)|docs\/[\w-]+\.md|README\.md|LICENSE|package\.json)$/.test(f),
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
    `import { Client, folderSource, tcpOpener } from 'xy-forever/node';
import { diagStatus } from 'xy-forever/dev';
import { pushPackages } from 'xy-forever/experimental';
export async function push(dir: string): Promise<number> {
  const client = await Client.connect(tcpOpener('127.0.0.1:7341'));
  await pushPackages(client, folderSource(dir));
  return (await diagStatus(client)).length;
}
`,
  );

  writeFileSync(
    join(app, 'load.mjs'),
    `const entries = await Promise.all(['xy-forever', 'xy-forever/node', 'xy-forever/dev', 'xy-forever/experimental'].map((e) => import(e)));
for (const hidden of ['xy-forever/app', 'xy-forever/test/relay.ts']) {
  const error = await import(hidden).then(() => null, (e) => e);
  if (error?.code !== 'ERR_PACKAGE_PATH_NOT_EXPORTED') throw new Error(hidden + ' resolves');
}
console.log(entries.map((e) => Object.keys(e).length).join(' / ') + ' exports (. / ./node / ./dev / ./experimental)');
`,
  );
  const loaded = run(process.execPath, ['load.mjs'], app).trim();
  console.log(`${tarball}: ${files.length} files; browser and Node types check; Node ${process.version}: ${loaded}`);
} finally {
  rmSync(app, { recursive: true, force: true });
  if (process.argv[2] === undefined) rmSync(out, { recursive: true, force: true });
}

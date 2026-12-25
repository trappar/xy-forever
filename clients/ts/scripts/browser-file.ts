// dist/xy-forever.mjs: the public entry as one browser module, for a page without a bundler to carry as a file of its
// own. Readable (not minified), without imports, its version and the licence at its top. `pnpm build` runs this after tsc.
import { readFileSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { build } from 'vite';

const PKG = resolve(dirname(fileURLToPath(import.meta.url)), '..');
const { version, homepage } = JSON.parse(readFileSync(join(PKG, 'package.json'), 'utf-8')) as Record<string, string>;
const licence = readFileSync(join(PKG, '..', '..', 'LICENSE'), 'utf-8').trim();

await build({
  root: PKG,
  configFile: false,
  logLevel: 'warn',
  build: {
    outDir: 'dist',
    emptyOutDir: false,
    target: 'es2022',
    minify: false,
    lib: { entry: 'src/index.ts', formats: ['es'], fileName: () => 'xy-forever.mjs' },
    rolldownOptions: { output: { banner: `/*!\nxy-forever ${version}, ${homepage}\n\n${licence}\n*/` } },
  },
});

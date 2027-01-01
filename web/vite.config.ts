// pnpm run dev: the app on http://127.0.0.1:5173/. The client library (a workspace package) is used from its
// TypeScript source; xyfRelay lets ?sim=PORT reach the simulator over a WebSocket. appType 'spa':
// every path without a file serves index.html in dev and preview (the router's paths, src/app/routing.ts).
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { defineConfig } from 'vite';
import react from '@vitejs/plugin-react';
import tailwindcss from '@tailwindcss/vite';
import type { Plugin, Rolldown } from 'vite';
import { xyfRelay } from 'xy-forever/test/relay.ts';

export const alias = [{ find: /^@\//, replacement: fileURLToPath(new URL('./src/', import.meta.url)) }];

/** The page a path shows first (src/app/routing.ts): Manage opens on Device, and any Manage page on Home until the
 * OP-XY answers (pages/manage.tsx). manage/content, an old address, leads on to Sound packs. */
const pagesOf = (path: string): string[] => {
  const [top, page] = path.split('/');
  if (top !== 'manage') return [top || 'home'];
  return ['manage', page === 'content' ? 'sound-packs' : (page ?? 'device'), 'home'];
};

/** html with preload links for path's own code, styles and the fonts: the browser then fetches them beside the first
 * bundle, where it would learn of them only by running it. */
function preloaded(html: string, path: string, bundle: Rolldown.OutputBundle): string {
  const outputs = Object.values(bundle);
  const chunks = outputs.filter((o) => o.type === 'chunk');
  const links = new Set<string>();
  const add = (link: string, file: string): void => {
    if (!html.includes(`/${file}"`)) links.add(`    <link ${link} href="/${file}">\n`);
  };
  const seen = new Set<string>();
  const visit = (chunk: Rolldown.OutputChunk): void => {
    if (seen.has(chunk.fileName)) return;
    seen.add(chunk.fileName);
    add('rel="modulepreload" crossorigin', chunk.fileName);
    for (const css of chunk.viteMetadata?.importedCss ?? []) add('rel="preload" as="style" crossorigin', css);
    for (const file of chunk.imports) visit(chunks.find((c) => c.fileName === file)!);
  };
  for (const module of ['app/shell', ...pagesOf(path).map((page) => `pages/${page}`)]) {
    const chunk = chunks.find((c) => c.facadeModuleId?.endsWith(`/src/${module}.tsx`));
    if (!chunk) throw new Error(`The web build has no chunk for src/${module}.tsx (the page of /${path}).`);
    visit(chunk);
  }
  for (const { fileName } of outputs)
    if (fileName.endsWith('.woff2')) add('rel="preload" as="font" type="font/woff2" crossorigin', fileName);
  return html.replace('  </head>', `${[...links].join('')}  </head>`);
}

// Copy the rewritten HTML for static routes and as 404.html, each with its page's preloads, and keep the notices with
// the published files.
const staticSite: Plugin = {
  name: 'xyf-static-site',
  apply: 'build',
  generateBundle: {
    order: 'post',
    async handler(_options, bundle) {
      const index = bundle['index.html'];
      if (index?.type !== 'asset') throw new Error('The web build did not produce index.html.');
      // The router's paths, read at build time by Node itself (the config bundle would follow its lazy pages).
      const routing = new URL('./src/app/routing.ts', import.meta.url).href;
      const { staticPaths } = (await import(/* @vite-ignore */ routing)) as typeof import('./src/app/routing.ts');
      const html = String(index.source);
      for (const path of staticPaths())
        this.emitFile({ type: 'asset', fileName: `${path}/index.html`, source: preloaded(html, path, bundle) });
      // the app for every other address too, served with status 404: the router shows its Page not found
      this.emitFile({ type: 'asset', fileName: '404.html', source: html });
      index.source = preloaded(html, '', bundle);
      const notices = [
        '../LICENSE',
        'src/vendor/open-xy/LICENSE',
        'src/vendor/open-xy/ferret.LICENSE',
        '../third_party/tiny-json/LICENSE',
      ].map((path) => readFileSync(new URL(path, import.meta.url), 'utf8').trim());
      this.emitFile({ type: 'asset', fileName: 'LICENSES.txt', source: notices.join('\n\n') + '\n' });
    },
  },
};

export default defineConfig({
  appType: 'spa',
  server: {
    host: '127.0.0.1',
  },
  resolve: { alias },
  plugins: [react(), tailwindcss(), xyfRelay(), staticSite],
});

// pnpm run dev: the app on http://127.0.0.1:5173/. The client library (a workspace package) is used from its
// TypeScript source; xyfRelay lets ?sim=PORT reach the simulator over a WebSocket. appType 'spa':
// every path without a file serves index.html in dev and preview (the router's paths, src/routing.ts).
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { defineConfig } from 'vite';
import react from '@vitejs/plugin-react';
import tailwindcss from '@tailwindcss/vite';
import type { Plugin } from 'vite';
import { xyfRelay } from 'xy-forever/test/relay.ts';

export const alias = [{ find: /^@\//, replacement: fileURLToPath(new URL('./src/', import.meta.url)) }];

// Copy the rewritten HTML for static routes and as 404.html, and keep the notices with the published files.
const staticSite: Plugin = {
  name: 'xyf-static-site',
  apply: 'build',
  generateBundle: {
    order: 'post',
    async handler(_options, bundle) {
      const index = bundle['index.html'];
      if (index?.type !== 'asset') throw new Error('The web build did not produce index.html.');
      // The router's paths, read at build time by Node itself (the config bundle would follow its lazy pages).
      const routing = new URL('./src/routing.ts', import.meta.url).href;
      const { staticPaths } = (await import(/* @vite-ignore */ routing)) as typeof import('./src/routing.ts');
      for (const path of staticPaths())
        this.emitFile({ type: 'asset', fileName: `${path}/index.html`, source: index.source });
      // the app for every other address too, served with status 404: the router shows its Page not found
      this.emitFile({ type: 'asset', fileName: '404.html', source: index.source });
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
    proxy: {
      // Give local browsers same-origin URLs for the live kit and its release's builder (src/kit/source.ts).
      '^/kit\\.json\\.gz(?:\\?|$)': { target: 'https://open-xy.com', changeOrigin: true },
      '^/sdk/': { target: 'https://open-xy.com', changeOrigin: true },
    },
  },
  resolve: { alias },
  plugins: [react(), tailwindcss(), xyfRelay(), staticSite],
});

import { build } from 'esbuild';
import { cp, rm } from 'node:fs/promises';

await rm('dist', { recursive: true, force: true });
await build({
  entryPoints: ['preview/main.js'],
  bundle: true,
  minify: true,
  format: 'esm',
  outfile: 'dist/bundle.js'
});

for (const path of ['index.html', 'scene.css', 'ridge.css', 'credits.html', 'guide.html', 'guide.css', 'assets']) {
  await cp('preview/' + path, 'dist/' + path, { recursive: true });
}
await cp('node_modules/three/LICENSE', 'dist/three-LICENSE.txt');

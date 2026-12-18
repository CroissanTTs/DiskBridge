import { build } from 'esbuild'
import { Resvg } from '@resvg/resvg-js'
import { targets } from './runtime.mjs'
import { readFile, writeFile, mkdir, copyFile } from 'node:fs/promises'
import { resolve, join } from 'node:path'
const target = resolve('build/app')
await mkdir(target, { recursive: true })
const pkg = JSON.parse(await readFile('package.json', 'utf8'))
const trayIcon = new Resvg(await readFile('assets/status.svg')).render().asPng().toString('base64')
const flags = {
  bundle: true,
  charset: 'utf8',
  legalComments: 'eof',
  logLevel: 'warning',
  minify: true,
  define: {
    __TRAY_ICON__: JSON.stringify(trayIcon),
    __RESTIC_MAC__: JSON.stringify(targets[0].restic),
    __RESTIC_WIN__: JSON.stringify(targets[1].restic),
    'process.env.NODE_ENV': '"production"',
    __VERSION__: JSON.stringify(pkg.version),
  },
  metafile: true,
}
const reports = await Promise.all([
  build({
    ...flags,
    target: 'node24',
    platform: 'node',
    external: ['electron'],
    entryPoints: ['src/desktop/main.ts', 'src/desktop/preload.ts'],
    outdir: target,
    outExtension: { '.js': '.cjs' },
    format: 'cjs',
  }),
  build({
    ...flags,
    target: 'chrome140',
    platform: 'browser',
    entryPoints: ['src/ui/index.tsx'],
    outfile: join(target, 'ui.js'),
    jsx: 'automatic',
    format: 'iife',
  }),
])
await writeFile(
  'build/modules.json',
  JSON.stringify(
    [
      ...new Set(
        reports.flatMap(r =>
          Object.keys(r.metafile.inputs)
            .map(p => p.match(/node_modules\/((?:@[^/]+\/)?[^/]+)/)?.[1])
            .filter(Boolean),
        ),
      ),
    ].sort(),
  ),
)
await copyFile('src/ui/index.html', join(target, 'index.html'))
await writeFile(
  join(target, 'package.json'),
  JSON.stringify({ name: pkg.name, productName: pkg.productName, version: pkg.version, main: 'main.cjs' }),
)
console.log('已构建 DiskBridge ' + pkg.version)

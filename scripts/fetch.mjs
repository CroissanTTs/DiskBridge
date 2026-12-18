import { targets, ensure, cache, zipName } from './runtime.mjs'
import { execFileSync } from 'node:child_process'
import { existsSync } from 'node:fs'
import { join } from 'node:path'
if (process.platform !== 'darwin') throw new Error('此交叉打包流程需在 macOS 上执行')
for (const t of targets) await ensure(t, true)
const dev = join(cache, 'electron')
if (!existsSync(join(dev, 'Electron.app/Contents/MacOS/Electron'))) {
  execFileSync('/usr/bin/ditto', ['-x', '-k', join(cache, zipName(targets[0])), dev])
}

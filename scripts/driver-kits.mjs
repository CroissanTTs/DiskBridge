// Prepare upstream downloads for offline testing. Does not execute them.
import { constants } from 'node:fs'
import { copyFile, mkdir, writeFile } from 'node:fs/promises'
import { join } from 'node:path'
import { drivers, checkPayload } from '../src/core/packages.ts'
const folder = '可选驱动',
  lines = []
await mkdir(folder, { recursive: true })
for (const [id, item] of Object.entries(drivers)) {
  const source = join('.runtime', 'drivers', item.name),
    dest = join(folder, item.name)
  const check = await checkPayload(source, id)
  await copyFile(source, dest, constants.COPYFILE_EXCL).catch(e => {
    if (e.code !== 'EEXIST') throw e
  })
  await checkPayload(dest, id)
  lines.push(check.sha256 + '  ' + item.name)
  console.log('PASS', item.name, check.sha256)
}
await writeFile(join(folder, 'SHA256SUMS.txt'), lines.join('\n') + '\n')

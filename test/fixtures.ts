import { mkdtemp, mkdir, writeFile, rm, realpath } from 'node:fs/promises'
import { join } from 'node:path'
import { tmpdir } from 'node:os'
import type { TestContext } from 'node:test'

export async function fixture(t: TestContext) {
  const root = await mkdtemp(join(await realpath(tmpdir()), 'db-test-'))
  t.after(async () => {
    await rm(root, { force: true, recursive: true, maxRetries: 5 })
  })
  const src = join(root, '家庭 影像')
  const target = join(root, '保存处')
  await mkdir(join(src, '相片', '空目录'), { recursive: true })
  await mkdir(target)
  await writeFile(join(src, '相片', '北海 🎞.jpg'), Buffer.from([0, 1, 2, 3, 4, 255]))
  await writeFile(join(src, '.hidden'), '')
  await writeFile(join(src, '相片', '北海.xmp'), 'OK')
  return { root, src, target, photo: join(src, '相片', '北海 🎞.jpg') }
}

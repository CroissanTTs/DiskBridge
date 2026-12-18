// Produce only synthetic samples. Reopen the ZIP from disk, check the
// manifest, decrypt and restore, then make both legs of the trial.
import { test } from 'node:test'
import { execFileSync } from 'node:child_process'
import { createHash } from 'node:crypto'
import { constants } from 'node:fs'
import { mkdir, readFile, readdir, copyFile, writeFile, stat } from 'node:fs/promises'
import { join, resolve } from 'node:path'
import assert from 'node:assert/strict'
import { fixture } from './fixtures.ts'
import { auditVersion, checkVault, restore, versions } from '../src/core/vault.ts'
import { scan, compare } from '../src/core/inventory.ts'
import { loadInventory } from '../src/core/transfer.ts'
import { replyTrial, verifyTrial } from '../src/core/trial.ts'
import { buildHandoff } from '../scripts/handoff.ts'

test('无硬盘演练包解压后可独立复核、解密、完整恢复和回写，包含空目录与中文文件', async t => {
  const { root, target } = await fixture(t)
  const binary = resolve('.runtime/restic')
  const zip = await buildHandoff(root, binary)
  execFileSync('python3', ['-B', '-m', 'zipfile', '-e', zip, target])
  const kit = join(target, 'DiskBridge-Trial')
  const trial = join(kit, '去程样本'),
    data = join(trial, 'data')
  const password = 'DiskBridge-demo-2026'
  const v = { repo: join(kit, '示例备份库'), binary, password }
  assert.ok((await readFile(join(kit, '操作说明.txt'), 'utf8')).includes(password))
  assert.ok((await stat(join(data, '相片 2026', '空文件夹'))).isDirectory())
  assert.equal((await readdir(join(data, '相片 2026'))).length, 2051)
  const inv = await loadInventory(join(trial, '清单.json'))
  assert.equal(compare(inv, await scan(data)).count, 0)
  assert.deepEqual(await checkVault(v), { versions: 1, unpublished: 0 })
  const ver = await versions(v)
  assert.equal(ver[0].files, 2054)
  assert.equal((await auditVersion(v, ver[0].id, data)).changes.count, 0)
  const restored = await restore(v, ver[0].id, root)
  assert.equal(compare(inv, await scan(restored.output)).count, 0)
  assert.equal((await replyTrial(trial)).counts.files, 2053)
  const result = await verifyTrial(trial)
  assert.equal(result.differentSystems, false)
  assert.deepEqual(result.total, { files: 4107, dirs: 8, bytes: 14837954 })
  if (process.env.DB_PUBLISH_HANDOFF === '1') {
    const dist = resolve('跨电脑演练')
    await mkdir(dist, { recursive: true })
    const name = 'DiskBridge-Trial.zip'
    const file = join(dist, name)
    const digest = createHash('sha256')
      .update(await readFile(zip))
      .digest('hex')
    await copyFile(zip, file, constants.COPYFILE_EXCL)
    assert.equal(
      createHash('sha256')
        .update(await readFile(file))
        .digest('hex'),
      digest,
    )
    await writeFile(join(dist, 'SHA256SUMS.txt'), digest + '  ' + name + '\n', { flag: 'wx' })
    console.log('核对后导出', file, digest)
  }
})

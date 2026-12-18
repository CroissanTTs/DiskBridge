import test from 'node:test'
import assert from 'node:assert/strict'
import { join, resolve } from 'node:path'
import { writeFile, mkdir, readFile, unlink, readdir, stat, utimes } from 'node:fs/promises'
import { randomBytes } from 'node:crypto'
import { fixture } from './fixtures.ts'
import { scan, compare } from '../src/core/inventory.ts'
import { loadInventory } from '../src/core/transfer.ts'
import { runJob } from '../src/core/jobs.ts'
import { backup, createVault, recoverFiles } from '../src/core/vault.ts'
const binary = resolve('.runtime', process.platform === 'win32' ? 'restic.exe' : 'restic')
test('按历史版本只找回缺失、内容改变或类型变化的普通文件，不覆盖或删除当前内容', async t => {
  const { photo, root, src, target } = await fixture(t)
  const password = randomBytes(24).toString('hex')
  const label = '[旅行]-2025.txt'
  await writeFile(join(src, label), '原始文字')
  const c = { repo: await createVault(target, password, binary), password, binary }
  await utimes(photo, 1700000000.123456, 1700000000.123456)
  const mtime = (await stat(photo, { bigint: true })).mtimeNs
  const r = await backup(c, src)
  await writeFile(join(src, '新增.txt'), '新增')
  const before = await readdir(target)
  const no = await recoverFiles(c, r.id, src, target)
  assert.equal(no.counts.files, 0)
  assert.equal(no.output, undefined)
  assert.deepEqual(await readdir(target), before)
  await assert.rejects(recoverFiles(c, r.id, src, src), /当前|原件/)
  await assert.rejects(recoverFiles(c, r.id, src, c.repo), /仓库/)
  await writeFile(photo, Buffer.from([0, 1, 3, 3, 4, 255]))
  await unlink(join(src, '.hidden'))
  await unlink(join(src, label))
  await mkdir(join(src, label))
  const changed = await scan(src)
  const result = await runJob(
    { kind: 'recover', version: r.id, src, aux: c.repo, password, dst: target },
    { binary, tempRoot: root },
  )
  assert.ok(result.output)
  assert.deepEqual(result.counts, { files: 3, dirs: 1, bytes: 18 })
  assert.equal(await readFile(join(result.output, label), 'utf8'), '原始文字')
  assert.deepEqual(
    await readFile(join(result.output, '相片', '北海 🎞.jpg')),
    Buffer.from([0, 1, 2, 3, 4, 255]),
  )
  const after = (await stat(join(result.output, '相片', '北海 🎞.jpg'), { bigint: true })).mtimeNs
  assert.ok(Math.abs(Number(after - mtime)) <= 1500, String(after - mtime) + ' ns')
  assert.equal((await stat(join(result.output, '.hidden'))).size, 0)
  assert.equal(compare(changed, await scan(src), true).count, 0)
  const verified = await loadInventory(join(result.output, '..', '清单.json'))
  assert.equal(compare(verified, await scan(result.output)).count, 0)
  assert.deepEqual(Object.keys(verified.entries).sort(), ['相片', '相片/北海 🎞.jpg', '.hidden', label].sort())
  assert.equal(result.digest, verified.digest)
  assert.equal(result.state, 'ok')
})
test('恢复途中取消或检测到写回不一致时，保留原件和未完成标记', async t => {
  const { target, src, photo } = await fixture(t)
  await writeFile(photo, randomBytes(3 * 1024 * 1024))
  const password = randomBytes(24).toString('hex')
  const c = { repo: await createVault(target, password, binary), password, binary }
  const version = await backup(c, src)
  await writeFile(photo, 'current')
  const ctrl = new AbortController()
  await assert.rejects(
    recoverFiles(c, version.id, src, target, {
      signal: ctrl.signal,
      progress: p => {
        if (p.stage === '回读仓库并找回差异文件' && p.bytes > 4096) ctrl.abort()
      },
    }),
    /abort|取消/i,
  )
  assert.equal(await readFile(photo, 'utf8'), 'current')
  const dir = (await readdir(target)).find(s => s.startsWith('盘桥找回'))!
  assert.ok((await stat(join(target, dir, '未完成.txt'))).isFile())
  await assert.rejects(stat(join(target, dir, '清单.json')))
})

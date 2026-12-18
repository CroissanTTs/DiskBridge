import { test } from 'node:test'
import assert from 'node:assert/strict'
import { existsSync } from 'node:fs'
import { writeFile, readFile, rm, readdir, chmod, open, utimes, stat } from 'node:fs/promises'
import { randomBytes } from 'node:crypto'
import { join, resolve } from 'node:path'
import { scan, compare } from '../src/core/inventory.ts'
import { fixture } from './fixtures.ts'
async function api() {
  assert.ok(existsSync('src/core/vault.ts'), '版本备份尚未实现')
  return import('../src/core/vault.ts')
}
const binary = resolve('.runtime', process.platform === 'win32' ? 'restic.exe' : 'restic')
const password = randomBytes(25).toString('base64')
test('独立加密仓库，多版本对比，正确恢复损坏前的内容到新位置', async t => {
  const { src, target, photo, root } = await fixture(t)
  const m = await api()
  const repo = await m.createVault(target, password, binary)
  const cfg = { repo, password, binary }
  await utimes(photo, 1700000000.123456, 1700000000.123456)
  const mtime = (await stat(photo, { bigint: true })).mtimeNs
  const first = await scan(src)
  const original = await m.backup(cfg, src)
  assert.equal(original.counts.files, 3)
  await writeFile(photo, Buffer.from([0, 1, 2, 3, 4, 254]))
  await rm(join(src, '.hidden'))
  const second = await m.backup(cfg, src)
  assert.notEqual(second.id, original.id)
  const versions = await m.versions(cfg)
  assert.equal(versions.length, 2)
  assert.equal(versions[0].id, second.id)
  const differences = await m.auditVersion(cfg, original.id, src)
  assert.equal(differences.changes.count, 2)
  assert.deepEqual(differences.changes.items.map(i => i.code).sort(), ['changed', 'missing'])
  assert.equal((await m.auditVersion(cfg, second.id, src)).changes.count, 0)
  const out = await m.restore(cfg, original.id, root + '/保存处')
  assert.equal(compare(first, await scan(out.output)).count, 0)
  const after = (await stat(join(out.output, '相片', '北海 🎞.jpg'), { bigint: true })).mtimeNs
  assert.ok(Math.abs(Number(after - mtime)) <= 1500, String(after - mtime) + ' ns')
  assert.equal(compare(first, await scan(src)).count, 2)
  await m.checkVault(cfg)
  const marker = await readFile(join(repo, 'diskbridge.json'), 'utf8')
  assert.ok(!marker.includes(password) && !marker.includes('家庭'))
  await assert.rejects(m.versions({ ...cfg, password: 'wrongpass!' }), /密码/)
  await assert.rejects(m.restore(cfg, 'latest', target), /版本/)
})
test('库内与来源目录不能重叠，短密码拒绝，取消后不发布版本', async t => {
  const { root, target, src } = await fixture(t)
  const m = await api()
  await assert.rejects(m.createVault(target, '123', binary), /密码/)
  assert.equal((await readdir(target)).length, 0)
  const repo = await m.createVault(target, password, binary)
  const cfg = { repo, password, binary }
  await assert.rejects(m.backup(cfg, root), /包含|相同/)
  await assert.rejects(m.backup({ ...cfg, repo: target }, src), /仓库/)
  const a = new AbortController()
  await assert.rejects(
    m.backup(cfg, src, {
      signal: a.signal,
      progress: p => {
        if (p.stage === '回读备份') a.abort()
      },
    }),
    /abort|取消/i,
  )
  assert.deepEqual(await m.versions(cfg), [])
})
test('模拟加密数据包翻转一位，全量检查必须失败', async t => {
  const { src, target } = await fixture(t)
  const m = await api()
  const repo = await m.createVault(target, password, binary)
  const cfg = { repo, password, binary }
  await m.backup(cfg, src)
  const packs = (await readdir(join(repo, 'data'), { recursive: true, withFileTypes: true })).filter(p =>
    p.isFile(),
  )
  assert.ok(packs.length > 0)
  const file = join(packs[0].parentPath, packs[0].name)
  await chmod(file, 0o600)
  const fh = await open(file, 'r+')
  try {
    const buf = Buffer.alloc(1)
    await fh.read(buf, 0, 1, 1)
    buf[0] ^= 1
    await fh.write(buf, 0, 1, 1)
  } finally {
    await fh.close()
  }
  await assert.rejects(m.checkVault(cfg), /仓库|失败|错误/)
})

test('空仓库和有未发布快照的仓库都不能显示全面通过', async t => {
  const { src, target, root } = await fixture(t)
  const m = await api()
  const { runJob } = await import('../src/core/jobs.ts')
  const repo = await m.createVault(target, password, binary)
  const cfg = { repo, password, binary }
  const check = () => runJob({ kind: 'check', aux: repo, password }, { tempRoot: root, binary })
  const empty = await check()
  assert.equal(empty.state, 'attention')
  assert.match(empty.message, /没有|尚无/)
  const saved = await m.backup(cfg, src)
  const controller = new AbortController()
  await assert.rejects(
    m.backup(cfg, src, {
      signal: controller.signal,
      progress: p => {
        if (p.stage === '加密保存核验清单') controller.abort()
      },
    }),
    /abort|取消/i,
  )
  const versions = await m.versions(cfg)
  assert.deepEqual(
    versions.map(v => v.id),
    [saved.id],
  )
  const partial = await check()
  assert.equal(partial.state, 'attention')
  assert.match(partial.message, /未发布|未完成/)
})

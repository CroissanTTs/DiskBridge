import { test } from 'node:test'
import assert from 'node:assert/strict'
import { join } from 'node:path'
import { readFile, readdir, writeFile, symlink, stat, rename, open, utimes } from 'node:fs/promises'
import { execFileSync } from 'node:child_process'
import { fixture } from './fixtures.ts'
import { makeTrial, replyTrial, verifyTrial } from '../src/core/trial.ts'
import { loadInventory } from '../src/core/transfer.ts'
import { compare, scan } from '../src/core/inventory.ts'
test('往返测试只在新目录写入，独立 Python 基准验证 2054 文件及回写后的改名和删除', async t => {
  const { root, target } = await fixture(t)
  const source = join(root, '独立基准')
  execFileSync('python3', ['-B', 'test/reference/make_test_set.py', source])
  await writeFile(join(target, '已有文件.txt'), '原件')
  const a = await makeTrial(target, false)
  assert.equal(a.counts.files, 2054)
  assert.equal(a.counts.dirs, 4)
  assert.equal(a.counts.bytes, 7418977)
  const before = await loadInventory(join(source, 'before.json'))
  assert.equal(compare(before, await scan(join(a.output, 'data'))).count, 0)
  await assert.rejects(verifyTrial(a.output), /回程/)
  const b = await replyTrial(a.output)
  assert.equal(b.counts.files, 2053)
  const after = await loadInventory(join(source, 'after.json'))
  assert.equal(compare(after, await scan(join(b.output, 'data'))).count, 0)
  assert.equal(compare(before, await scan(join(a.output, 'data'))).count, 0)
  assert.equal(await readFile(join(target, '已有文件.txt'), 'utf8'), '原件')
  const r = await verifyTrial(a.output)
  assert.equal(r.total.files, 4107)
  assert.equal(r.differentSystems, false)
  await assert.rejects(replyTrial(a.output), /已有回程/)
  const damaged = join(b.output, 'data', '文档', '改名后.txt')
  await writeFile(damaged, 'wrong bytes')
  await assert.rejects(verifyTrial(a.output), /改名后|不一致|差异/)
})
test('无效目录或伪造测试标记不触发写入，取消保留未完成标记', async t => {
  const { src, target } = await fixture(t)
  const before = await readdir(src)
  await assert.rejects(replyTrial(src), /请选择|测试|验收/)
  assert.deepEqual(await readdir(src), before)
  const stop = new AbortController()
  await assert.rejects(
    makeTrial(target, false, {
      signal: stop.signal,
      progress: p => {
        if (p.files > 3) stop.abort()
      },
    }),
    /abort|取消/i,
  )
  const path = join(target, (await readdir(target))[0])
  assert.ok((await stat(join(path, '未完成.txt'))).isFile())
  await assert.rejects(replyTrial(path))
  assert.equal(
    (await readdir(path)).some(x => x.startsWith('盘桥回程')),
    false,
  )
})
test('修改或替换去程中的文件会在回写前被拒绝，不跟随链接', async t => {
  const { src, target } = await fixture(t)
  const a = await makeTrial(target, false)
  await writeFile(join(a.output, 'data', '保留原件.txt'), 'x')
  await assert.rejects(replyTrial(a.output), /保留原件|不一致|差异/)
  await rename(join(a.output, 'data'), join(a.output, '备份'))
  await symlink(src, join(a.output, 'data'), 'dir')
  await assert.rejects(replyTrial(a.output), /链接|验收/)
  assert.equal(
    (await readdir(a.output)).some(x => x.startsWith('盘桥回程')),
    false,
  )
})

test('关闭写句柄后才确定时间戳时能继续验收，换文件或改写同长度字节时仍会停止', async t => {
  const { target } = await fixture(t)
  const path = join(target, '报告 📷.txt'),
    data = Buffer.from('原样')
  const f = await open(path, 'wx', 0o600)
  await f.writeFile(data)
  await f.sync()
  const during = await f.stat({ bigint: true })
  await f.close()
  await utimes(path, new Date(10000), new Date(20000))
  const { closedSampleStamp } = await import('../src/core/trial.ts')
  const { stamp } = await import('../src/core/inventory.ts')
  const after = await stat(path, { bigint: true })
  assert.notEqual(stamp(during), stamp(after))
  assert.equal(await closedSampleStamp(path, during, data), stamp(after))
  await writeFile(path, '改变')
  await assert.rejects(closedSampleStamp(path, during, data), /变化|替换/)
  await rename(path, join(target, '移走'))
  await writeFile(path, data)
  await assert.rejects(closedSampleStamp(path, during, data), /变化|替换/)
})

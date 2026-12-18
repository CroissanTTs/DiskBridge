import { test } from 'node:test'
import assert from 'node:assert/strict'
import { existsSync } from 'node:fs'
import { writeFile, readFile, readdir, rename, mkdir, stat, symlink, utimes } from 'node:fs/promises'
import { join } from 'node:path'
import { fixture } from './fixtures.ts'
import { scan, compare } from '../src/core/inventory.ts'
async function api() {
  assert.ok(existsSync('src/core/transfer.ts'), '保护性复制尚未实现')
  return import('../src/core/transfer.ts')
}
test('只复制到新目录，多次复制不覆盖，清单可复核', async t => {
  const { src, target } = await fixture(t)
  const { protectedCopy, loadInventory } = await api()
  const before = await scan(src)
  const a = await protectedCopy(src, target)
  const b = await protectedCopy(src, target)
  assert.notEqual(a.output, b.output)
  assert.equal(compare(before, await scan(a.output)).count, 0)
  assert.equal(compare(before, await loadInventory(a.manifest)).count, 0)
  assert.equal(compare(before, await scan(src), true).count, 0)
  assert.equal((await readdir(a.directory)).length, 2)
})
test('取消后留下未完成提示，不生成成功标志，原件不变', async t => {
  const { src, target } = await fixture(t)
  const { protectedCopy } = await api()
  const before = await scan(src)
  const controller = new AbortController()
  await assert.rejects(
    protectedCopy(src, target, {
      signal: controller.signal,
      progress: p => {
        if (p.stage === '复制到新目录' && p.files) controller.abort()
      },
    }),
    /取消|aborted/,
  )
  const [dir] = await readdir(target)
  assert.ok(dir)
  assert.ok(existsSync(join(target, dir, '未完成.txt')))
  assert.ok(!existsSync(join(target, dir, '清单.json')))
  assert.equal(compare(before, await scan(src), true).count, 0)
})
test('复制后目标数据被改不能报告通过', async t => {
  const { src, target } = await fixture(t)
  const { protectedCopy } = await api()
  let touched = false
  await assert.rejects(
    protectedCopy(src, target, {
      progress: async p => {
        if (p.stage === '回读副本' && !touched) {
          touched = true
          const [dir] = await readdir(target)
          await writeFile(join(target, dir, 'data', '.hidden'), 'damaged')
        }
      },
    }),
    /不一致|变化|异常/,
  )
  assert.ok(touched)
})
test('源文件在复制中改变时中止，拒绝不一致备份', async t => {
  const { src, target, photo } = await fixture(t)
  const { protectedCopy } = await api()
  let touched = false
  await assert.rejects(
    protectedCopy(src, target, {
      progress: async p => {
        if (p.stage === '复制到新目录' && !touched) {
          touched = true
          await writeFile(photo, 'replaced')
        }
      },
    }),
    /变化|不一致/,
  )
  assert.ok(touched)
})
test('拒绝相同、相互包含的目录，拒绝覆盖清单', async t => {
  const { src, target } = await fixture(t)
  const { protectedCopy, saveInventory } = await api()
  await assert.rejects(protectedCopy(src, src), /相同/)
  await assert.rejects(protectedCopy(src, join(src, '相片')), /包含/)
  await assert.rejects(saveInventory(src, join(src, '相片', 'old.json')), /外/)
  const saved = join(target, 'old.json')
  await saveInventory(src, saved)
  const a = await readFile(saved)
  await assert.rejects(saveInventory(src, saved), /存在|EEXIST/)
  assert.ok((await readFile(saved)).equals(a))
})
test('同一卷识别与根目录替换保护', async t => {
  const { src, target } = await fixture(t)
  const { anchor, sameVolume } = await api()
  const check = await anchor(target)
  assert.equal(await sameVolume(src, target), true)
  await rename(target, target + '旧')
  await mkdir(target)
  await assert.rejects(check(), /已变化|已更换/)
})
test('拒绝投递到指向源文件的符号链接，位置未写入', async t => {
  if (process.platform === 'win32') return t.skip()
  const { src, target } = await fixture(t)
  const { protectedCopy } = await api()
  await symlink(src, join(target, 'shortcut'))
  await assert.rejects(protectedCopy(src, join(target, 'shortcut')), /链接/)
  assert.equal((await stat(src)).isDirectory(), true)
})
test('发现不可移植名称先停止，不从用户目录自动删除文件', async t => {
  if (process.platform === 'win32') return t.skip()
  const { src, target } = await fixture(t)
  const { protectedCopy } = await api()
  await writeFile(join(src, 'NUL.txt'), 'xyz')
  await assert.rejects(protectedCopy(src, target), /名称/)
  assert.deepEqual(await readdir(target), [])
  assert.equal(await readFile(join(src, 'NUL.txt'), 'utf8'), 'xyz')
})

test('可用空间不足时在创建输出文件前停止', async t => {
  const { target } = await fixture(t)
  const { spaceFor } = await import('../src/core/transfer.ts')
  await assert.rejects(spaceFor(target, Number.MAX_SAFE_INTEGER), /空间不足/)
})

test('复制保留亚毫秒修改时间，避免把相片时间截断到毫秒', async t => {
  const { src, target, photo } = await fixture(t)
  const { protectedCopy } = await api()
  await utimes(photo, 1700000000.123456, 1700000000.123456)
  const before = (await stat(photo, { bigint: true })).mtimeNs
  if (before % 1000000n === 0n) return t.skip('当前卷未保留亚毫秒时间')
  const { output } = await protectedCopy(src, target)
  const after = (await stat(join(output, '相片', '北海 🎞.jpg'), { bigint: true })).mtimeNs
  assert.ok(Math.abs(Number(after - before)) <= 1500, String(after - before) + ' ns')
})

test('1970 年之前的时间不传负秒数给 utimes，避免被解释为当前时间', async () => {
  const { fileTime } = await api()
  const time = fileTime(-1234567000000n)
  assert.ok(time instanceof Date)
  assert.equal(time.getTime(), -1234567)
  assert.equal(fileTime(0n), 0)
})

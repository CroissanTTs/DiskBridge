import { test } from 'node:test'
import assert from 'node:assert/strict'
import { existsSync } from 'node:fs'
import { join } from 'node:path'
import { symlink, readFile, writeFile, mkdir, rm, copyFile, utimes } from 'node:fs/promises'
import { execFileSync } from 'node:child_process'
import { fixture } from './fixtures.ts'

async function api() {
  assert.ok(existsSync('src/core/inventory.ts'), '清单引擎尚未实现')
  return import('../src/core/inventory.ts')
}
test('核对主数据、配套文件、隐藏文件和空目录', async t => {
  const { src } = await fixture(t)
  const { scan, stats, compare, encode, decode } = await api()
  const a = await scan(src)
  assert.deepEqual(stats(a), { files: 3, dirs: 2, bytes: 8 })
  assert.equal(compare(a, decode(encode(a))).count, 0)
  assert.equal(a.entries['相片/空目录'].type, 'dir')
  assert.equal(a.entries['.hidden'].type, 'file')
})
test('相同大小及修改时间的内容变化、缺少目录、新增和类型变化逐项报告', async t => {
  const { src, photo } = await fixture(t)
  const { scan, compare } = await api()
  await utimes(photo, 1600000000, 1600000000)
  const a = await scan(src)
  await writeFile(photo, Buffer.from([0, 1, 2, 3, 5, 255]))
  await utimes(photo, 1600000000, 1600000000)
  await rm(join(src, '相片/空目录'), { recursive: true })
  await rm(join(src, '.hidden'))
  await mkdir(join(src, '.hidden'))
  await writeFile(join(src, 'new'), 'new')
  const b = await scan(src)
  const changed = compare(a, b)
  assert.equal(changed.count, 4)
  assert.deepEqual(changed.items.map(i => i.code).sort(), ['added', 'changed', 'missing', 'type'])
})
test('可选严格修改时间核对', async t => {
  const { src, photo } = await fixture(t)
  const { scan, compare } = await api()
  const a = await scan(src)
  await utimes(photo, 1600000000, 1600000000)
  const b = await scan(src)
  assert.equal(compare(a, b).count, 0)
  assert.equal(compare(a, b, true).items[0].code, 'time')
})
test('导入上一轮 Python 清单不丢纳秒精度，反向也能读', async t => {
  const { src, root } = await fixture(t)
  const { scan, compare, decode, encode } = await api()
  const py = 'test/reference/verify_files.py'
  if (!existsSync(py)) return t.skip('可选 Python 互操作样本未附带')
  const m = join(root, 'reference.json')
  execFileSync('python3', ['-B', py, 'record', src, m])
  const a = decode(await readFile(m, 'utf8'))
  const b = await scan(src)
  assert.equal(compare(a, b, true).count, 0)
  await writeFile(m, encode(b))
  assert.match(
    execFileSync('python3', ['-B', py, 'verify', m, src, '--mtime'], { encoding: 'utf8' }),
    /核对通过/,
  )
})
test('篡改、重复字段、路径穿越与无父目录清单拒绝', async t => {
  const { src } = await fixture(t)
  const { scan, decode, encode } = await api()
  const valid = encode(await scan(src))
  for (const bad of [
    valid.replace('北海', 'XX'),
    valid.replace('{', '{"digest":"dup",'),
    valid.replace('.hidden', '../file'),
    valid.replace('相片/北海', 'x/北海'),
    '{}',
  ]) {
    assert.throws(() => decode(bad))
  }
})
test('不跟随符号链接，扫描途中发生变化时拒绝判定通过', async t => {
  const { src, photo } = await fixture(t)
  const { scan } = await api()
  let edited = false
  await assert.rejects(
    scan(src, {
      progress: async event => {
        if (event.files > 0 && !edited) {
          edited = true
          await writeFile(join(src, '.hidden'), 'changed')
        }
      },
    }),
    /变动|变化/,
  )
  if (process.platform !== 'win32') {
    await symlink(photo, join(src, 'pointer'))
    await assert.rejects(scan(src), /链接/)
  }
})
test('文件名风险报告含 Windows 保留名、禁用字符和大小写冲突', async () => {
  const { nameRisks } = await api()
  const issues = nameRisks([
    'ok',
    'A/a',
    'A/A',
    'a/nul.txt',
    'a/CON.png',
    'a/f:xx',
    'a/b.',
    'a/x?',
    'a/ok ',
    'a/ok',
    'é.jpg',
    'e\u0301.jpg',
  ])
  assert.equal(issues.length, 8)
})
test('可取消，空清单有效，同名对象键不会被丢掉', async t => {
  const { src, target, photo } = await fixture(t)
  const { scan, stats, decode, encode } = await api()
  assert.equal(stats(await scan(target)).files, 0)
  await copyFile(photo, join(src, '__proto__'))
  const x = decode(encode(await scan(src)))
  assert.equal(x.entries.__proto__.type, 'file')
  await assert.rejects(scan(src, { signal: AbortSignal.abort() }), { name: 'AbortError' })
})

import { test } from 'node:test'
import assert from 'node:assert/strict'
import { join } from 'node:path'
import { writeFile } from 'node:fs/promises'
import { inflateSync } from 'node:zlib'
import { fixture } from './fixtures.ts'
import { scan, compare, alignReadback, encode, decode } from '../src/core/inventory.ts'
import { protectedCopy } from '../src/core/transfer.ts'
import { runJob } from '../src/core/jobs.ts'

// A 4 KiB AppleDouble file generated for a temporary file on macOS exFAT.
// Its machine-specific identifier was replaced with 01-08 before compression.
const marker = () =>
  inflateSync(
    Buffer.from(
      'eJzt10sKwjAQANBJtVYRutOVlDlBF97AA4igXbiNIaWlMSlpFbyJx/BMXqSm1A+66V7mkSGZYULIcsCfB+ABrLnAzQ73+NTWYOJiCRDe3O7y8A7AIui1SpJtd2pvwNXF9KeFfeozYY4xL0sl49Kas9RcCwnMc2sw9EfBuP9BQgghhBBCCCEEumGTvZIoyfIKrazMyQqJqbEF5rqWus6N5kpdUMm0xoPiumjn4D/w/f93eQFR0zwA4HIkbw==',
      'base64',
    ),
  )
test('仅把新增且配对的纯来源属性算入系统附加项，原清单与严格比较仍保留所有文件', async t => {
  const { src } = await fixture(t)
  const before = await scan(src)
  const path = join(src, '相片', '._北海 🎞.jpg')
  await writeFile(path, marker())
  const after = await scan(src)
  assert.equal(compare(before, after).count, 1)
  const view = alignReadback(before, after)
  assert.equal(view.systemFiles, 1)
  assert.equal(compare(before, view.data).count, 0)
  assert.equal(alignReadback(after, after).systemFiles, 0)
  assert.equal(alignReadback(before, decode(encode(after))).systemFiles, 0)
  const modified = marker()
  modified[161] ^= 7
  await writeFile(path, modified)
  const newer = await scan(src)
  assert.equal(alignReadback(before, newer).systemFiles, 1)
  assert.equal(compare(after, alignReadback(after, newer).data).count, 1)
})
test('不忽略同前缀普通文件、孤立文件、其他元数据、资源分支或内容变化', async t => {
  const { src, photo } = await fixture(t)
  const before = await scan(src)
  await writeFile(join(src, '._unknown'), marker())
  await writeFile(join(src, '._相片'), 'I am a file')
  const notEmpty = marker()
  notEmpty[4000] = 33
  await writeFile(join(src, '相片', '._北海.xmp'), notEmpty)
  const other = marker()
  other[122] ^= 1
  await writeFile(join(src, '._.hidden'), other)
  await writeFile(join(src, '相片', '._北海 🎞.jpg'), marker())
  await writeFile(photo, '坏')
  const check = alignReadback(before, await scan(src))
  assert.equal(check.systemFiles, 1)
  assert.equal(compare(before, check.data).count, 5)
})
test('跨卷复制和核对明确报告系统新增项，资料内容仍完整', async t => {
  const { src, target, root } = await fixture(t)
  const r = await protectedCopy(src, target)
  await writeFile(join(r.output, '._相片'), marker())
  const out = await runJob({ kind: 'verify', aux: r.manifest, src: r.output }, { binary: '', tempRoot: root })
  assert.equal(out.state, 'ok')
  assert.equal(out.systemFiles, 1)
  assert.equal(out.counts?.files, r.counts.files)
})

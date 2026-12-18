import assert from 'node:assert/strict'
import test from 'node:test'
import { join, resolve } from 'node:path'
import { readFile, readdir, writeFile } from 'node:fs/promises'
import { fixture } from './fixtures.ts'
import { Journal, Session, friendlyError } from '../src/core/session.ts'
import type { JobResult } from '../src/core/jobs.ts'
import type { InventoryState } from '../src/core/volumes.ts'

const empty: InventoryState = {
  platform: 'darwin',
  drives: [],
  driverInstalled: false,
  alerts: [],
  checkedAt: new Date().toISOString(),
}
const env = (root: string) => ({ binary: resolve('.runtime/restic'), tempRoot: root })
test('记录保留最近 50 个摘要，不保存密码、文件名、标签或报告正文', async t => {
  const { root } = await fixture(t)
  const j = new Journal(root)
  const data: JobResult = {
    state: 'attention',
    output: 'private-output',
    title: 'private-title',
    message: 'private-data',
    differences: [{ path: 'private-path', code: 'missing' }],
  }
  for (let i = 0; i < 55; i++) await j.add('compare', data, i)
  assert.equal((await j.items()).length, 50)
  assert.equal((await j.items())[0].elapsed, 54)
  assert.equal((await new Journal(root).items())[0].differences, 1)
  const serialized = await readFile(join(root, 'recent.json'), 'utf8')
  assert.ok(!serialized.includes('private'))
  await j.clear()
  assert.deepEqual(await new Journal(root).items(), [])
})
test('历史丢失、损坏时不影响工作；系统错误给出简明中文原因', async t => {
  const { root } = await fixture(t)
  await writeFile(join(root, 'recent.json'), '[{"untrusted":"secret"}]')
  assert.deepEqual(await new Journal(root).items(), [])
  await writeFile(join(root, 'recent.json'), '[')
  assert.deepEqual(await new Journal(root).items(), [])
  assert.match(friendlyError({ code: 'ENOSPC' }), /空间/)
  assert.match(friendlyError({ code: 'EROFS' }), /只读/)
  assert.match(friendlyError({ code: 'EACCES' }), /权限/)
})
test('同一时刻只跑一个操作，取消后不记录成功，拒绝渲染层直接传入路径', async t => {
  const { root, src, target } = await fixture(t)
  const session = new Session(env(root), new Journal(root), async () => empty)
  const source = await session.choose(src, 'folder')
  const dest = await session.choose(target, 'folder')
  const task = session.run({ kind: 'copy', src: source.token, dst: dest.token })
  assert.equal(session.busy, true)
  await assert.rejects(session.run({ kind: 'demo' }), /已有任务/)
  session.cancel()
  await assert.rejects(task, /取消/)
  assert.equal(session.busy, false)
  assert.equal((await session.journal.items())[0].state, 'cancelled')
  await assert.rejects(session.run({ kind: 'copy', src, dst: target }), /重新选择/)
  assert.deepEqual(await readdir(target), [])
})
test('只授权当前成果，明文报告不包含绝对路径和密码，导出不覆盖', async t => {
  const { root, src, target } = await fixture(t)
  const session = new Session(env(root), new Journal(root), async () => empty)
  const source = await session.choose(src, 'folder')
  const dest = await session.choose(target, 'folder')
  const job = { kind: 'copy' as const, src: source.token, dst: dest.token, password: 'secret-string' }
  const r = await session.run(job)
  assert.ok(r.output)
  assert.equal(await session.resultPath(r.reportId), r.output)
  const report = join(root, 'test.json')
  await session.export(r.reportId, report)
  const text = await readFile(report, 'utf8')
  assert.ok(!text.includes('secret-string') && !text.includes(root))
  assert.equal(JSON.parse(text).digest, r.digest)
  await assert.rejects(session.export(r.reportId, report))
  const next = await session.run({ ...job, kind: 'compare' })
  assert.ok(next.differenceCount! > 0)
  await assert.rejects(session.resultPath(r.reportId), /重新/)
  await assert.rejects(session.export(next.reportId, join(src, 'bad.json')), /原件|待查/)
  await session.export(next.reportId, join(root, 'diff.json'))
  assert.ok(JSON.parse(await readFile(join(root, 'diff.json'), 'utf8')).differences.length > 0)
})

test('写入确认后再次比对卷标识，确认时发生换盘则拒绝', async t => {
  const { root, src, target } = await fixture(t)
  const disk = {
    key: 'physical-device',
    mount: target,
    access: 'rw',
    format: 'NTFS',
    uuid: '1',
    device: 'disk3s1',
    disk: 'disk3',
    size: 16000,
    external: true,
    health: 'unknown',
    protected: false,
  } as const
  let replaced = false,
    called = 0
  const probe = async () => ({
    ...empty,
    drives: [{ ...disk, uuid: replaced ? '2' : '1' } as unknown as InventoryState['drives'][number]],
  })
  const session = new Session(env(root), new Journal(root), probe, async (job, d) => {
    assert.equal(d?.uuid, '1')
    assert.equal(job.dst, target)
    replaced = true
    called++
    return true
  })
  const a = await session.choose(src, 'folder'),
    b = await session.choose(target, 'folder')
  await assert.rejects(session.run({ kind: 'copy', src: a.token, dst: b.token }), /变化/)
  assert.equal(called, 1)
  assert.deepEqual(await readdir(target), [])
})

test('跨系统导出报告同样需要写入确认，拒绝或换盘时不产生文件', async t => {
  const { root, src, target } = await fixture(t)
  const disk = {
    key: 'export-test',
    mount: target,
    access: 'rw' as const,
    format: 'NTFS',
    uuid: '1',
    device: 'disk3s1',
    disk: 'disk3',
    size: 16000,
    external: true,
    health: 'unknown' as const,
    protected: false,
    provider: 'Volisle',
    allowWrite: false,
    label: 'Test',
    note: '',
    free: 15000,
    bus: 'USB',
  }
  const file = join(target, 'report.json')
  let called = 0
  const session = new Session(
    env(root),
    new Journal(root),
    async () => ({ ...empty, drives: [{ ...disk }] }),
    async (job, drive, path) => {
      assert.equal(String(job.kind), 'export')
      assert.equal(drive?.uuid, '1')
      assert.equal(path, file)
      called++
      if (called === 2) disk.uuid = '2'
      return called > 1
    },
  )
  const original = await session.choose(src, 'folder')
  const out = await session.choose(join(root, 'inventory.json'), 'save')
  const result = await session.run({ kind: 'record', src: original.token, dst: out.token })
  await assert.rejects(session.export(result.reportId, file), /取消/)
  await assert.rejects(session.export(result.reportId, file), /变化/)
  assert.deepEqual(await readdir(target), [])
  disk.uuid = '1'
  await session.export(result.reportId, file)
  assert.equal(called, 3)
  assert.equal(JSON.parse(await readFile(file, 'utf8')).kind, 'record')
})

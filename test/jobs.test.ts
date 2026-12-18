import { test } from 'node:test'
import assert from 'node:assert/strict'
import { existsSync } from 'node:fs'
import { resolve, join } from 'node:path'
import { mkdir, rename, readFile, writeFile, readdir } from 'node:fs/promises'
import { fixture } from './fixtures.ts'
import type { Device } from '../src/core/volumes.ts'
async function api() {
  assert.ok(existsSync('src/core/jobs.ts'), '任务调度和沙箱演练尚未实现')
  return import('../src/core/jobs.ts')
}
const binary = resolve('.runtime', process.platform === 'win32' ? 'restic.exe' : 'restic')
test('没有硬盘也能完成真实的复制、备份、两处差异、历史恢复与清理', async t => {
  const m = await api()
  const { root } = await fixture(t)
  const before = await readdir(root)
  const stages = new Set<string>()
  const out = await m.runJob(
    { kind: 'demo' },
    { binary, tempRoot: root },
    {
      progress: event => {
        stages.add(event.stage)
      },
    },
  )
  assert.equal(out.state, 'ok')
  assert.equal(out.proof?.detected, 2)
  assert.equal(out.proof?.remaining, 0)
  assert.ok(stages.has('写入加密仓库') && stages.has('逐文件核对恢复结果'))
  assert.deepEqual(await readdir(root), before)
})
test('只有对话框发放的句柄可以读写，拒绝换盘、未知任务和非授权位置', async t => {
  const m = await api()
  const { root, src, target } = await fixture(t)
  const broker = new m.Grants()
  const source = await broker.issue(src, 'folder', [])
  const dest = await broker.issue(target, 'folder', [])
  const intent = { kind: 'copy' as const, src: source.token, dst: dest.token }
  const resolved = await broker.resolve(intent, [])
  assert.equal(resolved.src, src)
  await assert.rejects(broker.resolve({ ...intent, src: root }, []), /重新选择/)
  await assert.rejects(broker.resolve({ ...intent, dst: undefined }, []), /重新选择/)
  await assert.rejects(broker.resolve({ kind: 'format' } as never, []), /任务/)
  await assert.rejects(broker.resolve({ kind: 'verify', src: source.token, aux: dest.token }, []), /重新选择/)
  await rename(target, target + '-old')
  await mkdir(target)
  await assert.rejects(broker.resolve(intent, []), /变化/)
})
test('每次执行重新确认目标卷，拒绝只读介质和已断开设备', async t => {
  const m = await api()
  const { src, target } = await fixture(t)
  const broker = new m.Grants()
  const d = {
    key: 'device',
    mount: target,
    access: 'rw',
    external: true,
    uuid: 'abc',
    disk: 'disk2',
    device: 'disk2s1',
    protected: false,
    health: 'unknown',
    size: 1000,
  } as Device
  const source = await broker.issue(src, 'folder', [d]),
    dest = await broker.issue(target, 'folder', [d])
  const intent = { kind: 'copy' as const, src: source.token, dst: dest.token }
  await assert.rejects(broker.resolve(intent, []), /变化/)
  await assert.rejects(broker.resolve(intent, [{ ...d, access: 'ro' }]), /变化|只读/)
})
test('对比、生成基准和核验给出可操作差异，报告不含密码', async t => {
  const m = await api()
  const { src, target, root, photo } = await fixture(t)
  const env = { binary, tempRoot: root }
  const file = join(target, 'proof.json')
  const r = await m.runJob({ kind: 'record', src, dst: file }, env)
  assert.equal(r.state, 'ok')
  assert.equal((await m.runJob({ kind: 'verify', src, aux: file }, env)).state, 'ok')
  await writeFile(photo, 'bad')
  const mismatch = await m.runJob({ kind: 'verify', src, aux: file, password: 'never-serialize' }, env)
  assert.equal(mismatch.state, 'attention')
  assert.equal(mismatch.differences?.[0].code, 'changed')
  assert.ok(!JSON.stringify(mismatch).includes('never-serialize'))
  const diff = await m.runJob({ kind: 'compare', src, dst: target }, env)
  assert.ok(diff.differences?.length)
  const copy = await m.runJob({ kind: 'copy', src, dst: target }, env)
  assert.equal(copy.sameVolume, true)
  assert.ok(copy.output && existsSync(copy.output))
  assert.ok((await readFile(file, 'utf8')).includes('sha256'))
})
test('程序级备份拒绝在原件下面建库', async t => {
  const m = await api()
  const { src, root } = await fixture(t)
  const where = join(src, '相片')
  const before = await readdir(where)
  await assert.rejects(
    m.runJob({ kind: 'newBackup', src, dst: where, password: 'long-enough-123' }, { binary, tempRoot: root }),
    /包含|重叠|原件/,
  )
  assert.deepEqual(await readdir(where), before)
})

test('验收权限分离，最后一步只读，大文件必须显式选择', async t => {
  const m = await api()
  const { src, target } = await fixture(t)
  const g = new m.Grants()
  const d = {
    key: 'source',
    mount: src,
    access: 'ro',
    external: true,
    uuid: 'id',
    disk: 'd8',
    device: 'vol',
    protected: false,
    health: 'unknown',
    size: 500,
  } as Device
  const first = await g.issue(src, 'folder', [d])
  const second = await g.issue(target, 'folder', [d])
  await assert.rejects(g.resolve({ kind: 'trialStart', dst: first.token }, [d]), /只读/)
  await assert.rejects(g.resolve({ kind: 'trialReply', src: first.token }, [d]), /只读/)
  assert.equal((await g.resolve({ kind: 'trialVerify', src: first.token }, [d])).src, src)
  assert.equal(
    (await g.resolve({ kind: 'trialStart', dst: second.token, large: 'large' as never }, [d])).large,
    false,
  )
  assert.equal((await g.resolve({ kind: 'trialStart', dst: second.token, large: true }, [d])).large, true)
})

// Run the same session actions as the desktop, on the specifically bound laboratory image.
import assert from 'node:assert/strict'
import { text } from 'node:stream/consumers'
import { join, resolve, basename } from 'node:path'
import { Session, Journal } from '../src/core/session.ts'
import { macInfo, describeMac } from '../src/core/native.ts'
import { withSession } from '../src/core/driver.ts'
import { verifyImage, type ImageQA } from './ntfs-image.ts'

const q = JSON.parse(await text(process.stdin)) as ImageQA & {
  phase: 'trialStart' | 'trialReply' | 'trialVerify'
  folder?: string
}
assert.ok(['trialStart', 'trialReply', 'trialVerify'].includes(q.phase))
const readOnly = q.phase === 'trialVerify'
const inspect = async () => {
  const report = await verifyImage(q, 10737418240, readOnly ? 'read-only' : 'read-write')
  const d = withSession(await describeMac(q.bsd, await macInfo(q.bsd), []), report)
  assert.ok(d.external && !d.protected)
  assert.equal(d.mount, q.path)
  assert.equal(d.provider, '盘桥 NTFS')
  assert.equal(d.session?.token, q.token)
  assert.equal(d.access, readOnly ? 'ro' : 'rw')
  return {
    platform: 'darwin' as const,
    drives: [d],
    alerts: [],
    checkedAt: new Date().toISOString(),
    driverInstalled: false,
  }
}
await inspect()
const s = new Session({ binary: resolve('.runtime/restic'), tempRoot: q.work }, new Journal(q.work), inspect)
if (q.phase !== 'trialStart') assert.match(q.folder || '', /^盘桥验收-\d{8}-\d{6}Z-[a-f0-9]{8}$/)
const location = q.phase === 'trialStart' ? q.path : join(q.path, q.folder!)
const choice = await s.choose(location, 'folder')
const result =
  q.phase === 'trialStart'
    ? await s.run({ kind: q.phase, dst: choice.token, large: true })
    : await s.run({ kind: q.phase, src: choice.token })
assert.equal(result.state, 'ok')
assert.equal(result.counts?.files, q.phase === 'trialStart' ? 2054 : q.phase === 'trialReply' ? 2053 : 4107)
if (readOnly) assert.equal(result.trial?.differentSystems, false)
await inspect()
console.log(
  JSON.stringify({
    phase: q.phase,
    folder: q.phase === 'trialStart' ? basename(result.output!) : q.folder,
    counts: result.counts,
    digest: result.digest,
    systemFiles: result.systemFiles,
    trial: result.trial,
  }),
)

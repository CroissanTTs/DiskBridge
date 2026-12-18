// Test-only authorization. Never accept a device merely because the label matches.
import assert from 'node:assert/strict'
import { execFileSync } from 'node:child_process'
import { basename, dirname, join, resolve } from 'node:path'
import { realpath, stat } from 'node:fs/promises'
import plist from 'plist'
const control = resolve('dist/DiskBridge.app/Contents/Helpers/DiskBridgeControl')

export type ImageQA = { work: string; path: string; bsd: string; token: string; device: number }
export async function verifyImage(
  q: ImageQA,
  size: 268435456 | 10737418240,
  mode: 'read-only' | 'read-write',
) {
  assert.equal(process.platform, 'darwin')
  const work = await realpath(q.work)
  assert.equal(dirname(work), resolve('.runtime/driver'))
  assert.match(basename(work), /^finder-lab-[a-zA-Z0-9_-]+$/)
  const root = q.path
  assert.match(root, size === 268435456 ? /^\/Volumes\/DBR[A-F0-9]{8}$/ : /^\/Volumes\/DBL[A-F0-9]{8}$/)
  assert.match(q.bsd, /^disk[0-9]+$/)
  const image = join(work, 'test.ntfs')
  // A label alone is never sufficient to authorize writes by this test.
  const run = (file: string, args: string[]) =>
    execFileSync(file, args, { encoding: 'utf8', maxBuffer: 16 * 1024 * 1024, timeout: 30000 })
  assert.equal(await realpath(image), image)
  const fixture = await stat(image)
  assert.ok(fixture.isFile() && fixture.size === size && fixture.nlink === 1)
  const all = plist.parse(run('/usr/bin/hdiutil', ['info', '-plist'])) as unknown as {
    images: Array<{ 'image-path': string; 'system-entities': Array<{ 'dev-entry'?: string }> }>
  }
  const found = all.images.filter(r => r['image-path'] === image)
  assert.equal(found.length, 1)
  assert.deepEqual(found[0]['system-entities'].map(e => e['dev-entry']).filter(Boolean), ['/dev/' + q.bsd])
  const v = plist.parse(run('/usr/sbin/diskutil', ['info', '-plist', q.bsd])) as Record<string, unknown>
  assert.equal(v.VirtualOrPhysical, 'Virtual')
  assert.equal(v.BusProtocol, 'Disk Image')
  assert.equal(v.WholeDisk, true)
  assert.equal(v.MountPoint, root)
  assert.equal(await realpath(root), root)
  assert.equal((await stat(root)).dev, q.device)
  const live = JSON.parse(run(control, ['volume', q.bsd, root]))
  assert.equal(live.mode, mode)
  assert.equal(live.bsd, q.bsd)
  assert.equal(live.token, q.token)
  return live as unknown
}

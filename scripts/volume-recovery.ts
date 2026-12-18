// Only invoked by lab/native/system_recovery.py. All test parameters travel on stdin.
import assert from 'node:assert/strict'
import { createHash } from 'node:crypto'
import { verifyImage } from './ntfs-image.ts'
import { basename, dirname, join, relative, resolve } from 'node:path'
import { readFile, mkdir, realpath } from 'node:fs/promises'
import { text } from 'node:stream/consumers'
import { protectedCopy } from '../src/core/transfer.ts'
import { auditVersion, backup, checkVault, createVault, recoverFiles, restore } from '../src/core/vault.ts'
import { compare, scan } from '../src/core/inventory.ts'

assert.equal(process.platform, 'darwin')
const q = JSON.parse(await text(process.stdin))
const base = resolve('.runtime/driver')
const work = await realpath(q.work)
assert.equal(dirname(work), base)
assert.match(basename(work), /^finder-lab-[a-zA-Z0-9_-]+$/)
const root: string = q.path
assert.match(root, /^\/Volumes\/DBR[A-F0-9]{8}$/)
assert.match(q.bsd, /^disk[0-9]+$/)
const binary = resolve('.runtime/restic')
const password: string = q.password
assert.ok(typeof password === 'string' && /^[0-9a-f]{64}$/.test(password))
assert.equal(
  createHash('sha256')
    .update(await readFile(binary))
    .digest('hex'),
  '9263cc41641f056b32a09ac133974bed8359d3310d2f42f9e9e46b19760d80bf',
)
const local = join(work, 'local')
const bound = () => verifyImage(q, 268435456, 'read-write')
await bound()
if (q.phase === 'prepare') {
  const original = join(work, 'seed')
  assert.equal(await realpath(original), original)
  await mkdir(local)
  const first = await protectedCopy(original, root)
  assert.equal(first.counts.files, 52)
  assert.equal(compare(await scan(original), await scan(first.output)).count, 0)
  const vault = { repo: await createVault(local, password, binary), password, binary }
  await bound()
  const version = await backup(vault, first.output)
  assert.equal((await checkVault(vault)).versions, 1)
  assert.equal((await auditVersion(vault, version.id, first.output)).changes.count, 0)
  console.log(
    JSON.stringify({ repo: basename(vault.repo), id: version.id, copied: relative(root, first.output) }),
  )
} else {
  assert.equal(q.phase, 'recover')
  assert.match(q.copied, /^盘桥副本-[A-Za-z0-9-]+\/data$/)
  const damaged = join(root, q.copied)
  assert.equal(await realpath(damaged), damaged)
  const repo = await realpath(join(local, basename(q.repo)))
  assert.equal(dirname(repo), local)
  assert.match(q.id, /^[a-f0-9]{64}$/)
  const vault = { repo, password, binary }
  assert.equal((await checkVault(vault)).versions, 1)
  const before = await scan(damaged)
  const audit = await auditVersion(vault, q.id, damaged)
  assert.equal(audit.changes.count, 5)
  const part = await recoverFiles(vault, q.id, damaged, local)
  assert.ok(part.output)
  assert.equal(part.missing, 1)
  assert.equal(part.modified, 4)
  assert.equal(part.counts.files, 5)
  await bound()
  const restored = await restore(vault, q.id, root)
  assert.equal(restored.counts.files, 52)
  assert.equal((await auditVersion(vault, q.id, restored.output)).changes.count, 0)
  assert.equal(compare(before, await scan(damaged), true).count, 0)
  await bound()
  console.log(
    JSON.stringify({
      selected: part.output,
      full: relative(root, restored.output),
      differences: audit.changes.count,
      modified: part.modified,
      missing: part.missing,
    }),
  )
}

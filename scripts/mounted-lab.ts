// Creates and tests new APFS and exFAT files in the temporary directory only.
import { execFileSync } from 'node:child_process'
import { mkdtemp, realpath, mkdir, rm, stat, writeFile } from 'node:fs/promises'
import { randomBytes } from 'node:crypto'
import { join, resolve, basename } from 'node:path'
import { tmpdir } from 'node:os'
import assert from 'node:assert/strict'
import plist from 'plist'
import { runJob } from '../src/core/jobs.ts'
import { scan, compare, alignReadback } from '../src/core/inventory.ts'
import { describeMac, macInfo } from '../src/core/native.ts'
import { Session, Journal } from '../src/core/session.ts'
assert.equal(process.platform, 'darwin')
const hd = (...args: string[]) =>
  execFileSync('/usr/bin/hdiutil', args, { encoding: 'utf8', timeout: 120000 })
const root = await mkdtemp(join(await realpath(tmpdir()), 'DiskBridge-Remount-'))
const big = process.argv.includes('--large')
const free = (await import('node:fs/promises')).statfs
const space = await free(root)
assert.ok(space.bavail * space.bsize > (big ? 28 : 3) * 1024 ** 3)
let safe = true
const failures: string[] = []
const env = { binary: resolve('.runtime/restic'), tempRoot: root }
try {
  const src = join(root, '原件')
  await mkdir(join(src, '相册', '空目录'), { recursive: true })
  await writeFile(join(src, '相册', '九月 🏞.png'), randomBytes(256 * 1024))
  await writeFile(join(src, 'paper.txt'), 'test')
  const base = await scan(src)
  for (const format of process.argv.includes('--exfat-only') ? ['ExFAT'] : ['APFS', 'ExFAT']) {
    const dmg = join(root, format + '.dmg')
    const password = randomBytes(20).toString('hex')
    hd(
      'create',
      '-type',
      'UDIF',
      '-layout',
      'GPTSPUD',
      '-size',
      big ? '10500m' : '630m',
      '-fs',
      format,
      '-nospotlight',
      '-volname',
      'DBQA',
      dmg,
    )
    let testName = '',
      repoName = '',
      version = ''
    try {
      for (const phase of ['trialStart', 'trialReply', 'trialVerify'] as const) {
        const ro = phase === 'trialVerify'
        const mp = join(root, format + '-' + phase)
        await mkdir(mp)
        safe = false
        const info = plist.parse(
          hd(
            'attach',
            '-nobrowse',
            '-noautoopen',
            '-noautofsck',
            '-plist',
            '-mountpoint',
            mp,
            ...(ro ? ['-readonly'] : []),
            dmg,
          ),
        ) as any
        const entities = info['system-entities']
        const disk = entities.find((v: any) => v['content-hint'] === 'GUID_partition_scheme')['dev-entry']
        assert.match(disk, /^\/dev\/disk\d+$/)
        try {
          const id = entities.find((v: any) => v['mount-point'] === mp)['dev-entry']
          const volume = await describeMac(id.slice(5), await macInfo(disk.slice(5)), [])
          assert.equal(volume.access, ro ? 'ro' : 'rw')
          console.log(new Date().toISOString().slice(11, 19), format, phase, volume.access)
          const session = new Session(env, new Journal(root), async () => ({
            platform: 'darwin',
            drives: [volume],
            alerts: [],
            checkedAt: new Date().toISOString(),
            driverInstalled: false,
          }))
          if (phase === 'trialStart') {
            const parent = await session.choose(mp, 'folder')
            const made = await session.run({ kind: phase, dst: parent.token, large: big })
            assert.ok(made.output)
            testName = basename(made.output)
            assert.equal(made.counts?.files, 2054)
            const vault = await runJob({ kind: 'newBackup', src, dst: mp, password }, env)
            assert.ok(vault.output && vault.id)
            repoName = basename(vault.output)
            version = vault.id
          } else {
            const sample = await session.choose(join(mp, testName), 'folder')
            const result = await session.run({ kind: phase, src: sample.token })
            assert.equal(result.counts?.files, ro ? 4107 : 2053)
            const repo = await session.choose(join(mp, repoName), 'folder')
            const opts = { password, aux: repo.token, version }
            if (!ro) {
              const dest = await session.choose(mp, 'folder')
              const r = await session.run({ ...opts, kind: 'restore', dst: dest.token })
              assert.ok(r.output)
              const restored = alignReadback(base, await scan(r.output))
              assert.equal(compare(base, restored.data).count, 0)
              console.log('回写并恢复', result.counts, restored.systemFiles)
              const report = execFileSync('/usr/sbin/diskutil', ['verifyVolume', id], {
                encoding: 'utf8',
                timeout: 180000,
              })
              assert.match(report, /exit code is 0|appears to be OK/i)
            } else {
              const check = await session.run({ ...opts, kind: 'check' })
              assert.equal(check.state, 'ok')
              const dir = join(root, 'rescued-' + format)
              await mkdir(dir)
              const dest = await session.choose(dir, 'folder')
              const r = await session.run({ ...opts, kind: 'restore', dst: dest.token })
              assert.ok(r.output)
              assert.equal(compare(base, await scan(r.output)).count, 0)
              console.log(
                'PASS',
                format,
                result.counts,
                '系统附加项',
                result.systemFiles,
                '三轮重挂、原生结构检查、只读验库与恢复',
              )
            }
          }
        } finally {
          hd('detach', disk)
          assert.equal((await stat(mp).catch(() => stat(root))).dev, (await stat(root)).dev)
          safe = true
        }
      }
    } catch (e) {
      console.log('FAIL', format, String(e))
      failures.push(format)
      if (!safe) throw e
    }
  }
  assert.deepEqual(failures, [])
} finally {
  if (safe) await rm(root, { force: true, recursive: true, maxRetries: 3 })
  else console.log('保留临时镜像供检查', root)
}

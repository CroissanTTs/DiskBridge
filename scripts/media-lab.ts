// macOS-only integration. No path, device or drive identifier may be supplied.
// Only images created in this process are mounted or checked.
import { mkdtemp, mkdir, rm, realpath, readdir, statfs, stat, writeFile } from 'node:fs/promises'
import { execFileSync } from 'node:child_process'
import { randomBytes } from 'node:crypto'
import { tmpdir } from 'node:os'
import { join, resolve, relative } from 'node:path'
import assert from 'node:assert/strict'
import plist from 'plist'
import { runJob } from '../src/core/jobs.ts'
import { compare, scan } from '../src/core/inventory.ts'
import { loadInventory } from '../src/core/transfer.ts'
import { describeMac, macInfo } from '../src/core/native.ts'
import type { Progress } from '../src/core/inventory.ts'

assert.equal(process.platform, 'darwin')
const heavy = process.argv.includes('--large')
const includeVault = process.argv.includes('--vault')
const free = await statfs(tmpdir())
assert.ok(free.bavail * free.bsize > (heavy ? 24 : 2) * 1024 ** 3)
const root = await mkdtemp(join(await realpath(tmpdir()), 'DiskBridge-ImageLab-'))
const input = join(root, 'household'),
  src = join(input, 'data'),
  env = { binary: resolve('.runtime/restic'), tempRoot: root }
const hdi = (...args: string[]) =>
  execFileSync('/usr/bin/hdiutil', args, { encoding: 'utf8', timeout: 180000 })
let stage = '',
  canClean = true
const progress = (p: Progress) => {
  if (p.stage === stage) return
  stage = p.stage
  console.log(new Date().toISOString().slice(11, 19), p.stage)
}
try {
  execFileSync(
    'python3',
    ['-B', resolve('test/reference/make_test_set.py'), input, ...(heavy ? ['--large'] : [])],
    { stdio: 'inherit' },
  )
  const ref = await loadInventory(join(input, 'before.json'))
  const video = ref.entries['素材/大视频.mov']
  assert.ok(video.type === 'file' && video.bytes === (heavy ? 4294979641 : 5255225))
  const initial = await scan(src)
  assert.equal(compare(initial, ref, true).count, 0)
  const totals = []
  for (const format of process.argv.includes('--exfat-only') ? ['ExFAT'] : ['APFS', 'ExFAT']) {
    const image = join(root, format + '.dmg')
    console.log('创建临时卷', format)
    hdi(
      'create',
      '-size',
      heavy ? '5300m' : '224m',
      '-fs',
      format,
      '-layout',
      'GPTSPUD',
      '-volname',
      'DBLAB',
      '-type',
      'UDIF',
      '-nospotlight',
      image,
    )
    let sub = ''
    const started = performance.now()
    for (const ro of [false, true]) {
      const mp = join(root, format + '-' + (ro ? 'ro' : 'rw'))
      await mkdir(mp)
      canClean = false
      const description = plist.parse(
        hdi(
          'attach',
          '-nobrowse',
          '-noautofsck',
          '-noautoopen',
          '-plist',
          '-mountpoint',
          mp,
          ...(ro ? ['-readonly'] : []),
          image,
        ),
      ) as any
      const disk = description['system-entities'].find(
        (v: any) => v['content-hint'] === 'GUID_partition_scheme',
      )?.['dev-entry']
      assert.match(disk, /^\/dev\/disk\d+$/)
      try {
        const v = description['system-entities'].find((v: any) => v['mount-point'] === mp)?.['dev-entry']
        assert.match(v, /^\/dev\/disk\d+(s\d+)?$/)
        const d = await describeMac(v.slice(5), await macInfo(disk.slice(5)), [])
        assert.equal(d.format.toLowerCase(), format.toLowerCase())
        assert.equal(d.access, ro ? 'ro' : 'rw')
        assert.equal(d.mount, mp)
        if (!ro) {
          const result = await runJob({ kind: 'copy', src, dst: mp }, env, { progress }).catch(async e => {
            for (const name of await readdir(mp)) {
              if (!name.startsWith('盘桥副本')) continue
              const actual = await scan(join(mp, name, 'data'))
              const diffs = compare(initial, actual)
              console.log('核对失败，条数', diffs.count)
              for (const d of diffs.items.slice(0, 5))
                console.log(d, initial.entries[d.path], actual.entries[d.path])
            }
            throw e
          })
          assert.equal(result.state, 'ok')
          assert.ok(result.output && !result.sameVolume)
          assert.equal(result.counts?.files, 2054)
          sub = relative(mp, result.output)
          const verify = execFileSync('/usr/sbin/diskutil', ['verifyVolume', v], {
            encoding: 'utf8',
            timeout: 180000,
          })
          assert.match(verify, /exit code is 0|appears to be OK/i)
          console.log(format, '原生文件系统检查通过')
        } else {
          const path = join(mp, sub)
          const result = await runJob({ kind: 'verify', src: path, aux: join(input, 'before.json') }, env, {
            progress,
          })
          assert.equal(result.state, 'ok')
          assert.equal(result.counts?.files, 2054)
          assert.equal((await stat(join(path, '素材/大视频.mov'))).size, video.bytes)
          const ownCatalog = await loadInventory(join(path, '..', '清单.json'))
          assert.equal(compare(ownCatalog, initial).count, 0)
          if (includeVault && format === 'APFS') {
            const password = randomBytes(24).toString('hex')
            const backup = await runJob({ kind: 'newBackup', src: path, dst: root, password }, env, {
              progress,
            })
            assert.equal(backup.state, 'ok')
            const record = { aux: backup.repo, version: backup.id, password }
            const checked = await runJob({ ...record, kind: 'check' }, env, { progress })
            assert.equal(checked.state, 'ok')
            const restored = await runJob({ ...record, kind: 'restore', dst: root }, env, { progress })
            assert.ok(restored.output)
            assert.equal(compare(ref, await scan(restored.output)).count, 0)
            console.log('加密仓库恢复与独立 Python 基准逐字节摘要一致')
          }
          totals.push({
            format,
            seconds: Math.round((performance.now() - started) / 1000),
            files: result.counts.files,
            bytes: result.counts.bytes,
            videoSHA256: video.sha256,
            afterRemount: result.state,
          })
        }
      } finally {
        hdi('detach', disk)
        assert.equal((await stat(root)).dev, (await stat(mp).catch(() => stat(root))).dev)
        canClean = true
      }
    }
  }
  const proof = { platform: process.platform, arch: process.arch, heavy, includeVault, totals }
  await mkdir('.scratch', { recursive: true })
  await writeFile(
    '.scratch/image-roundtrip-' + (heavy ? 'large' : 'small') + '.json',
    JSON.stringify(proof, null, 2),
  )
  console.log('PASS', JSON.stringify(proof))
} finally {
  if (canClean) await rm(root, { recursive: true, force: true, maxRetries: 3 })
  else console.log('保留临时镜像供复核', root)
}

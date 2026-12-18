import { randomBytes, createHash } from 'node:crypto'
import { mkdir, readFile, realpath, open, writeFile, readdir, rm, mkdtemp, stat } from 'node:fs/promises'
import { execFileSync } from 'node:child_process'
import { join, resolve } from 'node:path'
import { tmpdir } from 'node:os'
import assert from 'node:assert/strict'
import plist from 'plist'
import { Grants } from '../src/core/jobs.ts'
import { Session, Journal } from '../src/core/session.ts'
import { scan, compare } from '../src/core/inventory.ts'
import { macInfo, describeMac } from '../src/core/native.ts'
assert.equal(process.platform, 'darwin')
if (!process.argv[2]) throw new Error('请指定仅用于镜像测试的 NTFS-3G 构建目录')
const tools = join(await realpath(process.argv[2]), 'ntfsprogs')
const root = await mkdtemp(join(await realpath(tmpdir()), 'DiskBridge-SimNTFS-'))
const mp = join(root, 'nt'),
  src = join(root, 'original'),
  filename = join(root, 'db.img')
const sandbox =
  '(version 1)(allow default)(deny network*)(deny file-read-data (regex #"^/dev/(r)?disk"))(deny file-write*)(allow file-write* (subpath "' +
  root +
  '") (literal "/dev/null") (literal "/dev/tty"))'
const tool = (exe: string, ...args: string[]) =>
  execFileSync('/usr/bin/sandbox-exec', ['-p', sandbox, join(tools, exe), ...args], {
    cwd: root,
    encoding: 'utf8',
    env: { LANG: 'en_US.UTF-8', LC_ALL: 'en_US.UTF-8', TMPDIR: root, HOME: root },
    timeout: 60000,
  })
const hd = (...args: string[]) => execFileSync('/usr/bin/hdiutil', args, { encoding: 'utf8', timeout: 60000 })
const sum = async () =>
  createHash('sha256')
    .update(await readFile(filename))
    .digest('hex')
let clean = true
try {
  await mkdir(mp)
  await mkdir(src)
  const file = await open(filename, 'wx', 0o600)
  await file.truncate(96 * 1024 * 1024)
  await file.close()
  assert.ok((await stat(filename)).isFile())
  tool('mkntfs', '-L', 'DBTEST', '-F', '-Q', '-s', '512', filename)
  for (const [k, n] of [
    ['亚洲 📷.jpg', 127541],
    ['假样本.mov', 4 * 1024 * 1024 + 377],
    ['empty.txt', 0],
    ['IMG_6001.XMP', 233],
  ] as const) {
    await writeFile(join(src, k), randomBytes(n))
    tool('ntfscp', filename, join(src, k), '/' + k)
  }
  console.log('NTFS source', tool('ntfsls', filename))
  const grants = new Grants()
  let old = '',
    once = '',
    where = ''
  const hash = await sum()
  clean = false
  const info = plist.parse(
    hd(
      'attach',
      '-readonly',
      '-nobrowse',
      '-noautoopen',
      '-noautofsck',
      '-imagekey',
      'diskimage-class=CRawDiskImage',
      '-mountpoint',
      mp,
      '-plist',
      filename,
    ),
  ) as any
  const disk = info['system-entities'][0]['dev-entry'] as string
  assert.match(disk, /^\/dev\/disk\d+$/)
  try {
    console.log(
      '挂载路径',
      info['system-entities'].map((v: any) => [v['content-hint'], v['mount-point'] === mp]),
    )
    const vol = info['system-entities'].find((v: any) => v['mount-point'] === mp)
    assert.ok(vol)
    const d = await describeMac(vol['dev-entry'].slice(5), await macInfo(disk.slice(5)), [])
    console.log(
      '实际卷',
      d.format,
      d.access,
      d.provider,
      d.external,
      d.uuid ? '有卷标识' : '无卷标识',
      await readdir(mp),
    )
    assert.equal(d.access, 'ro')
    assert.equal(d.format, 'NTFS')
    assert.ok(d.connectionId)
    once = d.connectionId
    old = (await grants.issue(mp, 'folder', [d])).token
    const ref = await scan(src)
    const scanned = await scan(mp)
    assert.deepEqual(compare(ref, scanned).items, [])
    const env = { binary: resolve('.runtime/restic'), tempRoot: root }
    const dest = join(root, 'copies')
    await mkdir(dest)
    const session = new Session(env, new Journal(root), async () => ({
      platform: 'darwin',
      drives: [d],
      alerts: [],
      checkedAt: new Date().toISOString(),
      driverInstalled: false,
    }))
    const srcGrant = (await session.choose(mp, 'folder')).token
    const dstGrant = (await session.choose(dest, 'folder')).token
    await assert.rejects(session.run({ kind: 'copy', src: dstGrant, dst: srcGrant }), /只读|标识/)
    where = (await grants.issue(dest, 'folder', [d])).token
    const r = await session.run({ kind: 'copy', src: srcGrant, dst: dstGrant })
    assert.ok(r.output)
    assert.deepEqual(compare(ref, await scan(r.output)).items, [])
    const password = randomBytes(24).toString('hex')
    const backup = await session.run({ kind: 'newBackup', src: srcGrant, dst: dstGrant, password })
    const back = await session.run({
      kind: 'restore',
      aux: backup.repoChoice?.token,
      dst: dstGrant,
      version: backup.id,
      password,
    })
    assert.ok(back.output)
    assert.deepEqual(compare(ref, await scan(back.output)).items, [])
    console.log('NTFS → APFS 复制、备份与恢复通过', r.counts)
  } finally {
    hd('detach', disk)
    clean = true
  }
  await mkdir(mp, { recursive: true })
  clean = false
  const second = plist.parse(
    hd(
      'attach',
      '-readonly',
      '-nobrowse',
      '-noautoopen',
      '-noautofsck',
      '-imagekey',
      'diskimage-class=CRawDiskImage',
      '-mountpoint',
      mp,
      '-plist',
      filename,
    ),
  ) as any
  const fresh = second['system-entities'].find((v: any) => v['mount-point'] === mp)['dev-entry']
  assert.match(fresh, /^\/dev\/disk\d+$/)
  try {
    const d = await describeMac(fresh.slice(5), await macInfo(fresh.slice(5)), [])
    assert.ok(d.connectionId && d.connectionId !== once)
    await assert.rejects(grants.resolve({ kind: 'copy', src: old, dst: where }, [d]), /变化/)
    const newer = (await grants.issue(mp, 'folder', [d])).token
    assert.equal((await grants.resolve({ kind: 'copy', src: newer, dst: where }, [d])).src, mp)
    console.log('PASS NTFS 同一路径卸载重挂，旧授权失效，重选可用')
  } finally {
    hd('detach', fresh)
    clean = true
  }
  assert.equal(await sum(), hash)
  console.log('PASS 原始 NTFS 镜像摘要未改变')
} finally {
  if (clean) await rm(root, { recursive: true, force: true })
  else console.log('保留临时镜像', root)
}

import { test } from 'node:test'
import assert from 'node:assert/strict'
import { resolve, join, basename } from 'node:path'
import { mkdir, realpath, mkdtemp, rm } from 'node:fs/promises'
import { tmpdir } from 'node:os'
import { execFileSync } from 'node:child_process'
import { randomBytes } from 'node:crypto'
import { createVault, backup } from '../src/core/vault.ts'
import { fixture } from './fixtures.ts'
import { Grants, runJob } from '../src/core/jobs.ts'
import type { Device } from '../src/core/volumes.ts'
import { scan, compare } from '../src/core/inventory.ts'
import { describeMac, macInfo } from '../src/core/native.ts'
import plist from 'plist'

test('只读仓库禁止追加，只允许系统确认只读后读取版本，不接受界面伪造只读标志', async t => {
  const { src, target } = await fixture(t)
  const d = {
    key: '1',
    mount: target,
    access: 'ro',
    external: true,
    uuid: 'abc',
    disk: 'disk2',
    device: 'disk2s1',
    protected: false,
    health: 'unknown',
    size: 100,
  } as Device
  const g = new Grants(),
    s = await g.issue(src, 'folder', [d]),
    r = await g.issue(target, 'folder', [d])
  await assert.rejects(g.resolve({ kind: 'backup', src: s.token, aux: r.token }, [d]), /只读/)
  const job = await g.resolve({ kind: 'versions', aux: r.token }, [d])
  assert.equal(job.readOnlyRepo, true)
  const local = await g.resolve({ kind: 'versions', aux: s.token, readOnlyRepo: true }, [d])
  assert.notEqual(local.readOnlyRepo, true)
})
test(
  '真实仓库在镜像卸载重挂成只读后可以列版本、验库、对照并恢复，不创建仓库锁文件',
  { skip: process.platform !== 'darwin' || process.env.DB_IMAGE_TESTS !== '1' },
  async t => {
    const { root, src, target } = await fixture(t)
    const dir = await mkdtemp(join(await realpath(tmpdir()), 'DiskBridge-ro-vault-'))
    const im = join(dir, 'vault.dmg')
    const hd = (...args: string[]) =>
      execFileSync('/usr/bin/hdiutil', args, { encoding: 'utf8', timeout: 120000 })
    hd(
      'create',
      '-size',
      '210m',
      '-type',
      'UDIF',
      '-layout',
      'GPTSPUD',
      '-fs',
      'APFS',
      '-nospotlight',
      '-volname',
      'DBRO',
      im,
    )
    const password = randomBytes(24).toString('hex')
    const env = { binary: resolve('.runtime/restic'), tempRoot: root }
    let name = '',
      version = ''
    for (const readonly of [false, true]) {
      const mp = join(dir, readonly ? 'ro' : 'rw')
      await mkdir(mp)
      const desc = plist.parse(
        hd(
          'attach',
          '-nobrowse',
          '-noautoopen',
          '-plist',
          '-mountpoint',
          mp,
          ...(readonly ? ['-readonly'] : []),
          im,
        ),
      ) as any
      const rows = desc['system-entities']
      const disk = rows.find((v: any) => v['content-hint'] === 'GUID_partition_scheme')['dev-entry']
      assert.match(disk, /^\/dev\/disk\d+$/)
      try {
        const v = rows.find((v: any) => v['mount-point'] === mp)
        assert.ok(v)
        const d = await describeMac(v['dev-entry'].slice(5), await macInfo(disk.slice(5)), [])
        if (!readonly) {
          const repo = await createVault(mp, password, env.binary)
          name = basename(repo)
          version = (await backup({ binary: env.binary, repo, password }, src)).id
        } else {
          assert.equal(d.access, 'ro')
          const repo = join(mp, name)
          const grants = new Grants()
          const aux = (await grants.issue(repo, 'folder', [d])).token
          const origin = (await grants.issue(src, 'folder', [d])).token
          const dest = (await grants.issue(target, 'folder', [d])).token
          const old = await scan(repo)
          for (const kind of ['versions', 'check', 'audit', 'restore'] as const) {
            const job = await grants.resolve({ kind, password, aux, src: origin, dst: dest, version }, [d])
            const result = await runJob(job, env)
            assert.equal(result.state, 'ok')
            if (kind === 'versions') assert.equal(result.versions?.[0].id, version)
            if (kind === 'restore')
              assert.equal(compare(await scan(src), await scan(result.output!)).count, 0)
          }
          assert.equal(compare(old, await scan(repo), true).count, 0)
        }
      } finally {
        hd('detach', disk)
      }
    }
    await rm(dir, { recursive: true, force: true })
  },
)

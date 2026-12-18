import { test } from 'node:test'
import { existsSync } from 'node:fs'
import assert from 'node:assert/strict'
import { mkdtemp, rm, mkdir, open, readdir } from 'node:fs/promises'
import { join } from 'node:path'
import { tmpdir } from 'node:os'
import { execFileSync } from 'node:child_process'
import plist from 'plist'
async function api() {
  assert.ok(existsSync('src/core/native.ts'), '系统枚举器尚未实现')
  return import('../src/core/native.ts')
}
test('只解析 USB 物理盘上的关联 APFS 容器，忽略 EFI 和伪造设备名', async () => {
  const { macChildren } = await api()
  const p = {
    DeviceIdentifier: 'disk5',
    Partitions: [
      { DeviceIdentifier: 'disk5s1', Content: 'EFI' },
      { DeviceIdentifier: 'disk5s2', Content: 'Apple_APFS' },
      { DeviceIdentifier: 'disk5s3', Content: 'Microsoft Basic Data' },
      { DeviceIdentifier: 'not-a-device', Content: 'Spoofed' },
    ],
  }
  const containers = [
    {
      PhysicalStores: [{ DeviceIdentifier: 'disk5s2' }],
      Volumes: [
        { DeviceIdentifier: 'disk7s1', Roles: [] },
        { DeviceIdentifier: 'disk7s2', Roles: ['Preboot'] },
      ],
    },
    {
      PhysicalStores: [{ DeviceIdentifier: 'disk9s2' }],
      Volumes: [{ DeviceIdentifier: 'disk10s1', Roles: [] }],
    },
  ]
  assert.deepEqual(macChildren(p, containers), [
    { id: 'disk7s1', roles: [] },
    { id: 'disk5s3', roles: [] },
  ])
  assert.deepEqual(macChildren({ DeviceIdentifier: 'disk3' }, []), [{ id: 'disk3', roles: [] }])
})
test('Windows GPT 数据盘仅显示数据分区，兼容 Windows Recovery 两种类型名', async () => {
  const { macChildren } = await api()
  for (const recovery of ['Windows Recovery', 'Windows Recovery Environment']) {
    const physical = {
      DeviceIdentifier: 'disk9',
      Partitions: [
        { DeviceIdentifier: 'disk9s1', Content: 'EFI' },
        { DeviceIdentifier: 'disk9s2', Content: 'Microsoft Reserved' },
        { DeviceIdentifier: 'disk9s3', Content: 'Microsoft Basic Data', VolumeName: 'Windows Recovery' },
        { DeviceIdentifier: 'disk9s4', Content: recovery },
      ],
    }
    assert.deepEqual(macChildren(physical, []), [{ id: 'disk9s3', roles: [] }])
  }
})
test('拒绝来自磁盘名称的命令参数与非白名单网址', async () => {
  const m = await api()
  assert.throws(() => m.externalLink('file:///tmp/mine' as never))
  assert.throws(() => m.externalLink('mac' as never), /不支持/)
  if (process.platform === 'darwin') assert.equal(await m.driverPath(), null)
  assert.match(m.externalLink('win'), /^https:\/\/github.com\/christofilojohn\/winapfs\//)
  await assert.rejects(m.macInfo('disk0; open -a Foo'), /设备/)
})
test(
  '临时 APFS 镜像原生读写、只读挂载状态与实际可用空间',
  { skip: process.platform !== 'darwin' || process.env.DB_IMAGE_TESTS !== '1' },
  async () => {
    const m = await api()
    const path = await mkdtemp(join(tmpdir(), 'db-netless-image-'))
    const image = join(path, 'fixture.dmg')
    const run = (...args: string[]) =>
      execFileSync('/usr/bin/hdiutil', args, { encoding: 'utf8', timeout: 60000 })
    run(
      'create',
      '-size',
      '144m',
      '-type',
      'UDIF',
      '-fs',
      'APFS',
      '-layout',
      'GPTSPUD',
      '-nospotlight',
      '-volname',
      '盘桥 实验',
      image,
    )
    for (const ro of [false, true]) {
      const mp = join(path, ro ? 'ro' : 'rw')
      await mkdir(mp)
      const info = plist.parse(
        run(
          'attach',
          '-nobrowse',
          '-noautoopen',
          '-plist',
          '-mountpoint',
          mp,
          ...(ro ? ['-readonly'] : []),
          image,
        ),
      ) as any
      const rows = info['system-entities']
      const disk = rows.find((x: any) => x['content-hint'] === 'GUID_partition_scheme')['dev-entry']
      assert.match(disk, /^\/dev\/disk\d+$/)
      try {
        const node = rows
          .find((x: any) => x['mount-point'])
          ['dev-entry'].split('/')
          .pop()
        const data = await m.macInfo(node)
        assert.equal(data.VolumeName, '盘桥 实验')
        const v = await m.describeMac(node, await m.macInfo(disk.slice(5)), [])
        assert.equal(v.format, 'APFS')
        assert.equal(v.access, ro ? 'ro' : 'rw')
        assert.ok((v.free || 0) > 0)
        if (!ro) {
          const src = join(path, 'source')
          await mkdir(src)
          const f = await open(join(src, 'test.mov'), 'wx')
          try {
            await f.truncate(167772160)
          } finally {
            await f.close()
          }
          const before = await readdir(mp)
          const { protectedCopy } = await import('../src/core/transfer.ts')
          await assert.rejects(protectedCopy(src, mp), /空间不足/)
          assert.deepEqual(await readdir(mp), before)
        }
      } finally {
        run('detach', disk)
      }
    }
    await rm(path, { recursive: true, force: true })
  },
)
test('Windows 探测使用固定只读脚本，读写选择依赖当前挂载状态', async () => {
  const m = await api()
  assert.match(m.WIN_QUERY, /Get-Disk/)
  assert.match(m.WIN_QUERY, /Get-StorageReliabilityCounter/)
  assert.doesNotMatch(
    m.WIN_QUERY,
    /Set-Disk|Clear-Disk|Initialize-Disk|Remove-|Repair-|Format-Volume|Invoke-Expression|Out-File/,
  )
})

test('IORegistry 只使用 BSD 设备名的唯一正整数标识，拒绝重复或异常数据', async () => {
  const m = await api()
  const ids = m.macMediaIds([
    { 'BSD Name': 'disk8s1', IORegistryEntryID: 4294991234 },
    { 'BSD Name': 'disk8s2', IORegistryEntryID: 342 },
    { 'BSD Name': 'disk8s2', IORegistryEntryID: 343 },
    { 'BSD Name': 'disk8s3', IORegistryEntryID: -1 },
    { 'BSD Name': 'bad-id', IORegistryEntryID: 345 },
    { 'BSD Name': 'disk8s4', IORegistryEntryID: '5' },
  ])
  assert.deepEqual([...ids], [['disk8s1', '4294991234']])
})

test('FSKit 的卷类型只报 NTFS 时，按设备和挂载路径识别盘屿', async () => {
  const { isVolisleMount } = await api()
  const row = '/dev/disk9s3 on /Volumes/Data A (volisle, local, noowners, fskit, mounted by test)'
  assert.equal(isVolisleMount('disk9s3', '/Volumes/Data A', row + '\n'), true)
  assert.equal(isVolisleMount('disk9s1', '/Volumes/Data A', row), false)
  assert.equal(isVolisleMount('disk9s3', '/Volumes/Data', row), false)
  assert.equal(isVolisleMount('disk9s3', '/Volumes/Data A', row.replace('volisle', 'ntfs')), false)
  assert.equal(isVolisleMount('disk9s3', '/Volumes/Data A', row + '\n' + row), false)
  assert.equal(isVolisleMount('disk9s3', '/Volumes/Data A', ''), false)
  assert.equal(isVolisleMount('disk9s3', '/Volumes/Data A\n', row), false)
})

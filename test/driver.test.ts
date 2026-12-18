import { test } from 'node:test'
import assert from 'node:assert/strict'
import { macVolume, deviceCommand, rematch, authorizePath } from '../src/core/volumes.ts'
import type { Device } from '../src/core/volumes.ts'

const token = '31032381-798B-4CBF-A8AC-95AA36F1E9F5'
const mount = '/Volumes/测试 Data'
const bsd = 'disk9s3'
const status = {
  token,
  bsd,
  mode: 'read-only',
  nextWrite: false,
  canGrant: true,
  reason: 'preference',
  writing: false,
} as const
function volume(writable = false): Device {
  return {
    ...macVolume(
      {
        DeviceIdentifier: bsd,
        VolumeUUID: '30924dfe-98fd-4520-a952-3f9956b88af5',
        FilesystemName: 'DiskBridge NTFS',
        FilesystemType: 'ntfs',
        MountPoint: mount,
        WritableVolume: writable,
        Size: 1024 * 1024 * 1024,
      },
      { DeviceIdentifier: 'disk9', Internal: false, BusProtocol: 'USB' },
    ),
    connectionId: '19923',
  }
}
test('盘桥 FSKit 从卷描述和精确挂载行识别，挂载行不提供读写授权', async () => {
  const d = volume()
  assert.equal(d.provider, '盘桥 NTFS')
  const m = await import('../src/core/driver.ts')
  const entry = '/dev/' + bsd + ' on ' + mount + ' (diskbridgentfs, local, read-only, fskit)'
  assert.equal(m.mountProvider(bsd, mount, entry), '盘桥 NTFS')
  assert.equal(m.mountProvider(bsd, mount, entry.replace('diskbridgentfs', 'volisle')), 'Volisle')
  for (const line of [
    entry + '\n' + entry,
    entry.replace('ntfs,', 'ntfs2,'),
    entry.replace('disk9', 'disk10'),
    entry.replace('Data', 'Data 2'),
  ])
    assert.equal(m.mountProvider(bsd, mount, line), undefined)
  assert.throws(() => deviceCommand(d, 'write', 'darwin'))
})

test('盘桥 NTFS 仅允许为当前只读挂载设置下次写入，不使用 Windows 工具', async () => {
  const m = await import('../src/core/driver.ts')
  const d = m.withSession(volume(), status)
  assert.deepEqual(deviceCommand(d, 'write', 'darwin'), {
    tool: 'diskbridge',
    args: ['allow', bsd, mount, token],
  })
  assert.throws(() => authorizePath(mount, [d], true))
  for (const fields of [
    { health: 'warning' as const },
    { protected: true },
    { external: false },
    { mount: '/Users/a' },
    { connectionId: undefined },
    { provider: 'Volisle' },
    { format: 'APFS' },
    { device: 'disk10s1' },
  ])
    assert.throws(() => deviceCommand({ ...d, ...fields }, 'write', 'darwin'))
  for (const fields of [
    { bsd: 'disk9s2' },
    { reason: 'check:dirty' },
    { nextWrite: true },
    { token: 'fake' },
    { canGrant: false },
    { mode: 'stopped' },
    { writing: true },
  ])
    assert.throws(() => deviceCommand(m.withSession(volume(), { ...status, ...fields }), 'write', 'darwin'))
  const pending = m.withSession(volume(), { ...status, nextWrite: true })
  assert.deepEqual(deviceCommand(pending, 'readonly', 'darwin').args, ['revoke', bsd, mount, token])
  assert.throws(() => rematch(d, [pending]))
  assert.throws(() =>
    rematch(d, [m.withSession(volume(), { ...status, token: 'FF032381-798B-4CBF-A8AC-95AA36F1E9F5' })]),
  )
  assert.throws(() => deviceCommand(d, 'write', 'win32'))
})
test('盘桥拒绝未知写入状态、引擎锁定和系统挂载权限冲突', async () => {
  const m = await import('../src/core/driver.ts')
  const active = { token, bsd, mode: 'read-write', canGrant: false, writing: false, nextWrite: true }
  const ready = m.withSession(volume(true), active)
  assert.doesNotThrow(() => authorizePath(mount, [ready], true))
  assert.throws(() => authorizePath(mount, [volume(true)], true))
  const stopping = m.withSession(volume(true), { ...active, nextWrite: false })
  assert.throws(() => authorizePath(mount, [stopping], true))
  for (const v of [
    null,
    {},
    status,
    { ...active, mode: 'stopped' },
    { ...active, bsd: 'disk8s3' },
    { ...active, reason: 'check:dirty' },
  ])
    assert.throws(() => authorizePath(mount, [m.withSession(volume(true), v)], true))
  assert.match(
    m.withSession(volume(), { ...status, reason: 'check:hibernated', canGrant: false }).note,
    /休眠/,
  )
  assert.match(m.withSession(volume(true), { ...active, recovery: 'interrupted' }).note, /中断/)
})

test('连接速度按硬盘对应的 USB 端口匹配，不猜测同名设备或主机带宽', async () => {
  const { usbSpeed } = await import('../src/core/driver.ts')
  const device = { BusProtocol: 'USB', DeviceTreePath: 'IODeviceTree:/arm@10100000/port@00100000' }
  const n = { _name: 'NVME USB3.2', USBKeyLocationID: '0x00100000', USBDeviceKeyLinkSpeed: '480 Mb/s' }
  const m = { ...n, USBKeyLocationID: '0x00200000', USBDeviceKeyLinkSpeed: '10 Gb/s' }
  assert.equal(usbSpeed(device, [{ _items: [m, n] }]), '480 Mb/s')
  assert.equal(usbSpeed({ ...device, DeviceTreePath: 'bus@00200000' }, [{ _items: [m, n] }]), '10 Gb/s')
  assert.equal(usbSpeed(device, [m]), undefined)
  assert.equal(usbSpeed(device, [n, n]), undefined)
  assert.equal(usbSpeed(device, [{ ...n, USBDeviceKeyLinkSpeed: 'NVME USB3.2' }]), undefined)
  assert.equal(usbSpeed({ ...device, BusProtocol: 'PCI-Express' }, [n]), undefined)
})

test('FSKit 省略文件系统名称时只用精确挂载记录补全，仍保留保护状态', () => {
  const bare = { DeviceIdentifier: bsd, MountPoint: mount, WritableVolume: false, Size: 2 ** 30 }
  const disk = { DeviceIdentifier: 'disk9', Internal: false, BusProtocol: 'USB' }
  const row = '/dev/' + bsd + ' on ' + mount + ' (diskbridgentfs, local, read-only, fskit)'
  const found = macVolume(bare, disk, [], row)
  assert.equal(found.format, 'NTFS')
  assert.equal(found.provider, '盘桥 NTFS')
  assert.equal(found.access, 'ro')
  assert.equal(found.protected, false)
  assert.throws(() => deviceCommand(found, 'write', 'darwin'))
  assert.equal(macVolume(bare, disk, [], row.replace('Data', 'Data 2')).protected, true)
  assert.equal(macVolume(bare, disk, [], row + '\n' + row).protected, true)
  assert.equal(macVolume(bare, disk, ['Recovery'], row).protected, true)
  assert.equal(macVolume({ ...bare, Locked: true }, disk, [], row).protected, true)
  assert.equal(macVolume({ ...bare, FilesystemType: 'apfs' }, disk, [], row).format, 'APFS')
})

test('实盘 FSKit 的 MS-DOS 回退只在对应的盘桥挂载时更正，写入仍需当前会话', async () => {
  const { withSession } = await import('../src/core/driver.ts')
  const id = { DeviceIdentifier: 'disk9', Internal: false, BusProtocol: 'USB' }
  const v = {
    DeviceIdentifier: bsd,
    MountPoint: mount,
    FilesystemType: 'msdos',
    FilesystemName: 'MS-DOS',
    Content: 'Microsoft Basic Data',
    Size: 255693160448,
    WritableVolume: true,
    DiskUUID: '30924dfe-98fd-4520-a952-3f9956b88af5',
  }
  const row =
    '/dev/' + bsd + ' on ' + mount + ' (diskbridgentfs, local, nodev, nosuid, noowners, noatime, fskit)'
  const found = macVolume(v, id, [], row)
  assert.equal(found.format, 'NTFS')
  assert.equal(found.provider, '盘桥 NTFS')
  assert.throws(() => authorizePath(mount, [found], true))
  assert.equal(withSession(found, null).access, 'unknown')
  assert.equal(macVolume({ ...v, WritableVolume: false }, id, [], row).access, 'ro')
  assert.equal(macVolume({ ...v, Locked: true }, id, [], row).protected, true)
  assert.equal(macVolume(v, id, ['Recovery'], row).protected, true)
  for (const other of [
    '',
    row.replace('diskbridgentfs', 'msdos'),
    row.replace('Data', 'Data 2'),
    row.replace('s3', 's4'),
    row + '\n' + row,
  ])
    assert.equal(macVolume(v, id, [], other).format, 'FAT32')
  assert.equal(macVolume({ ...v, FilesystemType: 'apfs' }, id, [], row).format, 'APFS')
  assert.equal(macVolume({ ...v, FilesystemType: 'exfat' }, id, [], row).format, 'exFAT')
})

test('自研扩展拒写时显示实际原因，禁用错误的写入授权', async () => {
  const m = await import('../src/core/driver.ts')
  for (const [reason, expected] of [
    ['check:hibernation', /休眠/],
    ['resource', /写保护|只读资源/],
    ['group', /授权目录/],
    ['check:scope', /外接|内置/],
    ['check:preference', /偏好|设置/],
    ['check:log', /日志/],
    ['check:layout', /布局/],
    ['check:boot', /引导扇区/],
    ['check:mirror', /镜像/],
    ['journal:conflict', /日志/],
  ] as const) {
    const d = m.withSession(volume(), { ...status, reason, canGrant: false })
    assert.match(d.note, expected)
    assert.equal(d.access, 'ro')
    assert.throws(() => m.sessionCommand(d, true))
  }
})

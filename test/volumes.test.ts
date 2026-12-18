import { test } from 'node:test'
import assert from 'node:assert/strict'
import { existsSync } from 'node:fs'
import { join } from 'node:path'
import { fixture } from './fixtures.ts'
async function api() {
  assert.ok(existsSync('src/core/volumes.ts'), '挂载和健康策略尚未实现')
  return import('../src/core/volumes.ts')
}
const key = '6e6234ff-d096-48e3-9651-255ba602cf74'
const base = {
  DeviceIdentifier: 'disk42s1',
  VolumeName: '影像库',
  VolumeUUID: key,
  FilesystemType: 'ntfs',
  MountPoint: '/Volumes/影像库',
  WritableMedia: true,
  WritableVolume: false,
  Size: 50000000,
}
const drive = {
  DeviceIdentifier: 'disk42',
  Internal: false,
  SMARTStatus: 'Not Supported',
  BusProtocol: 'USB',
  MediaName: 'Example USB',
}
test('Mac 内置 NTFS 只读与第三方已接管卷分开识别', async () => {
  const m = await api()
  const ro = m.macVolume(base, drive)
  assert.equal(ro.access, 'ro')
  assert.equal(ro.format, 'NTFS')
  assert.equal(ro.health, 'unknown')
  assert.equal(ro.external, true)
  const rw = m.macVolume({ ...base, FilesystemType: 'volisle', WritableVolume: true }, drive)
  assert.equal(rw.access, 'rw')
  assert.equal(rw.format, 'NTFS')
  assert.equal(m.macVolume({ ...base, WritableVolume: undefined }, drive).access, 'unknown')
  assert.equal(m.macVolume({ ...base, MountPoint: undefined }, drive).access, 'offline')
  assert.equal(m.macVolume({ ...base, WritableVolume: true, WritableMedia: false }, drive).access, 'ro')
})
test('磁盘异常、只读或未知状态禁止写入，演练文件夹允许，检查仅用只读参数', async t => {
  const m = await api()
  const { src } = await fixture(t)
  const ro = m.macVolume({ ...base, MountPoint: src }, drive)
  assert.throws(() => m.authorizePath(join(src, '文档'), [ro], true), /只读/)
  assert.doesNotThrow(() => m.authorizePath(src, [ro], false))
  assert.throws(() => m.authorizePath(src, [{ ...ro, access: 'unknown' }], true), /未确认/)
  const bad = m.macVolume(
    { ...base, MountPoint: src, WritableVolume: true },
    { ...drive, SMARTStatus: 'Failing' },
  )
  assert.equal(bad.health, 'warning')
  assert.throws(() => m.authorizePath(src, [bad], true), /异常/)
  assert.doesNotThrow(() => m.authorizePath(src + '二', [bad], true))
  assert.throws(() => m.deviceCommand(ro, 'verify', 'darwin'), /Windows/)
  const apfs = m.macVolume({ ...base, FilesystemType: 'apfs', WritableVolume: true }, drive)
  assert.deepEqual(m.deviceCommand(apfs, 'verify', 'darwin').args, ['verifyVolume', 'disk42s1'])
  assert.deepEqual(m.deviceCommand(apfs, 'eject', 'darwin').args, ['eject', 'disk42'])
})
test('仅外置独立卷可执行动作，阻止错误的标识、热拔插替换和内部盘', async () => {
  const m = await api()
  const a = m.macVolume(base, drive)
  assert.throws(() => m.deviceCommand({ ...a, external: false }, 'eject', 'darwin'), /外置/)
  assert.throws(() => m.deviceCommand({ ...a, device: '-force' }, 'eject', 'darwin'), /设备/)
  assert.throws(() => m.rematch(a, [{ ...a, uuid: 'another' }]), /已变化/)
  assert.throws(() => m.rematch(a, [a, a]), /已变化/)
  assert.throws(() => m.rematch(a, [{ ...a, access: 'rw' }]), /已变化/)
  assert.equal(m.rematch(a, [a]).uuid, a.uuid)
})
test('WinAPFS 命令输出含中文和空格，正确绑定 USB 磁盘、UUID 与读写限制', async () => {
  const m = await api()
  const text =
    '家庭 照片           K:  mounted   ro  ' +
    key +
    '  \\\\.\\PhysicalDrive3  # read-only: unclean volume\r\ndisk writes not allowed (winapfs service config AllowDiskWrites 1)\r\n'
  const w = m.parseWinService(text)
  assert.equal(w.allowWrite, false)
  assert.equal(w.rows[0].label, '家庭 照片')
  assert.equal(w.rows[0].disk, 3)
  assert.equal(w.rows[0].letter, 'K:')
  const hardware = [
    { number: 3, external: true, boot: false, health: 'Healthy', size: 20000, bus: 'USB', volumes: [] },
  ]
  const [vol] = m.windowsVolumes(hardware, w)
  assert.equal(vol.access, 'ro')
  assert.equal(vol.format, 'APFS')
  assert.equal(vol.health, 'warning')
  assert.deepEqual(m.deviceCommand(vol, 'verify', 'win32').args, ['ctl', 'verify', key])
  assert.throws(() => m.deviceCommand(vol, 'write', 'win32'))
  assert.deepEqual(m.windowsVolumes([{ ...hardware[0], boot: true }], w), [])
  const on = m.parseWinService(
    text
      .replace('  # read-only: unclean volume', '')
      .replace('not allowed (winapfs service config AllowDiskWrites 1)', 'allowed (AllowDiskWrites=1)'),
  )
  const [ok] = m.windowsVolumes(hardware, on)
  assert.deepEqual(m.deviceCommand(ok, 'write', 'win32').args, ['ctl', 'set', key, 'ReadWrite', '1'])
  assert.throws(() => m.deviceCommand({ ...ok, uuid: 'X:; bad' }, 'eject', 'win32'))
})
test('Windows 普通盘只调用无修复参数的检查，USB 不透传硬盘状态时标未知', async () => {
  const m = await api()
  const [vol] = m.windowsVolumes([
    {
      number: 4,
      external: true,
      boot: false,
      bus: 'USB',
      health: 'Healthy',
      volumes: [
        { format: 'NTFS', letter: 'H:', name: 'NAS', size: 40960, free: 37682, readOnly: false, uuid: key },
      ],
    },
  ])
  assert.equal(vol.access, 'rw')
  assert.equal(vol.health, 'unknown')
  assert.equal(vol.mount, 'H:\\')
  assert.deepEqual(m.deviceCommand(vol, 'verify', 'win32').args, ['H:'])
  assert.throws(() => m.deviceCommand({ ...vol, device: '%temp%' }, 'verify', 'win32'))
})
test('受保护 APFS 系统角色、备份卷与设备读写故障永不允许写', async () => {
  const m = await api()
  for (const role of ['Backup', 'Preboot', 'System', 'Recovery', 'VM']) {
    const v = m.macVolume({ ...base, WritableVolume: true, FilesystemType: 'apfs' }, drive, [role])
    assert.throws(() => m.authorizePath(v.mount, [v], true))
  }
  const w = m.parseWinService(
    'Copy  E:  mounted   rw  ' +
      key +
      '  \\\\.\\PhysicalDrive7  # I/O error: writes blocked\ndisk writes allowed (AllowDiskWrites=1)',
  )
  const [vol] = m.windowsVolumes([{ number: 7, external: true, volumes: [] }], w)
  assert.throws(() => m.authorizePath(vol.mount, [vol], true), /异常/)
})

test('旧式 NTFS 无 UUID 时绑定 macOS 本次设备连接，复用相同盘号也不会复用授权', async () => {
  const m = await api()
  const d = m.macVolume({ ...base, VolumeUUID: undefined }, drive)
  assert.throws(() => m.rematch(d, [d]))
  const once = { ...d, connectionId: '430000000' }
  assert.equal(m.rematch(once, [once]).access, 'ro')
  assert.deepEqual(m.deviceCommand(once, 'eject', 'darwin').args, ['eject', 'disk42'])
  assert.throws(() => m.rematch(once, [{ ...once, connectionId: '430000001' }]), /变化/)
  assert.throws(() => m.rematch(once, [d]), /变化/)
  assert.throws(() => m.deviceCommand(once, 'eject', 'win32'))
  const withUUID = { ...once, uuid: key }
  assert.throws(() => m.rematch(withUUID, [{ ...withUUID, connectionId: '430000002' }]), /变化/)
})

test('优先识别 FSKit 报告的盘屿 NTFS，未知格式和硬件写保护不能冒充可写卷', async () => {
  const m = await api()
  const known = m.macVolume(
    {
      ...base,
      WritableVolume: true,
      FilesystemType: 'fskit',
      FilesystemName: '盘屿 NTFS',
      FileSystemPersonality: 'Volisle',
    },
    drive,
  )
  assert.equal(known.format, 'NTFS')
  assert.equal(known.provider, 'Volisle')
  assert.equal(m.macVolume({ ...base, WritableVolume: true, ReadOnlyVolume: true }, drive).access, 'ro')
  const unknown = m.macVolume({ ...base, FilesystemType: '', WritableVolume: true }, drive)
  assert.throws(() => m.authorizePath(unknown.mount, [unknown], true), /格式|受保护/)
})
test('写入请求后严格验证本卷，驱动降级只读时撤销本次写偏好，换盘后不发第二次请求', async () => {
  const m = await api()
  const [v] = m.windowsVolumes([{ number: 4, external: true, volumes: [] }], {
    allowWrite: true,
    rows: [{ label: 'Demo', uuid: key, letter: 'K:', note: '', disk: 4, state: 'mounted', mode: 'ro' }],
  })
  const calls: string[][] = []
  const request = async (cmd: string[]) => {
    calls.push(cmd)
  }
  const rw = { ...v, access: 'rw' as const }
  assert.equal(await m.switchWinMode(v, 'write', request, async () => [rw]), 'rw')
  assert.deepEqual(calls, [['ctl', 'set', key, 'ReadWrite', '1']])
  calls.length = 0
  await assert.rejects(
    m.switchWinMode(v, 'write', request, async () => [v]),
    /撤销/,
  )
  assert.deepEqual(
    calls.map(c => c.at(-1)),
    ['1', '0'],
  )
  calls.length = 0
  await assert.rejects(
    m.switchWinMode(v, 'write', request, async () => [{ ...v, disk: 'PhysicalDrive5' }]),
    /未确认|变化/,
  )
  assert.equal(calls.length, 1)
  calls.length = 0
  await assert.rejects(
    m.switchWinMode(v, 'write', request, async () => [rw, rw]),
    /未确认|重复/,
  )
  assert.equal(calls.length, 1)
  assert.equal(await m.switchWinMode(rw, 'readonly', request, async () => [v]), 'ro')
})

test('winapfs 的卷模式与实体盘授权不一致时禁止写文件，仍可切回只读', async () => {
  const m = await api()
  const media = [{ number: 7, external: true, volumes: [] }]
  const service = m.parseWinService('Photo  E:  mounted   rw  ' + key + '  \\\\.\\PhysicalDrive7')
  const [stale] = m.windowsVolumes(media, service)
  assert.equal(stale.access, 'rw')
  assert.throws(() => m.authorizeDestination('E:\\data', [stale], 'win32'), /授权|受保护/)
  assert.doesNotThrow(() => m.authorizePath(stale.mount, [stale], false))
  assert.deepEqual(m.deviceCommand(stale, 'readonly', 'win32').args, ['ctl', 'set', key, 'ReadWrite', '0'])
  const [active] = m.windowsVolumes(media, { ...service, allowWrite: true })
  assert.doesNotThrow(() => m.authorizeDestination('E:\\data', [active], 'win32'))
  assert.throws(() => m.rematch(active, [stale]), /已变化/)
  assert.throws(() => m.rematch(active, [{ ...active, provider: 'Windows' }]), /已变化/)
  assert.throws(
    () =>
      m.authorizeDestination(
        'E:\\data',
        [active, { ...active, disk: 'PhysicalDrive9', mount: 'e:\\' }],
        'win32',
      ),
    /重复|冲突/,
  )
})

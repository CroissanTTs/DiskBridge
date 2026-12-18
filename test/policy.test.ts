import assert from 'node:assert/strict'
import test from 'node:test'
import { join } from 'node:path'
import { symlink, writeFile } from 'node:fs/promises'
import { existsSync } from 'node:fs'
import { fixture } from './fixtures.ts'
import { checkBinary, checkPayload, drivers, verifyWinTools } from '../src/core/packages.ts'
import { externalLink } from '../src/core/native.ts'
import { authorizeDestination, deviceCommand, windowsVolumes, parseWinService } from '../src/core/volumes.ts'
import { Session, Journal } from '../src/core/session.ts'
import type { Device, InventoryState } from '../src/core/volumes.ts'

test('安装包校验按来源和内容核对，拒绝伪造名称、链接和未支持平台', async t => {
  const { root } = await fixture(t)
  const file = join(root, drivers.win.name)
  const alias = join(root, 'alias.exe')
  await writeFile(file, 'not an installer')
  await symlink(file, alias)
  await assert.rejects(checkPayload(file, 'win'), /不匹配/)
  await assert.rejects(checkPayload(alias, 'win'), /链接/)
  await assert.rejects(checkPayload(file, 'other' as never))
  assert.deepEqual(Object.keys(drivers), ['win'])
  await assert.rejects(checkPayload(file, 'mac' as never), /不支持/)
  for (const which of ['win'] as const) {
    assert.equal(externalLink(which), drivers[which].page)
    assert.match(drivers[which].hash, /^[0-9a-f]{64}$/)
    const f = join('.runtime/drivers', drivers[which].name)
    if (existsSync(f)) {
      assert.equal((await checkPayload(f, which)).sha256, drivers[which].hash)
      await assert.rejects(checkPayload(f, 'mac' as never), /不支持/)
    }
  }
})
test('未识别的盘符、网络共享及失联挂载点禁止写入，允许普通本机目录', () => {
  assert.throws(() => authorizeDestination('G:\\Photos', [], 'win32', ['C:\\']), /未确认|无法确认/)
  assert.throws(() => authorizeDestination('\\\\server\\archive', [], 'win32', ['C:\\']), /本机|无法确认/)
  assert.throws(() => authorizeDestination('/Volumes/OldDrive/data', [], 'darwin'), /未确认|无法确认/)
  assert.doesNotThrow(() => authorizeDestination('C:\\Users\\Me', [], 'win32', ['C:\\']))
  assert.doesNotThrow(() => authorizeDestination('D:\\Data', [], 'win32', ['C:\\', 'D:\\']))
  assert.doesNotThrow(() => authorizeDestination('/Users/me/Volumes', [], 'darwin'))
  const d = { mount: 'G:\\', access: 'ro' } as Device
  assert.throws(() => authorizeDestination('G:\\images', [d], 'win32', ['G:\\']), /只读/)
})
test('同一物理设备的不同卷也给出备份风险提示', async t => {
  const { src, target, root } = await fixture(t)
  const disk = {
    disk: 'disk5',
    size: 70123,
    access: 'rw',
    format: 'exFAT',
    health: 'unknown',
    protected: false,
    external: true,
  } as const
  const devices = [src, target].map(
    (mount, i) => ({ ...disk, mount, key: 'vol' + i, uuid: 'id' + i, device: 'p' + i }) as Device,
  )
  const inventory: InventoryState = {
    drives: devices,
    platform: 'darwin',
    checkedAt: '',
    alerts: [],
    driverInstalled: false,
  }
  const session = new Session({ binary: '', tempRoot: root }, new Journal(root), async () => inventory)
  const input = await session.choose(src, 'folder'),
    output = await session.choose(target, 'folder')
  const r = await session.run({ kind: 'copy', src: input.token, dst: output.token })
  assert.equal(r.samePhysicalDisk, true)
})
test('winapfs 对普通已卸载卷允许重新挂载，异常、加密或禁用卷保留保护', () => {
  const id = '11223344-5566-7788-99aa-bbccddeeff00'
  const vol = (state: string, note: string) => {
    const service = parseWinService(
      'Photo Archive  -   ' +
        state +
        '  -   ' +
        id +
        '  \\\\.\\PhysicalDrive3  # ' +
        note +
        '\r\ndisk writes allowed (AllowDiskWrites=1)\r\n',
    )
    return windowsVolumes([{ number: 3, external: true, volumes: [] }], service)[0]
  }
  const v = vol('unmounted', 'unmounted; mount it again from the menu, or reconnect the disk')
  assert.deepEqual(deviceCommand(v, 'mount', 'win32').args, ['ctl', 'mount', id])
  assert.deepEqual(deviceCommand(v, 'eject', 'win32').args, ['ctl', 'eject', id])
  assert.throws(() =>
    deviceCommand(vol('locked', 'encrypted: unlock it with its password'), 'mount', 'win32'),
  )
  assert.throws(() => deviceCommand(vol('failed', 'error'), 'mount', 'win32'))
  assert.throws(() => deviceCommand(vol('disabled', 'not mounted automatically'), 'mount', 'win32'))
})

test('拒绝与固定版不符的辅助程序，即使文件名完全相同也不能运行', async t => {
  const { root } = await fixture(t)
  await writeFile(join(root, 'winapfs.exe'), 'not a driver')
  await writeFile(join(root, 'winapfs-tray.exe'), 'fake')
  await assert.rejects(verifyWinTools(root), /版本|校验/)
  await assert.rejects(checkBinary(join(root, 'winapfs.exe'), '0'.repeat(64)), /校验/)
})

import { test } from 'node:test'
import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import { resolve } from 'node:path'
import { distribution, requireUnsignedPE, safeEntries } from '../scripts/distribution.ts'

test('公开打包不触碰本机签名版，只有显式开发选项才包含扩展', () => {
  const pub = distribution([])
  assert.equal(pub.development, false)
  assert.equal(pub.output, resolve('.work/public'))
  assert.equal(pub.mac, 'mac-arm64-files')
  const dev = distribution(['--local-development'])
  assert.equal(dev.development, true)
  assert.equal(dev.output, resolve('dist'))
  assert.equal(dev.mac, 'mac-arm64')
  for (const args of [['--sign'], ['--local-development', 'oops'], ['../dist'], ['--local-dev']]) {
    assert.throws(() => distribution(args))
  }
})

test('公开包拒绝描述文件、应用扩展、目录穿越、密钥与私有测试数据', () => {
  const name = 'DiskBridge-0.3.0-mac-arm64-files'
  const legal = [name + '/.runtime/Electron.app/Contents/MacOS/Electron', name + '/启动盘桥.command']
  assert.doesNotThrow(() => safeEntries(legal, name))
  for (const path of [
    'a.provisionprofile',
    'test.mobileprovision',
    'DiskBridgeNTFS.appex/a',
    'a.P12',
    'a.pem',
    '本地留存/secret',
    '../hidden',
    '../win',
    '../.scratch/1',
    '.git/index',
    'drive.ntfs',
    'a.key',
    'DiskBridgeControl',
    'x/../x',
    'C:\\q',
    '../q',
  ]) {
    assert.throws(() => safeEntries([...legal, name + '/' + path], name))
  }
  for (const extra of ['outside', '/absolute', legal[0], name + '/启动盘桥.command\ntext']) {
    assert.throws(() => safeEntries([...legal, extra], name))
  }
})

test('Windows 主程序必须为未带证书表的 PE32+ 可执行文件', () => {
  const b = Buffer.alloc(512)
  b.write('MZ')
  b.writeUInt32LE(64, 0x3c)
  b.write('PE\0\0', 64)
  b.writeUInt16LE(0x8664, 68)
  b.writeUInt16LE(240, 84)
  b.writeUInt16LE(0x20b, 88)
  b.writeUInt32LE(16, 88 + 108)
  assert.doesNotThrow(() => requireUnsignedPE(b))
  for (const offset of [0, 64, 68, 84, 88, 88 + 108, 88 + 112 + 32, 88 + 112 + 36]) {
    const invalid = Buffer.from(b)
    invalid.writeUInt16LE(offset === 0 ? 0 : 1, offset)
    assert.throws(() => requireUnsignedPE(invalid))
  }
  assert.throws(() => requireUnsignedPE(b.subarray(0, 230)))
})

test('Mac 文件工具入口仅启动本地文件工具，不调用签名服务和设备工具', () => {
  const script = readFileSync('scripts/files.command', 'utf8')
  assert.match(script, /shasum/)
  assert.match(script, /app\.asar/)
  assert.doesNotMatch(script, /\b(?:sudo|codesign|xattr|spctl|diskutil|hdiutil|curl|osascript)\b/)
})

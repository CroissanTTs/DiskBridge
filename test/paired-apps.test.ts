import assert from 'node:assert/strict'
import test from 'node:test'
import { controlFor } from '../src/core/native.ts'

test('optional file tools only use the exact adjacent native application', () => {
  const root = '/Applications/外接 硬盘'
  const exe = '/DiskBridgeTools.app/Contents/MacOS/DiskBridgeTools'
  assert.equal(controlFor(root + exe), root + '/DiskBridge.app/Contents/Helpers/DiskBridgeControl')
  for (const path of [
    '.' + exe,
    root + '/../' + exe,
    root + '/./X' + exe,
    root + '/X' + exe + '/bad',
    root + exe + '-dev',
    root + '/Bad.app/Contents/MacOS/DiskBridgeTools',
    root + '/DiskBridge.app/Contents/Helpers' + exe,
    root + '/t\nt' + exe,
    root + exe.replace('MacOS', 'Resources'),
  ]) {
    assert.equal(controlFor(path), undefined, path)
  }
})

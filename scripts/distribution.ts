// Copyright DiskBridge contributors. SPDX-License-Identifier: MIT
import assert from 'node:assert/strict'
import { resolve } from 'node:path'

export function distribution(args: string[]) {
  const development = args.length === 1 && args[0] === '--local-development'
  assert.ok(development || args.length === 0, '未知打包参数')
  return {
    development,
    output: resolve(development ? 'dist' : '.work/public'),
    mac: development ? 'mac-arm64' : 'mac-arm64-files',
  }
}

// A release archive has a single root. Never accept build secrets or volume evidence.
export function safeEntries(entries: string[], root: string) {
  assert.ok(entries.length > 0)
  const seen = new Set<string>()
  for (const entry of entries) {
    const name = entry.replace(/\/$/, '')
    assert.ok(name === root || name.startsWith(root + '/'), 'unexpected archive root')
    assert.doesNotMatch(name, /[\\:\p{Cc}\p{Cf}]/u)
    for (const piece of name.split('/')) {
      assert.ok(piece && piece !== '.' && piece !== '..')
      assert.doesNotMatch(
        piece,
        /^(?:\.git|\.scratch|\.work|\.env|本地留存|跨电脑演练|DiskBridgeControl|DiskBridgeNTFS)$/i,
      )
      assert.doesNotMatch(
        piece,
        /\.(?:provisionprofile|mobileprovision|p12|pem|key|p8|pfx|appex|ntfs|img|dmg|ips|log)$/i,
      )
    }
    const key = name.normalize('NFD').toLowerCase()
    assert.ok(!seen.has(key), 'duplicate archive entry')
    seen.add(key)
  }
}

// PE32+ data directory #4 is the Authenticode certificate table.
export function requireUnsignedPE(bytes: Buffer) {
  assert.equal(bytes.toString('ascii', 0, 2), 'MZ')
  const pe = bytes.readUInt32LE(0x3c)
  assert.ok(pe >= 64 && pe + 24 <= bytes.length)
  assert.equal(bytes.readUInt32LE(pe), 0x4550)
  assert.equal(bytes.readUInt16LE(pe + 4), 0x8664)
  const opt = pe + 24
  const size = bytes.readUInt16LE(pe + 20)
  assert.ok(size >= 152 && opt + size <= bytes.length)
  assert.equal(bytes.readUInt16LE(opt), 0x20b)
  assert.ok(bytes.readUInt32LE(opt + 108) >= 5)
  assert.equal(bytes.readBigUInt64LE(opt + 112 + 4 * 8), 0n, 'Windows 主程序带有证书表')
}

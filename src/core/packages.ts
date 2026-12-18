import { basename, join } from 'node:path'
import { BLOCK, examine, hashFile } from './inventory.ts'

export type Host = 'win'
export const drivers = {
  win: {
    name: 'winapfs-0.8.0-x64-setup.exe',
    size: 4052807,
    hash: '7f1b1253d06d82dc0bb1d6b300edfac7ecf8774d3863e250c2536b194c1bdfea',
    page: 'https://github.com/christofilojohn/winapfs/releases/tag/v0.8.0',
    extension: 'exe',
    title: 'winapfs 0.8.0 x64',
  },
} as const
export function profile(which: Host) {
  if (!Object.hasOwn(drivers, which)) throw new Error('不支持的外部链接或安装包')
  return drivers[which]
}
export async function checkPayload(path: string, which: Host) {
  const expected = profile(which),
    invalid = '安装包与指定版本不匹配。请勿运行，请从项目发布页重新获取 ' + expected.name
  const info = await examine(path)
  if (!info.isFile() || info.size !== BigInt(expected.size)) throw new Error(invalid)
  const digest = await hashFile(path, info, Buffer.allocUnsafe(BLOCK))
  if (digest !== expected.hash) throw new Error(invalid)
  return { sha256: digest, name: basename(path), title: expected.title }
}
export async function checkBinary(path: string, expected: string) {
  const s = await examine(path)
  if (
    !s.isFile() ||
    s.size > 64n * 1024n * 1024n ||
    (await hashFile(path, s, Buffer.allocUnsafe(BLOCK))) !== expected
  )
    throw new Error('随附的 restic 文件校验失败，已阻止启动。请重新解压完整应用。')
}

// These two exact payloads were extracted without execution from the
// winapfs 0.8.0 MSI. It is byte-identical inside the published x64 bundle.
export async function verifyWinTools(folder: string) {
  for (const [name, size, sum] of [
    ['winapfs.exe', 1109504, 'ff0baf95da299a3bafa1830188116cd4f6c5e717c740935337ddf6754372fb81'],
    ['winapfs-tray.exe', 491008, '685317098ef8b1d195e52ff52f5392cec86ca2316e34c14aa38a98b9cffe4dec'],
  ] as const) {
    try {
      const path = join(folder, name)
      const info = await examine(path)
      if (
        !info.isFile() ||
        info.size !== BigInt(size) ||
        (await hashFile(path, info, Buffer.allocUnsafe(BLOCK))) !== sum
      )
        throw new Error()
    } catch {
      throw new Error('winapfs 辅助程序未通过 0.8.0 版本校验，已禁用自动调用。请检查安装来源和版本。')
    }
  }
}

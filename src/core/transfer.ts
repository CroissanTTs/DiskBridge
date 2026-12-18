import { constants } from 'node:fs'
import { mkdir, open, stat, statfs, unlink, realpath } from 'node:fs/promises'
import { basename, dirname, extname, join } from 'node:path'
import { createHash, randomBytes } from 'node:crypto'
import {
  alignReadback,
  BLOCK,
  compare,
  decode,
  distinct,
  EMPTY,
  encode,
  examine,
  folder,
  inside,
  nameRisks,
  report,
  scan,
  stamp,
  stats,
} from './inventory.ts'
import type { Inventory, Work } from './inventory.ts'

export const MAX_MANIFEST = 256 * 1024 * 1024
// FileHandle.utimes accepts seconds with fractions. Date would truncate to
// milliseconds. Node treats a negative number as "now", so use Date before 1970.
export function fileTime(ns: bigint) {
  if (ns < 0n) return new Date(Number(ns / 1_000_000n))
  return Number(ns / 1_000_000_000n) + Number(ns % 1_000_000_000n) / 1_000_000_000
}
export async function sameVolume(a: string, b: string) {
  const [x, y] = await Promise.all([stat(a, { bigint: true }), stat(b, { bigint: true })])
  return x.dev === y.dev
}

export async function anchor(root: string) {
  const location = await folder(root)
  const before = await examine(location)
  return async () => {
    const now = await examine(location)
    if (
      !now.isDirectory() ||
      now.dev !== before.dev ||
      now.ino !== before.ino ||
      (await realpath(location)) !== location
    ) {
      throw new Error('文件夹或挂载的卷已变化，请重新选择')
    }
  }
}
export async function durableNew(path: string, text: string) {
  const fh = await open(path, 'wx', 0o600)
  try {
    await fh.writeFile(text, 'utf8')
    await fh.sync()
  } finally {
    await fh.close()
  }
}
export async function loadInventory(path: string): Promise<Inventory> {
  const info = await examine(path)
  if (!info.isFile() || info.size > BigInt(MAX_MANIFEST)) throw new Error('需要小于 256 MiB 的 JSON 文件清单')
  const f = await open(path, constants.O_RDONLY | (constants.O_NOFOLLOW || 0))
  try {
    if (stamp(await f.stat({ bigint: true })) !== stamp(info)) throw new Error('清单已变化，请重新选择')
    const raw = await f.readFile()
    if (BigInt(raw.byteLength) !== info.size || stamp(await f.stat({ bigint: true })) !== stamp(info))
      throw new Error('清单读取不完整')
    return decode(new TextDecoder('utf-8', { fatal: true }).decode(raw))
  } finally {
    await f.close()
  }
}
async function storeInventory(file: string, inv: Inventory) {
  const text = encode(inv)
  if (Buffer.byteLength(text) > MAX_MANIFEST) throw new Error('清单超过 256 MiB，请分批处理')
  await durableNew(file, text)
  if ((await loadInventory(file)).digest !== inv.digest) throw new Error('清单回读与基准不一致')
}
export async function saveInventory(path: string, target: string, w: Work = {}) {
  const src = await folder(path),
    parent = await folder(dirname(target))
  if (inside(src, parent)) throw new Error('请把清单保存在待查目录之外')
  if (extname(target).toLowerCase() !== '.json' || nameRisks([basename(target)]).length)
    throw new Error('请选择有效的新 JSON 文件名')
  const file = join(parent, basename(target))
  const check = await anchor(parent)
  const inv = await scan(src, w)
  await check()
  w.signal?.throwIfAborted()
  await storeInventory(file, inv)
  return {
    manifest: file,
    counts: stats(inv),
    digest: inv.digest,
    risks: nameRisks(Object.keys(inv.entries)),
  }
}

export function portable(inv: Inventory) {
  const problems = nameRisks(Object.keys(inv.entries))
  if (problems.length)
    throw new Error(
      '发现 ' + problems.length + ' 个跨平台名称风险，已停止写入。请先核对名称 · ' + problems[0].path,
    )
}
export async function spaceFor(path: string, bytes: number) {
  const fs = await statfs(path, { bigint: true })
  if (fs.bavail * fs.bsize < BigInt(bytes)) throw new Error('目标空间不足，请换用空间更大的位置')
}
export function uniqueName(prefix: string) {
  const time = new Date().toISOString().slice(0, 19).replace(/[-:]/g, '').replace('T', '-')
  return prefix + '-' + time + 'Z-' + randomBytes(4).toString('hex')
}

export async function staging(parent: string, prefix: string) {
  const directory = join(parent, uniqueName(prefix))
  await mkdir(directory, { mode: 0o700 })
  const check = await anchor(directory)
  const marker = join(directory, '未完成.txt')
  await durableNew(marker, '本次操作尚未通过核对。请保留原件，不要把这个目录用作有效备份。')
  const output = join(directory, 'data')
  await mkdir(output, { mode: 0o700 })
  const confirm = await anchor(output)
  return {
    directory,
    output,
    check: async () => {
      await check()
      await confirm()
    },
    finish: async (inv: Inventory) => {
      await check()
      await confirm()
      const manifest = join(directory, '清单.json')
      await storeInventory(manifest, inv)
      await check()
      await unlink(marker)
      return { directory, output, manifest, counts: stats(inv), digest: inv.digest }
    },
  }
}

export async function protectedCopy(source: string, parent: string, w: Work = {}) {
  const src = await folder(source),
    dest = await folder(parent)
  await distinct(src, dest)
  const check = await anchor(dest),
    srcCheck = await anchor(src)
  const inv = await scan(src, { ...w, stage: '建立源文件清单' })
  portable(inv)
  const total = stats(inv)
  await check()
  await spaceFor(dest, total.bytes)
  w.signal?.throwIfAborted()
  const pending = await staging(dest, '盘桥副本')
  const buf = Buffer.allocUnsafe(BLOCK),
    count = { ...EMPTY }
  const sourceDev = (await examine(src)).dev
  const dirs = new Map([[pending.output, await anchor(pending.output)]])
  await report(w, '复制到新目录', count, undefined, total)
  for (const [key, item] of Object.entries(inv.entries)) {
    w.signal?.throwIfAborted()
    const out = join(pending.output, key),
      input = join(src, key)
    const guard = dirs.get(dirname(out))
    if (!guard || !inside(pending.output, out)) throw new Error('目标目录结构异常 · ' + key)
    await srcCheck()
    await guard()
    if (item.type === 'dir') {
      await mkdir(out, { mode: 0o700 })
      dirs.set(out, await anchor(out))
      count.dirs++
    } else {
      const info = await examine(input)
      if (
        !info.isFile() ||
        info.dev !== sourceDev ||
        Number(info.size) !== item.bytes ||
        !inside(src, await realpath(input))
      )
        throw new Error('源文件发生变化 · ' + key)
      const srcFile = await open(
        input,
        constants.O_RDONLY | (constants.O_NOFOLLOW || 0) | (constants.O_NONBLOCK || 0),
      )
      try {
        if (stamp(await srcFile.stat({ bigint: true })) !== stamp(info))
          throw new Error('源文件发生变化 · ' + key)
        const writer = await open(out, 'wx', 0o600)
        let bytes = 0
        const digest = createHash('sha256')
        try {
          while (true) {
            w.signal?.throwIfAborted()
            const { bytesRead: n } = await srcFile.read(buf, 0, buf.length, null)
            if (!n) break
            let pos = 0
            while (pos < n) {
              const { bytesWritten } = await writer.write(buf, pos, n - pos, null)
              if (!bytesWritten) throw new Error('目标写入中断 · ' + key)
              pos += bytesWritten
            }
            digest.update(buf.subarray(0, n))
            bytes += n
            count.bytes += n
            if (item.bytes > BLOCK) await report(w, '复制到新目录', count, key, total)
          }
          if (
            bytes !== item.bytes ||
            digest.digest('hex') !== item.sha256 ||
            stamp(await srcFile.stat({ bigint: true })) !== stamp(info)
          ) {
            throw new Error('复制期间源文件发生变化 · ' + key)
          }
          await writer.utimes(fileTime(info.atimeNs), fileTime(info.mtimeNs))
          await writer.sync()
        } finally {
          await writer.close()
        }
      } finally {
        await srcFile.close()
      }
      count.files++
    }
    await report(w, '复制到新目录', count, key, total)
  }
  await check()
  await pending.check()
  const readback = await scan(pending.output, { ...w, stage: '回读副本' })
  const view = alignReadback(inv, readback)
  const changes = compare(inv, view.data)
  if (changes.count) throw new Error('回读副本与原始清单不一致，未标记为完成 · ' + changes.items[0].path)
  await srcCheck()
  const final = await scan(src, { ...w, stage: '复核原件' })
  if (compare(inv, final, true).count) throw new Error('复制过程中原件发生变化，请保留原件')
  w.signal?.throwIfAborted()
  await check()
  return { ...(await pending.finish(inv)), systemFiles: view.systemFiles }
}

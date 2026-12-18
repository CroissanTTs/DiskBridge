import { shake128 } from '@noble/hashes/sha3.js'
import { createHash, randomUUID } from 'node:crypto'
import { join, basename } from 'node:path'
import { constants, type BigIntStats } from 'node:fs'
import { mkdir, open, rename, unlink, lstat } from 'node:fs/promises'
import { anchor, durableNew, loadInventory, spaceFor, staging } from './transfer.ts'
import {
  alignReadback,
  compare,
  examine,
  hashFile,
  folder,
  report,
  scan,
  seal,
  stats,
  EMPTY,
  stamp,
} from './inventory.ts'
import type { Entries, Work, Inventory } from './inventory.ts'

const MIB = 1024 * 1024
const PHOTOS = '相片 2026',
  VIDEO = '素材/大视频.mov',
  BEFORE = '文档/报告 📷.txt',
  AFTER = '文档/改名后.txt',
  REMOVE = '文档/empty.txt'
const SMALL = '7b9d386ea81be564c137039027ef122b15fede1e144561996c99e7a753692cda'
const LARGE = 'd78e5daab552886713e0fb8e2cdda18ed0d48c6f5c2d184eb6001883ab550c89'
const bytes = (big: boolean) => (big ? 4096 : 5) * MIB + 12345
const dirs = [PHOTOS, PHOTOS + '/空文件夹', '文档', '素材']
const infoFile = '盘桥验收.json',
  returnFile = '回程.json'
const platform = process.platform
function shake(input: string, n: number) {
  return Buffer.from(shake128(Buffer.from(input, 'utf8'), { dkLen: n }))
}
function* files(): Generator<[string, Buffer]> {
  yield ['保留原件.txt', Buffer.concat([Buffer.from('ORIGINAL\r\n'), shake('original', 65537)])]
  for (let i = 0; i < 2048; i++) {
    const path = PHOTOS + '/旅行 ' + String(i).padStart(4, '0') + '.jpg'
    yield [path, shake('/' + path, 513 + (i % 1024))]
  }
  yield [PHOTOS + '/旅行 0001.xmp', Buffer.from('<x:xmpmeta/>')]
  yield [PHOTOS + '/旅行 0001.AAE', Buffer.from('AAE')]
  yield [BEFORE, Buffer.from('测试 照片\n')]
  yield [REMOVE, Buffer.alloc(0)]
}
function expected(big: boolean, reply: boolean) {
  const entries: Entries = Object.create(null)
  for (const dir of dirs) entries[dir] = { type: 'dir' }
  for (const [name, data] of files()) {
    if (reply && name === REMOVE) continue
    entries[reply && name === BEFORE ? AFTER : name] = {
      type: 'file',
      bytes: data.length,
      mtime_ns: '0',
      sha256: createHash('sha256').update(data).digest('hex'),
    }
  }
  entries[VIDEO] = { type: 'file', bytes: bytes(big), mtime_ns: '0', sha256: big ? LARGE : SMALL }
  return seal(entries)
}
function verify(actual: Inventory, big: boolean, reply: boolean) {
  const reference = expected(big, reply)
  const { data, systemFiles } = alignReadback(reference, actual)
  const changes = compare(reference, data)
  if (changes.count)
    throw new Error('验收发现 ' + changes.count + ' 项差异，已停止 · ' + changes.items[0].path)
  return { data, systemFiles }
}
type Meta = {
  format: 'diskbridge-trial-v1'
  id: string
  large: boolean
  os: string
  reply: boolean
  digest: string
}
async function readSmall(p: string) {
  const info = await examine(p)
  if (!info.isFile() || info.size > 2048n) throw new Error('验收标记无效')
  const h = await open(p, constants.O_RDONLY | (constants.O_NOFOLLOW || 0))
  try {
    if (stamp(await h.stat({ bigint: true })) !== stamp(info)) throw new Error('验收标记发生变化')
    return JSON.parse(await h.readFile('utf8'))
  } finally {
    await h.close()
  }
}
async function present(path: string) {
  try {
    await lstat(path)
    return true
  } catch (e) {
    if ((e as NodeJS.ErrnoException).code === 'ENOENT') return false
    throw e
  }
}
async function meta(dir: string, reply: boolean): Promise<Meta> {
  try {
    const info: Meta = await readSmall(join(dir, infoFile))
    if (
      !info ||
      info.format !== 'diskbridge-trial-v1' ||
      typeof info.id !== 'string' ||
      !/^[\da-f-]{36}$/.test(info.id) ||
      typeof info.large !== 'boolean' ||
      !['darwin', 'win32', 'linux'].includes(info.os) ||
      info.reply !== reply ||
      typeof info.digest !== 'string' ||
      !/^[a-f0-9]{64}$/.test(info.digest) ||
      (await present(join(dir, '未完成.txt')))
    )
      throw new Error()
    return info
  } catch {
    throw new Error('请选择盘桥创建且已完成的验收目录，内含“盘桥验收.json”。')
  }
}
async function readBack(root: string, info: Meta, w: Work) {
  const check = await anchor(root)
  const inv = await loadInventory(join(root, '清单.json'))
  if (inv.digest !== info.digest) throw new Error('验收清单与标记不一致')
  verify(inv, info.large, info.reply)
  const actual = await scan(join(root, 'data'), { ...w, stage: info.reply ? '核对回程文件' : '核对去程文件' })
  const { data, systemFiles } = verify(actual, info.large, info.reply)
  await check()
  return { ...stats(data), systemFiles }
}
// Windows can finalize write timestamps on the last handle close. Recheck
// identity and bytes after close before recording either private sample.
export async function closedSampleStamp(path: string, created: BigIntStats, bytes: Buffer) {
  const current = await examine(path)
  if (
    !current.isFile() ||
    current.dev !== created.dev ||
    current.ino !== created.ino ||
    current.nlink !== 1n ||
    current.size !== BigInt(bytes.length) ||
    (await hashFile(path, current, Buffer.alloc(256))) !== createHash('sha256').update(bytes).digest('hex')
  )
    throw new Error('新建样本已被替换或内容发生变化，已停止测试')
  return stamp(current)
}
async function create(parent: string, large: boolean, reply: boolean, id: string, w: Work) {
  const check = await anchor(parent)
  const ref = expected(large, reply),
    total = stats(ref)
  await spaceFor(parent, total.bytes + 128 * MIB)
  w.signal?.throwIfAborted()
  await check()
  const pending = await staging(parent, reply ? '盘桥回程' : '盘桥验收')
  const base = pending.output
  const guards = new Map([['', await anchor(base)]])
  for (const dir of dirs) {
    await pending.check()
    const full = join(base, dir)
    await mkdir(full, { mode: 0o700 })
    guards.set(dir, await anchor(full))
  }
  const counts = { ...EMPTY, dirs: dirs.length },
    stage = reply ? '写入全新回程样本' : '生成验收样本'
  const privateIDs = new Map<string, string>()
  for (const [path, data] of files()) {
    w.signal?.throwIfAborted()
    const full = join(base, path)
    await guards.get(path.includes('/') ? path.split('/')[0] : '')!()
    const file = await open(full, 'wx', 0o600)
    let identity: BigIntStats | undefined
    try {
      await file.writeFile(data)
      await file.sync()
      if (reply && (path === REMOVE || path === BEFORE)) identity = await file.stat({ bigint: true })
    } finally {
      await file.close()
    }
    if (identity) privateIDs.set(path, await closedSampleStamp(full, identity, data))
    counts.files++
    counts.bytes += data.length
    await report(w, stage, counts, path, total)
  }
  await guards.get('素材')!()
  const video = await open(join(base, VIDEO), 'wx', 0o600)
  try {
    const block = Buffer.allocUnsafe(MIB),
      seed = Buffer.alloc(8)
    for (let pos = 0; pos < bytes(large); pos += MIB) {
      w.signal?.throwIfAborted()
      seed.writeBigUInt64LE(BigInt(pos))
      const size = Math.min(MIB, bytes(large) - pos)
      block.fill(createHash('sha512').update(seed).digest(), 0, size)
      await video.writeFile(block.subarray(0, size))
      counts.bytes += size
      await report(w, stage, counts, VIDEO, total)
    }
    await video.sync()
  } finally {
    await video.close()
  }
  if (reply) {
    await report(w, '测试样本改名与删除', counts, BEFORE, total)
    // Only the two files created by the current invocation can be altered.
    const guard = async (name: string) => {
      await pending.check()
      await guards.get('文档')!()
      const s = await examine(join(base, name))
      if (!s.isFile() || s.nlink !== 1n || stamp(s) !== privateIDs.get(name))
        throw new Error('新建样本已被替换，已停止测试')
    }
    if (await present(join(base, AFTER))) throw new Error('改名目的已存在')
    await guard(BEFORE)
    await rename(join(base, BEFORE), join(base, AFTER))
    await guard(REMOVE)
    await unlink(join(base, REMOVE))
  }
  await pending.check()
  const read = await scan(base, { ...w, stage: '读回样本并对照固定摘要' })
  const { data, systemFiles } = verify(read, large, reply)
  await check()
  w.signal?.throwIfAborted()
  const result = await pending.finish(data)
  await pending.check()
  const info: Meta = { format: 'diskbridge-trial-v1', id, large, reply, os: platform, digest: result.digest }
  await durableNew(join(pending.directory, infoFile), JSON.stringify(info) + '\n')
  assertMeta(await meta(pending.directory, reply), info)
  return {
    output: pending.directory,
    counts: result.counts,
    digest: result.digest,
    os: platform,
    large,
    systemFiles,
  }
}
function assertMeta(info: Meta, original: Meta) {
  if (
    info.digest !== original.digest ||
    info.id !== original.id ||
    info.large !== original.large ||
    info.os !== original.os ||
    info.reply !== original.reply
  )
    throw new Error('验收信息发生变化')
}
export async function makeTrial(parent: string, large: boolean, w: Work = {}) {
  return create(await folder(parent), large, false, randomUUID(), w)
}
export async function replyTrial(path: string, w: Work = {}) {
  const root = await folder(path),
    check = await anchor(root)
  const first = await meta(root, false)
  const back = join(root, returnFile)
  if (await present(back)) throw new Error('此目录已有回程记录。请返回第一台电脑复核，或重新创建验收目录。')
  await readBack(root, first, w)
  await check()
  const result = await create(root, first.large, true, first.id, w)
  await check()
  assertMeta(await meta(root, false), first)
  // A failure or disconnect during the return write must not be marked complete.
  await readBack(root, first, w)
  await check()
  w.signal?.throwIfAborted()
  await durableNew(back, JSON.stringify({ id: first.id, name: basename(result.output) }) + '\n')
  return { ...result, from: first.os }
}
export async function verifyTrial(path: string, w: Work = {}) {
  const root = await folder(path),
    check = await anchor(root)
  const first = await meta(root, false)
  let index: { name: string; id: string }
  try {
    index = await readSmall(join(root, returnFile))
    if (
      index?.id !== first.id ||
      typeof index.name !== 'string' ||
      !/^盘桥回程-\d{8}-\d{6}Z-[a-f0-9]{8}$/.test(index.name)
    )
      throw new Error()
  } catch {
    throw new Error('回程记录缺失或无效，请先在第二台电脑完成回写')
  }
  const back = await folder(join(root, index.name))
  const second = await meta(back, true)
  if (second.id !== first.id || second.large !== first.large) throw new Error('回程目录与去程不匹配')
  const a = await readBack(root, first, w)
  const b = await readBack(back, second, w)
  await check()
  return {
    systemFiles: a.systemFiles + b.systemFiles,
    total: { files: a.files + b.files, bytes: a.bytes + b.bytes, dirs: a.dirs + b.dirs },
    differentSystems: first.os !== second.os && first.os === platform,
    from: first.os,
    to: second.os,
    large: first.large,
  }
}

import { constants } from 'node:fs'
import type { BigIntStats } from 'node:fs'
import { lstat, open, opendir, realpath, stat } from 'node:fs/promises'
import { join, resolve, sep } from 'node:path'
import { createHash } from 'node:crypto'

type FileEntry = { type: 'file'; bytes: number; sha256: string; mtime_ns: string }
export type Entry = FileEntry | { type: 'dir' }
export type Entries = Record<string, Entry>
export type Inventory = { format: 'sha256-tree-v1'; digest: string; entries: Entries }
export type Counts = { files: number; dirs: number; bytes: number }
export type Progress = Counts & { stage: string; path?: string; total?: number; totalFiles?: number }
export type Work = {
  signal?: AbortSignal
  progress?: (event: Progress) => void | Promise<void>
  stage?: string
}
export type Difference = {
  path: string
  code: 'added' | 'missing' | 'changed' | 'type' | 'time' | 'risk'
  reason?: string
}
export type Changes = { count: number; items: Difference[] }
export const EMPTY = { files: 0, dirs: 0, bytes: 0 }
const FORMAT = 'sha256-tree-v1'
const SHA = /^[\da-f]{64}$/
export const BLOCK = 2 * 1024 * 1024
const flag = constants.O_RDONLY | (constants.O_NOFOLLOW || 0) | (constants.O_NONBLOCK || 0)

export async function report(w: Work, step: string, n: Counts, path?: string, total?: Counts) {
  w.signal?.throwIfAborted()
  if (w.progress)
    await w.progress({ ...n, stage: w.stage ?? step, path, total: total?.bytes, totalFiles: total?.files })
  w.signal?.throwIfAborted()
}

export function stamp(s: BigIntStats) {
  return [s.dev, s.ino, s.mode & 0o170000n, s.size, s.mtimeNs, s.ctimeNs].join('/')
}
export async function examine(path: string) {
  const s = await lstat(path, { bigint: true })
  if (s.isSymbolicLink()) throw new Error('不跟随链接或连接点 · ' + path)
  if (!s.isFile() && !s.isDirectory()) throw new Error('仅支持普通文件和目录 · ' + path)
  return s
}
export async function folder(path: string) {
  if (!path) throw new Error('请选择文件夹')
  const root = resolve(path)
  if (!(await examine(root)).isDirectory()) throw new Error('请选择文件夹 · ' + root)
  return realpath(root)
}
export function inside(parent: string, child: string) {
  const key = (s: string) => (process.platform === 'linux' ? s : s.normalize('NFC').toLowerCase())
  const a = key(resolve(parent)),
    b = key(resolve(child))
  return a === b || b.startsWith(a.endsWith(sep) ? a : a + sep)
}
export async function distinct(a: string, b: string) {
  const [x, y] = await Promise.all([stat(a, { bigint: true }), stat(b, { bigint: true })])
  if (inside(a, b) || inside(b, a) || (x.ino !== 0n && x.dev === y.dev && x.ino === y.ino)) {
    throw new Error('两个位置不能相同或互相包含')
  }
}
function changed(path: string): never {
  throw new Error('读取过程中源文件发生变化 · ' + path)
}

export async function hashFile(
  path: string,
  info: BigIntStats,
  buf: Buffer,
  w: Work = {},
  onBytes?: (n: number) => Promise<void>,
) {
  if (!info.isFile() || info.size > BigInt(Number.MAX_SAFE_INTEGER))
    throw new Error('文件类型或大小不受支持 · ' + path)
  const fh = await open(path, flag)
  const sum = createHash('sha256')
  let size = 0
  try {
    if (stamp(await fh.stat({ bigint: true })) !== stamp(info)) changed(path)
    while (true) {
      w.signal?.throwIfAborted()
      const { bytesRead: n } = await fh.read(buf, 0, buf.length, null)
      if (!n) break
      size += n
      sum.update(buf.subarray(0, n))
      if (onBytes) await onBytes(n)
    }
    if (BigInt(size) !== info.size || stamp(await fh.stat({ bigint: true })) !== stamp(info)) changed(path)
    return sum.digest('hex')
  } finally {
    await fh.close()
  }
}

function validName(name: string) {
  return (
    Boolean(name) &&
    !name.includes('\0') &&
    !/[\uD800-\uDFFF]/u.test(name) &&
    name.split('/').every(s => s && s !== '.' && s !== '..')
  )
}
function byteSort(a: string, b: string) {
  return Buffer.compare(Buffer.from(a), Buffer.from(b))
}
function recordString(row: Entry) {
  return row.type === 'dir'
    ? '{"type":"dir"}'
    : '{"bytes":' +
        row.bytes +
        ',"mtime_ns":' +
        row.mtime_ns +
        ',"sha256":"' +
        row.sha256 +
        '","type":"file"}'
}
function canonical(entries: Entries, append: (piece: string) => void) {
  let sep = ''
  append('{')
  for (const k of Object.keys(entries).sort(byteSort)) {
    append(sep + JSON.stringify(k) + ':' + recordString(entries[k]))
    sep = ','
  }
  append('}')
}
export function seal(entries: Entries): Inventory {
  const h = createHash('sha256')
  canonical(entries, p => h.update(p))
  return { format: FORMAT, digest: h.digest('hex'), entries }
}
export function encode(inv: Inventory) {
  const parts = ['{"format":"' + FORMAT + '","digest":"' + inv.digest + '","entries":']
  canonical(inv.entries, p => parts.push(p))
  parts.push('}\n')
  return parts.join('')
}
function invalid(): never {
  throw new Error('清单格式无效、记录重复或摘要不匹配，请保留原件')
}
function uniqueKeys(txt: string) {
  const stack: Set<string>[] = []
  for (const m of txt.matchAll(/"(?:[^"\\]|\\.)*"|[{}]/g)) {
    if (m[0] === '{') {
      stack.push(new Set())
      if (stack.length > 3) invalid()
    } else if (m[0] === '}') stack.pop()
    else if (stack.length) {
      let i = m.index + m[0].length
      while (i < txt.length && /\s/.test(txt[i])) i++
      if (txt[i] !== ':') continue
      const set = stack[stack.length - 1],
        name = JSON.parse(m[0])
      if (set.has(name)) invalid()
      set.add(name)
    }
  }
}
export function decode(text: string): Inventory {
  uniqueKeys(text)
  // Preserve the original nanosecond integer token, including the Python test kit.
  const parse = JSON.parse as (
    s: string,
    r: (k: string, v: unknown, c: { source?: string }) => unknown,
  ) => Inventory
  const obj = parse(text, (k, v, c) => (k === 'mtime_ns' && typeof v === 'number' ? c?.source : v))
  if (
    !obj ||
    obj.format !== FORMAT ||
    !obj.entries ||
    typeof obj.entries !== 'object' ||
    Array.isArray(obj.entries) ||
    Object.keys(obj).length !== 3
  )
    invalid()
  const entries: Entries = Object.assign(Object.create(null), obj.entries)
  for (const [p, v] of Object.entries(entries)) {
    if (!validName(p) || !v || typeof v !== 'object' || Array.isArray(v)) invalid()
    if (p.includes('/') && entries[p.slice(0, p.lastIndexOf('/'))]?.type !== 'dir') invalid()
    if (v.type === 'dir') {
      if (Object.keys(v).length !== 1) invalid()
      continue
    }
    if (
      v.type !== 'file' ||
      Object.keys(v).length !== 4 ||
      !Number.isSafeInteger(v.bytes) ||
      v.bytes < 0 ||
      typeof v.sha256 !== 'string' ||
      !SHA.test(v.sha256) ||
      typeof v.mtime_ns !== 'string' ||
      !/^[-]?\d{1,25}$/.test(v.mtime_ns)
    )
      invalid()
  }
  const inv = seal(entries)
  if (inv.digest !== obj.digest) invalid()
  return inv
}

// exFAT on macOS can create a 4 KiB AppleDouble beside each new object.
// Accept only the exact OS template observed on a fresh volume, with one
// com.apple.provenance identifier (8 varying bytes) and an empty resource
// fork. Unexpected data, orphans and pre-existing ._ files remain ordinary
// content. A saved manifest can never assert that a file is system-generated.
const companions = new WeakMap<Inventory, Set<string>>()
function isProvenance(buf: Buffer, hash: string) {
  if (buf.length !== 4096 || buf[152] !== 1 || buf[153] !== 2 || buf[154] !== 0) return false
  if (createHash('sha256').update(buf).digest('hex') !== hash) return false
  const fixed = createHash('sha256')
    .update(buf.subarray(0, 152))
    .update(Buffer.alloc(11))
    .update(buf.subarray(163))
  return fixed.digest('hex') === 'efc62f9e2737a641e8b5a2af7d7c1315bb577b8a8b06cd1359fb52a285e5239c'
}
export function alignReadback(reference: Inventory, current: Inventory) {
  const found = companions.get(current)
  if (!found?.size) return { data: current, systemFiles: 0 }
  const entries: Entries = Object.assign(Object.create(null), current.entries)
  let systemFiles = 0
  for (const path of found) {
    const pos = path.lastIndexOf('/') + 1
    const partner = path.slice(0, pos) + path.slice(pos + 2)
    if (
      !Object.hasOwn(reference.entries, path) &&
      Object.hasOwn(reference.entries, partner) &&
      Object.hasOwn(current.entries, partner)
    ) {
      delete entries[path]
      systemFiles++
    }
  }
  return { data: systemFiles ? seal(entries) : current, systemFiles }
}
export async function scan(path: string, w: Work = {}): Promise<Inventory> {
  w.signal?.throwIfAborted()
  const root = await folder(path)
  const info = await examine(root)
  const marks = new Map<string, string>([[root, stamp(info)]])
  const metadata = new Set<string>()
  const todo = ['']
  const entries: Entries = Object.create(null)
  const buf = Buffer.allocUnsafe(BLOCK)
  const count = { ...EMPTY }
  await report(w, '扫描文件', count)
  while (todo.length) {
    const rel = todo.pop()!
    const base = join(root, rel)
    if (stamp(await examine(base)) !== marks.get(base)) changed(base)
    const files = await opendir(base, { encoding: 'buffer' as BufferEncoding })
    for await (const item of files) {
      w.signal?.throwIfAborted()
      const leaf =
        typeof item.name === 'string'
          ? item.name
          : new TextDecoder('utf-8', { fatal: true, ignoreBOM: true }).decode(item.name)
      const key = rel ? rel + '/' + leaf : leaf
      if (!validName(key) || Object.hasOwn(entries, key)) throw new Error('目录返回无效或重复名称 · ' + key)
      const full = join(root, key)
      const s = await examine(full)
      if (s.dev !== info.dev) throw new Error('发现嵌套卷 · ' + key)
      marks.set(full, stamp(s))
      if (s.isDirectory()) {
        entries[key] = { type: 'dir' }
        todo.push(key)
        count.dirs++
      } else {
        const candidate = leaf.startsWith('._') && s.size === 4096n
        const buffer = candidate ? Buffer.alloc(4096) : buf
        const sha256 = await hashFile(full, s, buffer, w, async n => {
          count.bytes += n
          if (s.size > BigInt(BLOCK)) await report(w, '扫描文件', count, key)
        })
        if (candidate && isProvenance(buffer, sha256)) metadata.add(key)
        entries[key] = { type: 'file', bytes: Number(s.size), mtime_ns: String(s.mtimeNs), sha256 }
        count.files++
      }
      await report(w, '扫描文件', count, key)
    }
  }
  for (const [full, old] of marks) {
    w.signal?.throwIfAborted()
    if (old !== stamp(await examine(full))) changed(full)
  }
  const result = seal(entries)
  if (metadata.size) companions.set(result, metadata)
  return result
}
export function stats(inv: Inventory): Counts {
  const total = { ...EMPTY }
  for (const entry of Object.values(inv.entries)) {
    if (entry.type === 'dir') total.dirs++
    else {
      total.files++
      total.bytes += entry.bytes
    }
  }
  return total
}
export function nameRisks(paths: string[]): Difference[] {
  const known = new Map<string, string>()
  const risks: Difference[] = []
  for (const path of paths) {
    const base = path.split('/').at(-1)!
    const key = path.normalize('NFC').toUpperCase()
    const old = known.get(key)
    if (old !== undefined && old !== path) risks.push({ path, code: 'risk', reason: '名称冲突 · ' + old })
    else known.set(key, path)
    if (
      /[. ]$|[\x00-\x1f<>:"\\|?*]/.test(base) ||
      /^(CON|PRN|AUX|NUL|COM[1-9¹²³]|LPT[1-9¹²³])$/i.test(base.split('.')[0].trimEnd()) ||
      base.length > 255
    ) {
      risks.push({ path, code: 'risk', reason: 'Windows 可能无法保留此名称' })
    }
  }
  return risks
}
export function compare(a: Inventory, b: Inventory, times = false): Changes {
  const items: Difference[] = []
  const keys = new Set([...Object.keys(a.entries), ...Object.keys(b.entries)])
  for (const path of keys) {
    const l = a.entries[path],
      r = b.entries[path]
    let code: Difference['code'] | undefined
    if (!l) code = 'added'
    else if (!r) code = 'missing'
    else if (l.type !== r.type) code = 'type'
    else if (l.type === 'file' && r.type === 'file') {
      if (l.bytes !== r.bytes || l.sha256 !== r.sha256) code = 'changed'
      else if (times && l.mtime_ns !== r.mtime_ns) code = 'time'
    }
    if (code) items.push({ path, code })
  }
  return { count: items.length, items }
}

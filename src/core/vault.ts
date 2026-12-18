import { spawn } from 'node:child_process'
import { createHash } from 'node:crypto'
import { mkdir, readFile, open } from 'node:fs/promises'
import { isAbsolute, join, win32, dirname } from 'node:path'
import type { Readable } from 'node:stream'
import { pipeline } from 'node:stream/promises'
import { extract } from 'tar-stream'
import {
  alignReadback,
  compare,
  decode,
  distinct,
  EMPTY,
  encode,
  examine,
  folder,
  inside,
  report,
  scan,
  stats,
  seal,
} from './inventory.ts'
import type { Counts, Inventory, Work, Entries } from './inventory.ts'
import {
  anchor,
  durableNew,
  fileTime,
  MAX_MANIFEST,
  portable,
  spaceFor,
  staging,
  uniqueName,
} from './transfer.ts'

export type Vault = { repo: string; password: string; binary: string; readOnly?: boolean }
export type Version = { id: string; label: string; date: string; files: number; bytes: number }
type Ref = Version & { catalog: string; digest: string }
type Snapshot = {
  id: string
  tags?: string[]
  time: string
  paths: string[]
  summary?: { total_files_processed: number; total_bytes_processed: number }
}
const VERSION = 'diskbridge-index-v1',
  DATA = 'diskbridge-data-v1',
  HASH = /^[a-f0-9]{64}$/
const marker = '{"format":"diskbridge-restic-v1"}\n'
type Options = {
  cwd?: string
  input?: string
  stream?: (s: Readable) => Promise<void>
  limit?: number
  stage?: string
  total?: Counts
}
function friendly(code: number | null, msg: string) {
  if (code === 12 || /wrong password|no key found/i.test(msg)) return '仓库密码不正确，或密钥文件已损坏'
  if (code === 11 || /already locked/i.test(msg)) return '仓库正在使用中，请等待当前操作完成'
  if (code === 10) return '找不到备份仓库，请重新选择'
  if (code === 3) return '部分原件未能备份，未发布此版本'
  if (/no space left|not enough space|disk is full/i.test(msg)) return '可用空间不足，请保留原件'
  if (/denied|permission/i.test(msg)) return '无法访问指定位置，请检查文件权限'
  return '仓库操作失败（' + (code ?? '中断') + '）。请保留原件并检查仓库。'
}

// The passphrase goes only to this child process. Never pass it on the command
// line, write a temporary password file, include stderr in IPC or persist it.
async function run(c: Vault, args: string[], w: Work = {}, opt: Options = {}): Promise<string> {
  w.signal?.throwIfAborted()
  if (!c.password || /[\0\r\n]/.test(c.password)) throw new Error('请输入有效的仓库密码')
  if (!isAbsolute(c.repo) || !isAbsolute(c.binary)) throw new Error('请使用绝对路径')
  const env: NodeJS.ProcessEnv = { RESTIC_PASSWORD: c.password, RESTIC_PROGRESS_FPS: '4', GOMAXPROCS: '4' }
  for (const k of [
    'HOME',
    'TMPDIR',
    'TEMP',
    'TMP',
    'USERPROFILE',
    'LOCALAPPDATA',
    'APPDATA',
    'SystemRoot',
    'SystemDrive',
    'USER',
    'USERNAME',
    'COMPUTERNAME',
    'LANG',
  ]) {
    if (process.env[k]) env[k] = process.env[k]
  }
  if (c.readOnly && !['dump', 'restore', 'snapshots', 'check'].includes(args[0]))
    throw new Error('该仓库只读，禁止追加或修改')
  const child = spawn(c.binary, ['--no-cache', ...(c.readOnly ? ['--no-lock'] : []), '-r', c.repo, ...args], {
    cwd: opt.cwd,
    windowsHide: true,
    env,
    stdio: ['pipe', 'pipe', 'pipe'],
    shell: false,
  })
  const abort = () => {
    if (process.platform !== 'win32') child.kill('SIGINT')
  }
  w.signal?.addEventListener('abort', abort, { once: true })
  const exit = new Promise<number | null>((resolve, reject) => {
    child.once('error', () => reject(new Error('无法启动随附的 restic，请检查应用是否完整')))
    child.once('close', resolve)
  })
  let diagnostic = '',
    stdinError = false
  child.stderr.setEncoding('utf8')
  child.stderr.on('data', s => {
    diagnostic = (diagnostic + s).slice(-8192)
  })
  child.stdin.on('error', () => {
    stdinError = true
  })
  child.stdin.end(opt.input)
  const output: Buffer[] = []
  const gather = async () => {
    if (opt.stream) return opt.stream(child.stdout)
    let bytes = 0,
      partial = ''
    for await (const chunk of child.stdout) {
      bytes += chunk.length
      if (bytes > (opt.limit ?? 48 * 1024 * 1024)) throw new Error('仓库返回的清单过大，已停止')
      output.push(chunk)
      if (opt.stage && w.progress) {
        partial += chunk.toString('utf8')
        const lines = partial.split('\n')
        partial = lines.pop() ?? ''
        for (const s of lines) {
          if (!s.includes('"status"')) continue
          let p
          try {
            p = JSON.parse(s)
          } catch {
            continue
          }
          if (p.message_type === 'status')
            await report(
              w,
              opt.stage,
              { files: p.files_done ?? 0, dirs: 0, bytes: p.bytes_done ?? 0 },
              undefined,
              opt.total,
            )
        }
      }
    }
  }
  try {
    const [code] = await Promise.all([exit, gather()])
    w.signal?.throwIfAborted()
    if (code !== 0 || stdinError) throw new Error(friendly(code, diagnostic))
    return Buffer.concat(output).toString('utf8')
  } catch (e) {
    if (child.exitCode === null && child.pid) child.kill()
    await exit.catch(() => {})
    w.signal?.throwIfAborted()
    throw e
  } finally {
    w.signal?.removeEventListener('abort', abort)
  }
}
function jsonLines(text: string) {
  return text
    .trim()
    .split(/\r?\n/)
    .filter(Boolean)
    .map(line => JSON.parse(line))
}
function snapshotID(out: string): string {
  const s = jsonLines(out).find(x => x.message_type === 'summary')
  if (!HASH.test(s?.snapshot_id ?? '')) throw new Error('没有获得完整快照编号')
  return s.snapshot_id
}
export async function createVault(parent: string, password: string, binary: string, w: Work = {}) {
  if (password.length < 8 || /[\0\r\n]/.test(password))
    throw new Error('新仓库的密码至少需要 8 个字符，请单独妥善保管')
  const dest = await folder(parent)
  const repo = join(dest, uniqueName('盘桥备份库'))
  await report(w, '初始化加密仓库', EMPTY)
  await mkdir(repo, { mode: 0o700 })
  const check = await anchor(repo)
  const r = JSON.parse(await run({ repo, password, binary }, ['init', '--json'], w))
  if (!HASH.test(r.id)) throw new Error('初始化仓库失败')
  await check()
  await durableNew(join(repo, 'diskbridge.json'), marker)
  return repo
}
async function validate(c: Vault) {
  let dir: string
  try {
    dir = await folder(c.repo)
    const f = join(dir, 'diskbridge.json')
    const info = await examine(f)
    if (!info.isFile() || info.size > 1000n || (await readFile(f, 'utf8')) !== marker) throw new Error()
    if (!(await examine(join(dir, 'config'))).isFile()) throw new Error()
  } catch {
    throw new Error('请选择盘桥创建的完整备份仓库文件夹')
  }
  return { ...c, repo: dir }
}

async function readIndex(c: Vault, w: Work) {
  const all: Snapshot[] = JSON.parse(await run(c, ['snapshots', '--json'], w))
  const data = new Map(all.filter(x => x.tags?.includes(DATA)).map(x => [x.id, x]))
  const versions: Ref[] = []
  for (const s of all) {
    if (!s.tags?.includes(VERSION)) continue
    const id = s.tags.find(t => t.startsWith('snapshot-'))?.slice(9) ?? ''
    const digest = s.tags.find(t => t.startsWith('sha256-'))?.slice(7) ?? ''
    const d = data.get(id)
    if (
      !HASH.test(id) ||
      !HASH.test(digest) ||
      !HASH.test(s.id) ||
      !d ||
      !d.tags?.includes('sha256-' + digest)
    ) {
      throw new Error('仓库中有版本缺失或索引不匹配，请先做全量检查')
    }
    const label = win32.basename(d.paths[0]) || '资料'
    versions.push({
      id,
      label,
      catalog: s.id,
      digest,
      date: d.time,
      files: d.summary?.total_files_processed ?? 0,
      bytes: d.summary?.total_bytes_processed ?? 0,
    })
  }
  const published = new Set(versions.map(v => v.id))
  if (published.size !== versions.length) throw new Error('同一备份存在多份索引，请保留仓库并核查')
  const unpublished = data.size - published.size
  return { available: versions.sort((a, b) => Date.parse(b.date) - Date.parse(a.date)), unpublished }
}
async function refs(c: Vault, w: Work): Promise<Ref[]> {
  return (await readIndex(c, w)).available
}
export async function versions(v: Vault, w: Work = {}): Promise<Version[]> {
  const c = await validate(v)
  await report(w, '读取历史版本', EMPTY)
  return (await refs(c, w)).map(({ catalog, digest, ...v }) => v)
}
async function inventoryFor(c: Vault, id: string, w: Work) {
  if (!HASH.test(id)) throw new Error('请从列表选择具体版本')
  const s = (await refs(c, w)).find(r => r.id === id)
  if (!s) throw new Error('未找到已核验的备份版本')
  const raw = await run(c, ['dump', s.catalog, '/inventory.json'], w, { limit: MAX_MANIFEST })
  const manifest = decode(raw)
  portable(manifest)
  if (manifest.digest !== s.digest) throw new Error('版本清单摘要不一致')
  return manifest
}

// Verify the bytes stored in the repository, not just restic's process status.
// Only regular files and directories from the precomputed catalog are accepted.
type Destination = (path: string) => Promise<import('node:fs/promises').FileHandle | undefined>
async function verifyArchive(c: Vault, id: string, inv: Inventory, w: Work, output?: Destination) {
  const seen = new Set<string>(),
    count = { ...EMPTY },
    total = stats(inv)
  await report(w, '回读备份', count, undefined, total)
  await run(c, ['dump', '--archive', 'tar', id, '/'], w, {
    stream: async stream => {
      const tar = extract()
      tar.on('entry', (header, entry, next) => {
        const check = async () => {
          const path = header.name.replace(/\/$/, '').replace(/^\.\//, '')
          if (!Object.hasOwn(inv.entries, path) || seen.has(path))
            throw new Error('备份内有额外或重复路径 · ' + path)
          seen.add(path)
          const item = inv.entries[path]
          if (item.type === 'dir' && header.type === 'directory') {
            for await (const _ of entry) {
              /* consume directory header */
            }
            count.dirs++
          } else if (item.type === 'file' && header.type === 'file') {
            let bytes = 0
            const hash = createHash('sha256')
            const writer = await output?.(path)
            try {
              for await (const buf of entry) {
                w.signal?.throwIfAborted()
                if (!Buffer.isBuffer(buf)) throw new Error('无法解析备份数据块')
                bytes += buf.length
                count.bytes += buf.length
                hash.update(buf)
                if (bytes > item.bytes) throw new Error('备份超出已核验的文件长度 · ' + path)
                if (writer) await writer.writeFile(buf)
                if (item.bytes > 2 * 1024 * 1024) await report(w, '回读备份', count, path, total)
              }
              if (bytes !== item.bytes || hash.digest('hex') !== item.sha256)
                throw new Error('仓库读回的数据与原件不符 · ' + path)
              if (writer) {
                const ns = BigInt(item.mtime_ns)
                // Ignore invalid archive timestamps outside the JavaScript Date range.
                if (Number.isFinite(new Date(Number(ns / 1_000_000n)).getTime())) {
                  const time = fileTime(ns)
                  await writer.utimes(time, time)
                }
                await writer.sync()
              }
            } finally {
              await writer?.close()
            }
            count.files++
          } else throw new Error('备份内文件类型变化 · ' + path)
          await report(w, '回读备份', count, path, total)
        }
        check().then(
          () => next(),
          err => {
            entry.resume()
            next(err)
          },
        )
      })
      await pipeline(stream, tar)
    },
  })
  if (seen.size !== Object.keys(inv.entries).length) throw new Error('仓库缺少文件或空目录')
}
export async function backup(v: Vault, source: string, w: Work = {}) {
  const c = await validate(v)
  const src = await folder(source)
  await distinct(src, c.repo)
  const check = await anchor(c.repo),
    original = await anchor(src)
  await report(w, '解锁备份仓库', EMPTY)
  await refs(c, w)
  const inv = await scan(src, { ...w, stage: '建立源文件清单' })
  portable(inv)
  const text = encode(inv),
    counts = stats(inv)
  if (Buffer.byteLength(text) > MAX_MANIFEST) throw new Error('清单过大，请分目录备份')
  if (counts.files + counts.dirs === 0) throw new Error('空文件夹无需建立版本')
  await original()
  await check()
  await report(w, '写入加密仓库', EMPTY, undefined, counts)
  const tag = 'sha256-' + inv.digest
  const id = snapshotID(
    await run(c, ['backup', '--json', '--force', '--tag', DATA, '--tag', tag, '.'], w, {
      cwd: src,
      stage: '写入加密仓库',
      total: counts,
    }),
  )
  await check()
  await verifyArchive(c, id, inv, w)
  await original()
  const after = await scan(src, { ...w, stage: '复核原件' })
  if (compare(inv, after, true).count) throw new Error('备份过程中源文件已变化，未发布该版本')
  await check()
  await report(w, '加密保存核验清单', counts, undefined, counts)
  const catalog = snapshotID(
    await run(
      c,
      [
        'backup',
        '--json',
        '--tag',
        VERSION,
        '--tag',
        tag,
        '--tag',
        'snapshot-' + id,
        '--stdin',
        '--stdin-filename',
        'inventory.json',
      ],
      w,
      { input: text },
    ),
  )
  const saved = decode(await run(c, ['dump', catalog, '/inventory.json'], w, { limit: MAX_MANIFEST }))
  if (saved.digest !== inv.digest) throw new Error('仓库清单核对失败')
  return { id, counts, digest: inv.digest }
}

export async function auditVersion(v: Vault, id: string, current: string, w: Work = {}) {
  const c = await validate(v),
    src = await folder(current)
  await distinct(c.repo, src)
  await report(w, '解密版本清单', EMPTY)
  const inv = await inventoryFor(c, id, w)
  const now = await scan(src, w)
  const { data, systemFiles } = alignReadback(inv, now)
  return { changes: compare(inv, data), counts: stats(data), digest: inv.digest, systemFiles }
}
export async function restore(v: Vault, id: string, destination: string, w: Work = {}) {
  const c = await validate(v),
    dest = await folder(destination)
  if (inside(c.repo, dest)) throw new Error('恢复目录不能位于仓库内')
  const check = await anchor(dest)
  await report(w, '检查历史版本', EMPTY)
  const inv = await inventoryFor(c, id, w),
    total = stats(inv)
  await spaceFor(dest, total.bytes)
  await verifyArchive(c, id, inv, w)
  await check()
  const pending = await staging(dest, '盘桥恢复')
  await pending.check()
  await report(w, '恢复到新目录', EMPTY, undefined, total)
  await run(c, ['restore', id, '--target', pending.output, '--verify', '--overwrite', 'never', '--json'], w, {
    stage: '恢复到新目录',
    total,
  })
  await check()
  await pending.check()
  const actual = await scan(pending.output, { ...w, stage: '逐文件核对恢复结果' })
  const { data, systemFiles } = alignReadback(inv, actual)
  if (compare(inv, data).count) throw new Error('恢复内容与历史版本不一致，请保留现有资料')
  return { ...(await pending.finish(inv)), systemFiles }
}
export async function checkVault(v: Vault, w: Work = {}) {
  const c = await validate(v)
  await report(w, '通读所有备份数据块', EMPTY)
  const result = jsonLines(await run(c, ['check', '--read-data', '--json'], w)).find(
    r => r.message_type === 'summary',
  )
  if (!result || result.num_errors !== 0) throw new Error('备份仓库检查未通过')
  await report(w, '核查数据版本与清单配对', EMPTY)
  const { available, unpublished } = await readIndex(c, w)
  return { versions: available.length, unpublished }
}

// Extract exactly the missing/changed regular files to a new location.
// No globs or paths received from the renderer are passed to an extractor.
// Each tar entry is checked against the encrypted catalog while streaming.
export async function recoverFiles(v: Vault, id: string, current: string, destination: string, w: Work = {}) {
  const c = await validate(v),
    src = await folder(current),
    dest = await folder(destination)
  await distinct(src, c.repo)
  if (inside(src, dest)) throw new Error('请在当前原件之外选择找回位置')
  if (inside(c.repo, dest)) throw new Error('找回目录不能位于仓库内')
  const check = await anchor(dest),
    origin = await anchor(src),
    checkRepo = await anchor(c.repo)
  await report(w, '解密版本清单', EMPTY)
  const history = await inventoryFor(c, id, w)
  const now = await scan(src, { ...w, stage: '逐个检查当前文件' })
  const wanted: Entries = Object.create(null)
  let missing = 0,
    modified = 0
  for (const [path, entry] of Object.entries(history.entries)) {
    if (entry.type !== 'file') continue
    const cur = now.entries[path]
    if (cur?.type === 'file' && cur.bytes === entry.bytes && cur.sha256 === entry.sha256) continue
    if (cur) modified++
    else missing++
    wanted[path] = entry
    let dir = path
    while (dir.includes('/')) {
      dir = dir.slice(0, dir.lastIndexOf('/'))
      wanted[dir] = history.entries[dir]
    }
  }
  const intent = seal(wanted),
    total = stats(intent)
  if (!total.files)
    return { output: undefined, counts: total, digest: undefined, systemFiles: 0, missing, modified }
  await spaceFor(dest, total.bytes)
  w.signal?.throwIfAborted()
  await origin()
  await check()
  await checkRepo()
  const pending = await staging(dest, '盘桥找回')
  const guards = new Map([[pending.output, await anchor(pending.output)]])
  const parent = async (name: string) => {
    const path = join(pending.output, name)
    const guard = guards.get(dirname(path))
    if (!guard || !inside(pending.output, path)) throw new Error('目标目录结构异常')
    await check()
    await guard()
    return path
  }
  const directories = Object.keys(wanted)
    .filter(k => wanted[k].type === 'dir')
    .sort((a, b) => a.split('/').length - b.split('/').length)
  for (const dir of directories) {
    w.signal?.throwIfAborted()
    const target = await parent(dir)
    await mkdir(target, { mode: 0o700 })
    guards.set(target, await anchor(target))
  }
  await verifyArchive(c, id, history, { ...w, stage: '回读仓库并找回差异文件' }, async name => {
    w.signal?.throwIfAborted()
    if (!Object.hasOwn(wanted, name)) return undefined
    return open(await parent(name), 'wx', 0o600)
  })
  await check()
  await checkRepo()
  await pending.check()
  const actual = await scan(pending.output, { ...w, stage: '回读已找回文件' })
  const { data, systemFiles } = alignReadback(intent, actual)
  if (compare(intent, data).count) throw new Error('找回文件核对失败，请保留原件和仓库')
  w.signal?.throwIfAborted()
  return { ...(await pending.finish(intent)), systemFiles, missing, modified }
}

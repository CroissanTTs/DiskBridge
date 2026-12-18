import { randomUUID } from 'node:crypto'
import { join, basename, dirname, extname } from 'node:path'
import { readFile, rename } from 'node:fs/promises'
import { examine, folder, inside, nameRisks, stamp } from './inventory.ts'
import type { Counts, Progress } from './inventory.ts'
import { anchor, durableNew } from './transfer.ts'
import { Grants, runJob, writePaths } from './jobs.ts'
import type { Choice, Job, JobResult, JobsEnv, Kind, Pick } from './jobs.ts'
import { authorizeDestination, deviceAt, rematch } from './volumes.ts'
import type { InventoryState, Device } from './volumes.ts'

export type Status = 'ok' | 'attention' | 'cancelled' | 'failed'
export type Recent = {
  kind: Kind
  state: Status
  at: string
  elapsed: number
  counts?: Counts
  differences?: number
}
export type Answer = JobResult & {
  reportId: string
  repoChoice?: Choice
  differenceCount?: number
  logIssue?: boolean
}
const kinds: Kind[] = [
  'recover',
  'trialStart',
  'trialReply',
  'trialVerify',
  'copy',
  'verify',
  'compare',
  'record',
  'newBackup',
  'backup',
  'audit',
  'check',
  'restore',
  'demo',
  'versions',
]
const number = (v: unknown) => typeof v === 'number' && Number.isSafeInteger(v) && v >= 0
function safeRow(r: Recent): Recent[] {
  if (
    !r ||
    !kinds.includes(r.kind) ||
    !['ok', 'attention', 'cancelled', 'failed'].includes(r.state) ||
    typeof r.at !== 'string' ||
    !Number.isFinite(Date.parse(r.at)) ||
    !number(r.elapsed)
  )
    return []
  const c = r.counts,
    counts =
      c && [c.files, c.bytes, c.dirs].every(number)
        ? { files: c.files, dirs: c.dirs, bytes: c.bytes }
        : undefined
  return [
    {
      kind: r.kind,
      state: r.state,
      at: new Date(r.at).toISOString(),
      elapsed: r.elapsed,
      counts,
      differences: number(r.differences) ? r.differences : undefined,
    },
  ]
}
export class Journal {
  private readonly path: string
  constructor(dir: string) {
    this.path = join(dir, 'recent.json')
  }
  async items(): Promise<Recent[]> {
    try {
      const info = await examine(this.path)
      if (!info.isFile() || info.size > 256000n) return []
      const r = JSON.parse(await readFile(this.path, 'utf8'))
      return Array.isArray(r) ? r.slice(0, 50).flatMap(safeRow) : []
    } catch {
      return []
    }
  }
  private async store(list: Recent[]) {
    const tmp = this.path + '.' + randomUUID()
    await durableNew(tmp, JSON.stringify(list))
    await rename(tmp, this.path)
  }
  async add(kind: Kind, result: JobResult | { state: 'cancelled' | 'failed' }, elapsed: number) {
    if (kind === 'versions') return
    const item: Recent = {
      kind,
      state: result.state,
      at: new Date().toISOString(),
      elapsed: Math.max(0, Math.round(elapsed)),
    }
    if ('counts' in result) item.counts = result.counts
    if ('differences' in result) item.differences = result.differences?.length
    await this.store([item, ...(await this.items())].slice(0, 50))
  }
  async clear() {
    await this.store([])
  }
}
export function friendlyError(e: unknown) {
  const code = (e as { code?: string } | null)?.code
  if (code) {
    const reasons: Record<string, string> = {
      ENOSPC: '可用空间不足，请保留原件并更换目标位置',
      EDQUOT: '目标空间配额已用完',
      EROFS: '该位置为只读，请检查系统挂载方式',
      EBUSY: '文件或卷正在使用，请稍后重试',
      EIO: '磁盘读写失败，请停止写入并保留原件',
      ENOENT: '选定的文件或设备已不可用，请检查连接后重新选择',
      EACCES: '访问权限不足，请检查文件或系统权限',
      EPERM: '系统拒绝访问，请核对本应用的文件与文件夹权限',
      ENODEV: '设备已断开，请检查连接',
      EEXIST: '目标已存在。为保护原件，请改用新的名称',
      EFBIG: '目标文件系统无法保存这么大的文件',
      ENAMETOOLONG: '路径太长，请改用较短的目标路径',
      ELOOP: '检测到链接，请直接选择真实目录',
      ABORT_ERR: '已取消任务，请保留原件',
    }
    if (Object.hasOwn(reasons, code)) return reasons[code]
  }
  return e instanceof Error && e.message ? e.message.slice(0, 1500) : '任务未完成，请检查连接和权限'
}
type Last = {
  id: string
  kind: Kind
  at: string
  result: JobResult
  paths: string[]
  locate?: () => Promise<string>
}
type Confirm = (
  job: Job | { kind: 'export'; dst: string },
  d: Device | undefined,
  dest: string,
) => Promise<boolean>
export class Session {
  private readonly confirm?: Confirm
  private readonly grants = new Grants()
  private readonly env: JobsEnv
  private readonly probe: () => Promise<InventoryState>
  readonly journal: Journal
  private current?: AbortController
  private last?: Last
  constructor(env: JobsEnv, journal: Journal, probe: () => Promise<InventoryState>, confirm?: Confirm) {
    this.env = env
    this.journal = journal
    this.probe = probe
    this.confirm = confirm
  }
  get busy() {
    return !!this.current
  }
  cancel() {
    this.current?.abort()
  }
  async choose(path: string, type: Pick) {
    if (this.busy) throw new Error('已有任务正在进行')
    const state = await this.probe()
    return this.grants.issue(path, type, state.drives)
  }
  async run(request: Job, progress?: (p: Progress) => void): Promise<Answer> {
    if (this.busy) throw new Error('已有任务正在进行')
    const start = performance.now(),
      abort = new AbortController()
    this.current = abort
    this.last = undefined
    try {
      const { drives, localRoots } =
        request.kind === 'demo' ? { drives: [], localRoots: [] } : await this.probe()
      const job = await this.grants.resolve(request, drives, localRoots)
      let asked = false
      for (const dest of writePaths(job)) {
        const device = deviceAt(dest, drives)
        if (
          this.confirm &&
          (job.kind === 'trialStart' ||
            job.kind === 'trialReply' ||
            (device && ['NTFS', 'APFS'].includes(device.format)))
        ) {
          if (!(await this.confirm(job, device, dest))) abort.abort()
          abort.signal.throwIfAborted()
          asked = true
        }
      }
      if (asked) {
        const state = await this.probe()
        await this.grants.resolve(request, state.drives, state.localRoots)
      }
      abort.signal.throwIfAborted()
      const result = await runJob(job, this.env, { signal: abort.signal, progress })
      if (job.src && result.output && ['copy', 'newBackup', 'backup'].includes(job.kind)) {
        const original = deviceAt(job.src, drives),
          target = deviceAt(result.output, drives)
        if (original && target && original.disk === target.disk) result.samePhysicalDisk = true
      }
      const id = randomUUID()
      const last: Last = {
        id,
        kind: job.kind,
        at: new Date().toISOString(),
        result,
        paths: [job.src, job.dst, job.aux, result.repo].filter((s): s is string => !!s),
      }
      const output = result.output
      if (output) {
        const original = deviceAt(output, drives)
        const anchorPath = job.kind === 'record' ? dirname(output) : output
        const check = await anchor(anchorPath)
        const fileID = job.kind === 'record' ? stamp(await examine(output)) : undefined
        last.locate = async () => {
          if (original) rematch(original, (await this.probe()).drives)
          await check()
          if (fileID && stamp(await examine(output)) !== fileID)
            throw new Error('结果清单发生变化，请重新核对')
          return output
        }
      }
      this.last = last
      const answer: Answer = {
        ...result,
        reportId: id,
        differenceCount: result.differences?.length,
        differences: result.differences?.slice(0, 250),
      }
      if (result.repo) answer.repoChoice = await this.grants.issue(result.repo, 'folder', drives)
      await this.journal.add(job.kind, result, performance.now() - start).catch(() => {
        answer.logIssue = true
      })
      return answer
    } catch (e) {
      const cancelled = abort.signal.aborted
      if (request && kinds.includes(request.kind))
        await this.journal
          .add(request.kind, { state: cancelled ? 'cancelled' : 'failed' }, performance.now() - start)
          .catch(() => {})
      throw new Error(cancelled ? '已取消任务。请保留原件，未完成的目录不能用作有效副本。' : friendlyError(e))
    } finally {
      this.current = undefined
    }
  }
  private latest(id: string) {
    if (!this.last || id !== this.last.id) throw new Error('报告已过期，请重新执行任务')
    return this.last
  }
  async resultPath(id: string) {
    const locate = this.latest(id).locate
    if (!locate) throw new Error('当前任务无可打开的结果')
    return locate()
  }
  async export(id: string, file: string) {
    const { result, paths, at, kind } = this.latest(id)
    const dir = await folder(dirname(file)),
      name = basename(file)
    if (extname(name).toLowerCase() !== '.json' || nameRisks([name]).length)
      throw new Error('请选择有效的 JSON 文件名')
    if (paths.some(p => inside(p, dir))) throw new Error('请将报告保存在原件、待查目录和仓库之外')
    const stable = await anchor(dir)
    const volumeState = await this.probe()
    const path = join(dir, name)
    authorizeDestination(path, volumeState.drives, volumeState.platform, volumeState.localRoots)
    const current = deviceAt(path, volumeState.drives)
    if (current) {
      rematch(current, volumeState.drives)
      if (
        this.confirm &&
        ['NTFS', 'APFS'].includes(current.format) &&
        !(await this.confirm({ kind: 'export', dst: path }, current, path))
      )
        throw new Error('已取消导出')
      const fresh = await this.probe()
      rematch(current, fresh.drives)
      authorizeDestination(path, fresh.drives, fresh.platform, fresh.localRoots)
    }
    await stable()
    const {
      state,
      counts,
      digest,
      differences,
      systemFiles,
      proof,
      trial,
      id: version,
      sameVolume,
      samePhysicalDisk,
    } = result
    await durableNew(
      path,
      JSON.stringify(
        {
          format: 'diskbridge-report-v1',
          at,
          kind,
          state,
          counts,
          digest,
          differences,
          systemFiles,
          proof,
          trial,
          version,
          sameVolume,
          samePhysicalDisk,
        },
        null,
        2,
      ) + '\n',
    )
  }
}

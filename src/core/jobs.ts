import { constants } from 'node:fs'
import { mkdir, mkdtemp, realpath, rm, unlink, writeFile, open } from 'node:fs/promises'
import { randomBytes, randomUUID } from 'node:crypto'
import { join, dirname, basename, resolve } from 'node:path'
import {
  alignReadback,
  compare,
  distinct,
  examine,
  folder,
  inside,
  nameRisks,
  scan,
  stamp,
  stats,
} from './inventory.ts'
import type { Counts, Difference, Work } from './inventory.ts'
import { anchor, loadInventory, protectedCopy, sameVolume, saveInventory } from './transfer.ts'
import { auditVersion, backup, checkVault, createVault, restore, recoverFiles, versions } from './vault.ts'
import type { Version } from './vault.ts'
import { makeTrial, replyTrial, verifyTrial } from './trial.ts'
import { authorizeDestination, deviceAt, rematch } from './volumes.ts'
import type { Device } from './volumes.ts'

export type Kind =
  | 'recover'
  | 'trialStart'
  | 'trialReply'
  | 'trialVerify'
  | 'copy'
  | 'record'
  | 'compare'
  | 'verify'
  | 'newBackup'
  | 'backup'
  | 'versions'
  | 'audit'
  | 'restore'
  | 'check'
  | 'demo'
export type Pick = 'folder' | 'inventory' | 'save'
export type Field = 'src' | 'dst' | 'aux'
export type Job = {
  kind: Kind
  large?: boolean
  readOnlyRepo?: boolean
  src?: string
  dst?: string
  aux?: string
  password?: string
  version?: string
  times?: boolean
}
export type Choice = { token: string; path: string; label: string; access?: Device['access'] }
export type JobResult = {
  state: 'ok' | 'attention'
  title: string
  message: string
  counts?: Counts
  differences?: Difference[]
  systemFiles?: number
  digest?: string
  output?: string
  repo?: string
  versions?: Version[]
  sameVolume?: boolean
  samePhysicalDisk?: boolean
  id?: string
  trial?: { from: string; to?: string; differentSystems?: boolean; large: boolean }
  proof?: { detected: number; remaining: number; files: number }
}
export type JobsEnv = { binary: string; tempRoot: string }
type Role = { field: Field; kind: Pick; write?: boolean }
type Granted = { choice: Choice; kind: Pick; device?: Device; check: () => Promise<void> }
const source: Role = { field: 'src', kind: 'folder' },
  target: Role = { field: 'dst', kind: 'folder', write: true }
const vault: Role = { field: 'aux', kind: 'folder', write: true }
const roles: Record<Kind, Role[]> = {
  trialStart: [target],
  trialReply: [{ ...source, write: true }],
  trialVerify: [source],
  recover: [source, target, vault],
  demo: [],
  copy: [source, target],
  record: [source, { field: 'dst', kind: 'save', write: true }],
  verify: [source, { field: 'aux', kind: 'inventory' }],
  compare: [source, { field: 'dst', kind: 'folder' }],
  newBackup: [source, target],
  backup: [source, vault],
  restore: [target, vault],
  audit: [source, vault],
  versions: [vault],
  check: [vault],
}
export function writePaths(job: Job) {
  return roles[job.kind]
    .filter(r => r.write && !(r.field === 'aux' && job.readOnlyRepo))
    .map(r => job[r.field])
    .filter((s): s is string => !!s)
}
export class Grants {
  private readonly grants = new Map<string, Granted>()
  async issue(input: string, kind: Pick, drives: Device[]): Promise<Choice> {
    if (!input || !['folder', 'save', 'inventory'].includes(kind)) throw new Error('请选择有效的位置')
    const parent = kind === 'folder' ? await folder(input) : await folder(dirname(input))
    const location = kind === 'folder' ? parent : join(parent, basename(input))
    const current = await anchor(parent)
    const dev = deviceAt(location, drives)
    const original = kind === 'inventory' ? stamp(await examine(location)) : undefined
    const choice: Choice = {
      token: randomUUID(),
      label: basename(location) || location,
      path: location,
      access: dev?.access,
    }
    this.grants.set(choice.token, {
      choice,
      kind,
      device: dev,
      check: async () => {
        await current()
        if (original !== undefined && original !== stamp(await examine(location)))
          throw new Error('清单已变化，请重新选择')
      },
    })
    if (this.grants.size > 256) this.grants.delete(this.grants.keys().next().value!)
    return choice
  }
  async resolve(request: Job, drives: Device[], localRoots: string[] = []): Promise<Job> {
    if (!request || typeof request.kind !== 'string' || !Object.hasOwn(roles, request.kind))
      throw new Error('未知任务')
    const job: Job = { kind: request.kind, times: request.times === true }
    if (request.kind === 'trialStart') job.large = request.large === true
    if (typeof request.password === 'string' && request.password.length <= 4096)
      job.password = request.password
    if (typeof request.version === 'string') job.version = request.version
    for (const r of roles[job.kind]) {
      const grant = this.grants.get(request[r.field] || '')
      if (!grant || grant.kind !== r.kind) throw new Error('请重新选择此任务所需的文件或文件夹')
      const p = grant.choice.path
      const volume = grant.device ? rematch(grant.device, drives) : undefined
      const roRepo = r === vault && job.kind !== 'backup' && volume?.access === 'ro'
      if (roRepo) job.readOnlyRepo = true
      const write = !!r.write && !roRepo
      if (!grant.device && deviceAt(p, drives)) throw new Error('目标卷已变化，请重新选择')
      if (write)
        authorizeDestination(p, drives, process.platform === 'win32' ? 'win32' : 'darwin', localRoots)
      await grant.check()
      job[r.field] = p
    }
    return job
  }
}

function differenceResult(counts: Counts, digest: string, changes: Difference[]): JobResult {
  return {
    state: changes.length ? 'attention' : 'ok',
    counts,
    digest,
    differences: changes,
    title: changes.length ? '发现 ' + changes.length + ' 项差异或名称风险' : '核对通过',
    message: changes.length
      ? '请核实以下路径，保留原件。正常编辑也可能产生差异。'
      : '相对路径、目录、文件大小与 SHA-256 均匹配。',
  }
}
async function demo(env: JobsEnv, w: Work): Promise<JobResult> {
  const parent = await realpath(env.tempRoot)
  const root = await mkdtemp(join(parent, 'DiskBridge-Demo-'))
  const check = await anchor(root)
  try {
    const src = join(root, '原创样本'),
      dest = join(root, '演练副本')
    await mkdir(join(src, '相册', '空文件夹'), { recursive: true })
    await mkdir(dest)
    const image = join(src, '相册', '旅行样本.bin'),
      doc = join(src, '拍摄记录.txt')
    await writeFile(image, randomBytes(1024 * 1024), { flag: 'wx' })
    await writeFile(doc, '山间 · 07:24\n', { flag: 'wx' })
    await writeFile(join(src, '相册', '旅行样本.xmp'), '<x:xmpmeta/>', { flag: 'wx' })
    await writeFile(join(src, '相册', '视频样本.bin'), randomBytes(4 * 1024 * 1024), { flag: 'wx' })
    const copy = await protectedCopy(src, dest, w)
    const password = randomBytes(32).toString('hex')
    const cfg = { password, repo: await createVault(dest, password, env.binary, w), binary: env.binary }
    const version = await backup(cfg, src, w)
    await checkVault(cfg, w)
    await check()
    const working = copy.output
    const damaged = join(working, '相册', '旅行样本.bin')
    const checkWorking = await anchor(working)
    const ci = await examine(damaged)
    const archived = await open(damaged, constants.O_WRONLY | (constants.O_NOFOLLOW || 0))
    try {
      if (ci.nlink !== 1n || stamp(await archived.stat({ bigint: true })) !== stamp(ci))
        throw new Error('演练样本已变化')
      await archived.writeFile(randomBytes(1024 * 1024))
      await archived.sync()
    } finally {
      await archived.close()
    }
    await checkWorking()
    await unlink(join(working, '拍摄记录.txt'))
    const audit = await auditVersion(cfg, version.id, working, { ...w, stage: '识别模拟损坏和误删' })
    const changes = audit.changes
    if (
      changes.count !== 2 ||
      !changes.items.find(i => i.code === 'changed') ||
      !changes.items.find(i => i.code === 'missing')
    ) {
      throw new Error('演练未能识别全部变化')
    }
    const result = await restore(cfg, version.id, dest, w)
    const remaining = compare(await scan(src, w), await scan(result.output, w)).count
    if (remaining) throw new Error('恢复演练没有通过')
    return {
      state: 'ok',
      title: '本机演练通过',
      message: '检测到 1 份内容改变和 1 份文件缺失。从历史版本恢复后逐项一致。仅使用临时样本。',
      counts: result.counts,
      proof: { detected: 2, remaining, files: result.counts.files },
      digest: version.digest,
    }
  } finally {
    await check()
    if (dirname(resolve(root)) === parent && basename(root).startsWith('DiskBridge-Demo-'))
      await rm(root, { recursive: true, force: true, maxRetries: 3 })
  }
}

export async function runJob(job: Job, env: JobsEnv, w: Work = {}): Promise<JobResult> {
  const { kind, src = '', dst = '', aux = '', version = '', password = '' } = job
  if (kind === 'demo') return demo(env, w)
  if (kind === 'trialStart') {
    const r = await makeTrial(dst, !!job.large, w)
    return {
      state: 'ok',
      title: '去程样本已写入并核对',
      message: '安全推出后，在第二台电脑的“新盘验收”中选择“核对并回写”，打开整个验收目录。',
      output: r.output,
      digest: r.digest,
      counts: r.counts,
      systemFiles: r.systemFiles,
      trial: { from: r.os, large: r.large },
    }
  }
  if (kind === 'trialReply') {
    const r = await replyTrial(src, w)
    return {
      state: 'ok',
      title: '回程样本已写入并核对',
      message: '只修改了新建的回程样本。安全推出后，请回第一台电脑，选择原来的外层验收目录进行只读复核。',
      output: src,
      digest: r.digest,
      counts: r.counts,
      systemFiles: r.systemFiles,
      trial: { from: r.from, to: r.os, large: r.large },
    }
  }
  if (kind === 'trialVerify') {
    const r = await verifyTrial(src, w)
    return {
      state: 'ok',
      title: r.differentSystems ? '两种系统生成的样本均已核对' : '两组样本核对通过',
      message: r.differentSystems
        ? '去程和回程内容均与固定基准一致。仅说明本次样本通过，仍需在原生系统检查文件系统并保留备份。'
        : '尚未形成两种系统之间的完整往返。本次只验证了样本内容，请在不同系统依次操作并回到第一台电脑复核。',
      counts: r.total,
      systemFiles: r.systemFiles,
      trial: { from: r.from, to: r.to, differentSystems: r.differentSystems, large: r.large },
    }
  }
  if (kind === 'copy') {
    const same = await sameVolume(src, dst)
    const r = await protectedCopy(src, dst, w)
    return {
      state: 'ok',
      title: '新副本已核对',
      message: '原件与副本已分别回读，内容一致。请保留原件。',
      output: r.output,
      counts: r.counts,
      digest: r.digest,
      sameVolume: same,
      systemFiles: r.systemFiles,
    }
  }
  if (kind === 'record') {
    const r = await saveInventory(src, dst, w)
    return {
      state: r.risks.length ? 'attention' : 'ok',
      title: '文件清单已保存',
      message: r.risks.length
        ? '清单已生成，存在跨平台名称风险。'
        : '已回读清单。请和原件分开保存，核对时选择这份 JSON 文件。',
      output: r.manifest,
      counts: r.counts,
      digest: r.digest,
      differences: r.risks,
    }
  }
  if (kind === 'compare' || kind === 'verify') {
    if (kind === 'compare') await distinct(await folder(src), await folder(dst))
    const before = kind === 'verify' ? await loadInventory(aux) : await scan(src, { ...w, stage: '核对原件' })
    const raw = await scan(kind === 'verify' ? src : dst, { ...w, stage: '读取待查文件' })
    const { data: current, systemFiles } = alignReadback(before, raw)
    const risks = nameRisks([...new Set([...Object.keys(before.entries), ...Object.keys(current.entries)])])
    const changes = compare(before, current, job.times)
    return { ...differenceResult(stats(current), before.digest, changes.items.concat(risks)), systemFiles }
  }
  if (kind === 'newBackup' && inside(await folder(src), await folder(dst)))
    throw new Error('不能在原件内创建仓库')
  const repo = kind === 'newBackup' ? await createVault(dst, password, env.binary, w) : aux
  const cfg = { repo, password, binary: env.binary, readOnly: job.readOnlyRepo === true }
  switch (kind) {
    case 'backup':
    case 'newBackup': {
      const same = await sameVolume(src, repo)
      const r = await backup(cfg, src, w)
      return {
        state: 'ok',
        title: '备份版本已保存',
        message: '已从加密仓库回读每个文件，对照原件核验通过。请单独保管密码。',
        counts: r.counts,
        digest: r.digest,
        id: r.id,
        sameVolume: same,
        repo,
        output: repo,
      }
    }
    case 'versions': {
      const list = await versions(cfg, w)
      return {
        state: 'ok',
        title: '仓库已解锁',
        message: '已找到 ' + list.length + ' 个经核对的历史版本。',
        versions: list,
      }
    }
    case 'audit': {
      const r = await auditVersion(cfg, version, src, w)
      return { ...differenceResult(r.counts, r.digest, r.changes.items), systemFiles: r.systemFiles }
    }
    case 'check': {
      const r = await checkVault(cfg, w)
      if (!r.versions || r.unpublished)
        return {
          state: 'attention',
          title: '备份版本需要复核',
          message:
            (r.versions ? '可用版本 ' + r.versions + ' 个。' : '尚无可恢复的完整版本。') +
            (r.unpublished
              ? '另有 ' + r.unpublished + ' 个未发布的数据快照，可能来自中断的备份。请保留仓库并重新备份。'
              : '请先创建备份。'),
        }
      return {
        state: 'ok',
        title: '仓库全量检查通过',
        message: '已检查全部存储数据块，共 ' + r.versions + ' 个已核验版本。可另与当前文件对照。',
      }
    }
    case 'recover': {
      const r = await recoverFiles(cfg, version, src, dst, w)
      return {
        state: 'ok',
        title: r.output ? '差异文件已找回' : '无需找回文件',
        message: r.output
          ? '已找回 ' +
            r.missing +
            ' 个缺失文件和 ' +
            r.modified +
            ' 个内容或类型改变的历史文件。原件、新增文件和其他内容均未改动。'
          : '历史版本中的普通文件均存在且内容一致。未创建目录，新增文件保持原样。',
        counts: r.counts,
        digest: r.digest,
        output: r.output,
        systemFiles: r.systemFiles,
      }
    }
    case 'restore': {
      const r = await restore(cfg, version, dst, w)
      return {
        state: 'ok',
        title: '已恢复到新目录',
        message: '已对照历史清单核对。没有替换现有文件。',
        counts: r.counts,
        digest: r.digest,
        output: r.output,
        systemFiles: r.systemFiles,
      }
    }
    default:
      throw new Error('未知任务')
  }
}

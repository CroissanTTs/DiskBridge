import {
  ArrowUpRight,
  ChevronRight,
  DatabaseBackup,
  ExternalLink,
  FileClock,
  Files,
  FolderOpen,
  HardDrive,
  History,
  Inbox,
  KeyRound,
  Play,
  Plug,
  ScanLine,
  Shield,
  ShieldCheck,
  Trash2,
  Usb,
} from 'lucide-react'
import type { LucideIcon } from 'lucide-react'
import type { Device, DeviceAction } from '../core/volumes.ts'
import type { Recent, Status } from '../core/session.ts'
import { DrivesArt } from './Artwork.tsx'
import { bytes, date, duration, headings, jobNames, Notice } from './common.tsx'
import type { UI, Page } from './common.tsx'
const icons: Record<Page, LucideIcon> = {
  trial: Usb,
  copy: Files,
  verify: ScanLine,
  backup: DatabaseBackup,
  home: HardDrive,
  settings: Plug,
  recent: History,
}
const tools: [Page, string, string][] = [
  ['copy', '复制后回读，确认内容一致', 'blue'],
  ['verify', '发现改动、丢失和新增文件', 'teal'],
  ['backup', '加密保存，按历史版本恢复', 'purple'],
]
const statusText: Record<Status, string> = {
  ok: '已通过',
  attention: '需复核',
  failed: '未完成',
  cancelled: '已取消',
}
export function HistoryList({ rows, compact = false }: { rows: Recent[]; compact?: boolean }) {
  if (!rows.length)
    return (
      <div className={'empty' + (compact ? ' compact' : '')}>
        <span>
          <Inbox size={compact ? 25 : 38} />
        </span>
        <div>
          <h3>暂无任务记录</h3>
          <p>完成一次演练或文件操作后，结果会显示在这里。</p>
        </div>
      </div>
    )
  return (
    <div className="records">
      {rows.map((row, i) => {
        const Icon =
          row.kind === 'demo'
            ? Play
            : row.kind === 'copy'
              ? Files
              : ['record', 'verify', 'compare', 'audit'].includes(row.kind)
                ? ScanLine
                : DatabaseBackup
        return (
          <div className="record" key={row.at + i}>
            <span className="mini">
              <Icon size={17} />
            </span>
            <div className="record-name">
              <span>{jobNames[row.kind]}</span>
              {!compact && <small>{date(row.at, true)}</small>}
            </div>
            <p>
              {row.counts
                ? row.counts.files.toLocaleString('zh-CN') + ' 个文件 · ' + bytes(row.counts.bytes)
                : '—'}
            </p>
            <p>{compact ? date(row.at) : duration(row.elapsed)}</p>
            <div className={'status ' + row.state}>
              <i />
              {row.differences ? row.differences + ' 项差异' : statusText[row.state]}
            </div>
          </div>
        )
      })}
    </div>
  )
}
export function HistoryPage({ ui, clear }: { ui: UI; clear: () => void }) {
  return (
    <section className="work history">
      <div className="row spread">
        <div>
          <h2>本机记录</h2>
          <p>仅保存最近 50 条任务摘要。没有文件名、路径或仓库密码。</p>
        </div>
        <button className="btn small" disabled={!ui.recent.length} onClick={clear}>
          <Trash2 size={15} />
          清空记录
        </button>
      </div>
      <HistoryList rows={ui.recent} />
    </section>
  )
}
const access = { ro: '只读', rw: '可读写', offline: '未挂载', unknown: '访问状态未知' }
const health = { good: '设备未报告故障', warning: '设备报告异常', unknown: '健康状态未知' }
export function DrivePanel({
  d,
  ui,
  action,
}: {
  d: Device
  ui: UI
  action: (d: Device, a: DeviceAction) => void
}) {
  const mac = ui.site.platform === 'darwin',
    apfs = d.provider === 'winapfs'
  const canCheck = (mac ? ['APFS', 'exFAT', 'FAT32'] : ['NTFS', 'exFAT', 'FAT32']).includes(d.format) || apfs
  const unknownID = !d.uuid && !d.connectionId
  const disabled = unknownID || !d.external
  const warning = d.health === 'warning'
  return (
    <section className="drive">
      <div className="drive-head">
        <div className="drive-icon">
          <HardDrive size={28} />
        </div>
        <div className="drive-id">
          <h2 title={d.label}>{d.label}</h2>
          <p>
            {d.bus}
            {d.linkSpeed ? ' ' + d.linkSpeed : ''} · {d.format} · {d.provider}
            {d.mount && '  ·  ' + d.mount}
          </p>
        </div>
        <span
          className={
            'status ' +
            (d.access === 'rw' && !warning && !d.protected
              ? 'ok'
              : d.access === 'ro'
                ? 'neutral'
                : 'attention')
          }
        >
          <i />
          {d.protected && d.access === 'rw' ? '写入受限' : access[d.access]}
        </span>
      </div>
      {d.size > 0 && (
        <div className="space">
          <div>
            <span>{d.free === null ? '可用空间未知' : bytes(d.free) + ' 可用'}</span>
            <span>共 {bytes(d.size)}</span>
          </div>
          {d.free !== null && <progress max={d.size} value={Math.max(0, d.size - d.free)} />}
        </div>
      )}
      <div className="drive-detail">
        <ShieldCheck size={15} />
        <span>{health[d.health]}</span>
        {typeof d.temperature === 'number' && <span> · {d.temperature} °C</span>}
        <span>·</span>
        <span>
          {d.disk} {d.device && ' / ' + d.device}
        </span>
      </div>
      {(d.note || unknownID) && (
        <Notice warning>{d.note || '系统没有提供稳定的卷标识，请用系统工具核对。'}</Notice>
      )}
      {apfs && (
        <Notice warning>
          {d.access === 'rw' && !d.protected && d.allowWrite
            ? '实验写入已启用。只用测试盘，完成后切回只读。'
            : d.allowWrite
              ? '实验写入仅限可清空的测试盘。'
              : '实体盘写入未授权或此卷受保护。请先核对 winapfs 设置。'}
        </Notice>
      )}
      <div className="drive-buttons">
        {d.mount && (
          <button
            className="btn small"
            disabled={disabled}
            onClick={() => ui.attempt(() => window.bridge.openVolume(d.key))}
          >
            <FolderOpen size={16} />
            打开
          </button>
        )}
        {d.access === 'offline' && !d.protected && (
          <button className="btn small" disabled={disabled || warning} onClick={() => action(d, 'mount')}>
            {mac ? '只读挂载' : '挂载'}
          </button>
        )}
        {canCheck && (!d.protected || apfs) && (
          <button className="btn small" disabled={disabled} onClick={() => action(d, 'verify')}>
            检查文件系统
          </button>
        )}
        {mac &&
          d.provider === '盘桥 NTFS' &&
          d.session?.canGrant &&
          !d.session.nextWrite &&
          d.access === 'ro' &&
          !d.protected &&
          !warning && (
            <button
              className="btn small caution"
              disabled={
                disabled ||
                d.session.writing ||
                !ui.site.module?.installed ||
                !ui.site.module.enabled ||
                !ui.site.module.locationMatches ||
                !ui.site.module.groupAvailable ||
                ui.site.module.otherNTFS
              }
              onClick={() => action(d, 'write')}
            >
              恢复自动写入
            </button>
          )}
        {mac && d.provider === '盘桥 NTFS' && d.session?.nextWrite && (
          <button className="btn small" disabled={disabled} onClick={() => action(d, 'readonly')}>
            设为只读
          </button>
        )}
        {mac && d.format === 'NTFS' && !d.session && d.access !== 'rw' && (
          <button className="btn small" onClick={() => ui.go('settings')}>
            {ui.site.module ? '配置 NTFS 驱动' : '了解 NTFS 权限'}
          </button>
        )}
        {apfs && d.access === 'ro' && d.allowWrite && !warning && (
          <button className="btn small caution" disabled={disabled} onClick={() => action(d, 'write')}>
            实验性写入
          </button>
        )}
        {apfs && (d.access === 'rw' || (d.access === 'ro' && d.note.startsWith('read-only:'))) && (
          <button className="btn small" disabled={disabled} onClick={() => action(d, 'readonly')}>
            {d.access === 'rw' ? '切回只读' : '取消写入偏好'}
          </button>
        )}
        <button className="btn small push" disabled={disabled} onClick={() => action(d, 'eject')}>
          安全推出
        </button>
      </div>
    </section>
  )
}
export function Overview({ ui, action }: { ui: UI; action: (d: Device, a: DeviceAction) => void }) {
  const { drives, alerts } = ui.site
  return (
    <div className="overview">
      {ui.site.driverWarning && <Notice warning>{ui.site.driverWarning}</Notice>}
      {alerts.map(note => (
        <Notice key={note} warning>
          {note}
        </Notice>
      ))}
      {!drives.length ? (
        <section className="hero">
          <DrivesArt />
          <div className="herotext">
            <h2>{alerts.length ? '暂时无法确认外置盘' : '等待连接移动硬盘'}</h2>
            <p>
              不用接硬盘，先用临时样本体验安全复制、
              <br className="wide" />
              损坏检测和文件恢复。
            </p>
            <div className="row">
              <button className="btn primary" onClick={() => ui.run({ kind: 'demo' })}>
                <Play size={15} fill="currentColor" />
                开始本机演练
              </button>
              <button className="btn ghost" onClick={() => ui.go('settings')}>
                配置驱动
                <ChevronRight size={16} />
              </button>
            </div>
          </div>
        </section>
      ) : (
        <div className="drives">
          {drives.map((d, i) => (
            <DrivePanel key={d.key + i} d={d} ui={ui} action={action} />
          ))}
        </div>
      )}
      <div className="sect">
        <h2>常用工具</h2>
      </div>
      <div className="tools">
        {tools.map(([id, sub, color]) => {
          const Icon = icons[id]
          return (
            <button className="tool" key={id} aria-label={'打开' + headings[id]} onClick={() => ui.go(id)}>
              <div className="row spread">
                <span className={'tile ' + color}>
                  <Icon size={22} />
                </span>
                <ArrowUpRight size={18} />
              </div>
              <h3>{headings[id]}</h3>
              <p>{sub}</p>
            </button>
          )
        })}
      </div>
      <div className="sect">
        <h2>最近任务</h2>
        <button className="link" onClick={() => ui.go('recent')}>
          查看全部
          <ChevronRight size={15} />
        </button>
      </div>
      <HistoryList compact rows={ui.recent.slice(0, 3)} />
    </div>
  )
}
export function Settings({ ui }: { ui: UI }) {
  const mac = ui.site.platform === 'darwin'
  const inspect = async () => {
    const checked = await ui.attempt(() => window.bridge.checkInstaller('win'))
    if (checked)
      ui.info(
        '安装包校验通过',
        checked.title +
          ' 的文件大小和 SHA-256 与指定的官方发布包一致。' +
          '此 Windows 安装包未签名，写入功能仍处于实验阶段。' +
          '本次只核对了文件，没有安装或运行它。',
        checked.name + '\nSHA-256\n' + checked.sha256,
      )
  }
  const module = ui.site.module
  const ready =
    module?.installed &&
    module.enabled &&
    module.locationMatches &&
    module.groupAvailable &&
    !module.otherNTFS
  const state = !module
    ? '未连接扩展'
    : !module.installed
      ? '等待系统注册'
      : !module.locationMatches
        ? '请核对应用位置'
        : !module.groupAvailable
          ? '授权目录不可用'
          : module.otherNTFS
            ? '检测到其他扩展'
            : module.enabled
              ? '已启用'
              : '待启用'
  const installed = !mac && ui.site.driverInstalled
  return (
    <div className="settings">
      <section className="work">
        <div className="row spread">
          <h2>跨系统读写</h2>
          <span className="chip">当前系统 · {mac ? 'macOS' : 'Windows'}</span>
        </div>
        <p className="caption">
          Mac 上的 APFS 和 Windows 上的 NTFS 可直接使用。跨系统写入前，请先核对设备总览中的驱动和权限。
        </p>
        <Notice warning>
          首次配置请断开旧盘，只连接可清空的测试盘。第三方驱动可能在接入时自动挂载设备。盘桥不会自动安装驱动、格式化或原地修复。
        </Notice>
        {ui.site.driverWarning && <Notice warning>{ui.site.driverWarning}</Notice>}
        {mac && (
          <div className="provider">
            <div className="row">
              <div className="tile blue">
                <HardDrive size={21} />
              </div>
              <div className="adapt">
                <h3>盘桥 NTFS</h3>
                <p>自研读写引擎 · FSKit · Apple 芯片 · macOS 26.4 及以上</p>
              </div>
              <span className={'status ' + (ready ? 'ok' : 'neutral')}>
                <i />
                {state}
              </span>
            </div>
            {!module ? (
              <>
                <p>
                  GitHub 文件工具包不含 NTFS
                  驱动。可以从已挂载的卷读取文件、核对内容，并将备份保存到其他可写位置。
                </p>
                <p>
                  若设备总览显示只读，请将文件复制到可写卷后再编辑。Finder 写入需要单独配置的文件系统驱动。
                </p>
              </>
            ) : (
              <>
                <p>
                  先安全推出硬盘，退出其他 NTFS 管理器。在“系统设置 → 通用 → 登录项与扩展 →
                  文件系统扩展”中只启用一种 NTFS 驱动。切换后重新连接测试盘。
                </p>
                <p>
                  启用盘桥 NTFS 后，外接 NTFS 数据卷通过检查即可直接在 Finder
                  保存文件，无需逐盘设置。如需保护某个卷，可选择“设为只读”，安全推出并重连后生效。
                </p>
                <p>
                  仅限已备份的普通 NTFS 3.1
                  测试卷。发现卷未正常关闭、日志异常或不支持的布局时会限制写入。请用“安全推出”完成校验，意外中断后先在同一台
                  Mac 重新接入。
                </p>
                <div className="row">
                  <button
                    className="btn small"
                    onClick={() => ui.attempt(() => window.bridge.driver('extensions'))}
                  >
                    打开文件系统扩展
                    <ExternalLink size={14} />
                  </button>
                </div>
              </>
            )}
          </div>
        )}
        <div className="provider">
          <div className="row">
            <div className="tile teal">
              <HardDrive size={21} />
            </div>
            <div className="adapt">
              <h3>Windows 电脑上的 APFS</h3>
              <p>可选第三方驱动 · winapfs 0.8.0 · x64</p>
            </div>
            {!mac && (
              <span className={'status ' + (installed ? 'ok' : 'neutral')}>
                <i />
                {installed ? '检测到应用' : '默认位置未检测到'}
              </span>
            )}
          </div>
          <p>
            需要 WinFsp 和 winapfs 服务。安装包未签名。APFS
            默认只读，实体盘写入仍是实验功能。仅在测试盘上通过托盘菜单开启 Allow writing to disks
            (experimental)，完成后请关闭。
          </p>
          <div className="row">
            {installed && (
              <button
                className="btn small"
                onClick={() => ui.attempt(() => window.bridge.driver('installed'))}
              >
                打开驱动管理器
              </button>
            )}
            <button className="btn small" aria-label="校验 winapfs 安装包" onClick={inspect}>
              <ShieldCheck size={15} />
              校验安装包
            </button>
            <button
              className="link"
              aria-label="查看 winapfs 发布页"
              onClick={() => ui.attempt(() => window.bridge.driver('win'))}
            >
              查看项目发布页
              <ExternalLink size={14} />
            </button>
          </div>
        </div>
      </section>
      <section className="work">
        <h2>维护与恢复</h2>
        <div className="tip">
          <FileClock />
          <div>
            <h3>先留基准，再定期核对</h3>
            <p>
              首次复制或备份后，请将清单和有效副本保存在另一块物理盘。文件内容发生变化时，先确认是否为正常编辑。
            </p>
          </div>
        </div>
        <div className="tip">
          <Shield />
          <div>
            <h3>文件系统与文件内容分开检查</h3>
            <p>
              设备页提供原生结构检查。NTFS 请到 Windows 检查，APFS 优先在 Mac
              检查。报告硬件异常时先停止写入，避免反复扫描。
            </p>
          </div>
        </div>
        <div className="tip">
          <KeyRound />
          <div>
            <h3>从完好版本恢复</h3>
            <p>
              恢复到新目录，核对后再决定如何处理现有文件。没有可信副本时，无法保证还原丢失的内容。仓库密码请单独保管。
            </p>
          </div>
        </div>
        <div className="footlinks">
          <button className="btn" onClick={() => ui.run({ kind: 'demo' })}>
            <Play size={15} />
            开始本机演练
          </button>
          <p>DiskBridge {ui.site.version} · restic 0.20.0</p>
        </div>
      </section>
    </div>
  )
}

import type { Device } from './volumes.ts'

export type ModuleStatus = {
  installed: boolean
  enabled: boolean
  locationMatches: boolean
  groupAvailable: boolean
  otherNTFS: boolean
}

export type BridgeSession = {
  bsd: string
  token: string
  mode: 'read-only' | 'read-write' | 'stopped'
  reason?: string
  recovery?: 'interrupted' | 'after-end'
  canGrant: boolean
  nextWrite: boolean
  writing: boolean
}

export function moduleStatus(v: unknown): ModuleStatus | undefined {
  const o = v as ModuleStatus
  return o &&
    [o.installed, o.enabled, o.locationMatches, o.groupAvailable, o.otherNTFS].every(
      x => typeof x === 'boolean',
    )
    ? o
    : undefined
}

const deviceName = /^disk[0-9]+(?:s[0-9]+)*$/
const nonce = /^[\da-f]{8}(?:-[\da-f]{4}){3}-[\da-f]{12}$/i
export function mountProvider(device: string, mount: string, listing: string) {
  if (!deviceName.test(device) || !/^\/Volumes\/[^/\r\n\0]+$/.test(mount)) return
  const prefix = '/dev/' + device + ' on '
  const rows = listing.split('\n').filter(line => line.startsWith(prefix))
  if (rows.length !== 1 || !rows[0].endsWith(')')) return
  if (rows[0].startsWith(prefix + mount + ' (diskbridgentfs,')) return '盘桥 NTFS'
  if (rows[0].startsWith(prefix + mount + ' (volisle,')) return 'Volisle'
}

function isSession(d: Device, v: unknown): v is BridgeSession {
  const s = v as BridgeSession
  return (
    !!s &&
    s.bsd === d.device &&
    typeof s.token === 'string' &&
    nonce.test(s.token) &&
    ['read-only', 'read-write', 'stopped'].includes(s.mode) &&
    [s.writing, s.nextWrite, s.canGrant].every(v => typeof v === 'boolean') &&
    (s.reason === undefined || typeof s.reason === 'string') &&
    (s.recovery === undefined || s.recovery === 'interrupted' || s.recovery === 'after-end')
  )
}
const reasons: Record<string, string> = {
  requested: '系统本次要求只读挂载。',
  preference: '已为此卷设置只读。如需保存文件，请恢复自动写入。',
  group: '无法打开本机授权目录。请检查应用签名和扩展位置。',
  resource: 'macOS 只提供了只读资源。请检查设备写保护和挂载方式。',
  'check:scope': '未确认这是外接数据卷或本地磁盘镜像，保持只读。',
  'check:preference': '无法核实本机读写设置，已停止自动写入。请保留本地日志。',
  'check:boot': '备份引导扇区与主引导扇区不一致。请保留原盘并先复制可读文件。',
  'check:mirror': '文件记录表与其镜像不一致。请保留原盘并先复制可读文件。',
  'check:layout': '此卷的布局或文件记录超出支持范围，保持只读。',
  'check:hibernation': '发现 Windows 休眠文件。请在 Windows 检查休眠状态并完全关机。',
  writeProtected: '设备或转接器报告写保护。',
  unsupported: '卷标识或本地授权目录不可用。',
  'check:dirty': '卷未正常关闭。请先留存副本，再到 Windows 检查。',
  'check:hibernated': 'Windows 处于休眠或快速启动状态。请回到 Windows 完全关机后重试。',
  'check:log': '无法确认 NTFS 日志已安全关闭。请先留存副本，再到 Windows 检查。',
  'journal:busy': '同一卷标识的日志正在使用或无法加锁。请检查是否连接了克隆盘。',
}

export function withSession(device: Device, raw: unknown): Device {
  const d: Device = { ...device, session: undefined }
  if (d.provider !== '盘桥 NTFS' || d.format !== 'NTFS') return d
  if (!isSession(d, raw)) {
    d.note = '无法核实盘桥扩展会话，已暂停 App 内写入。请检查系统扩展后刷新。'
    if (d.access === 'rw') d.access = 'unknown'
    return d
  }
  const s = (d.session = raw)
  const notes: string[] = []
  if (s.recovery)
    notes.push(
      s.recovery === 'after-end'
        ? '上次退出后部分写入未落盘，已回滚。请核对最近文件。'
        : '上次写入中断，已回滚未完成的更改。请核对最近文件。',
    )
  if (d.protected || d.health === 'warning') notes.push(device.note)
  if (s.mode === 'stopped') {
    d.access = 'unknown'
    notes.push('扩展已停止写入。请保留日志和原盘，勿强制卸载。')
  } else if (
    (s.mode === 'read-write' && (d.access !== 'rw' || s.reason !== undefined)) ||
    (s.mode === 'read-only' && d.access !== 'ro')
  ) {
    d.access = 'unknown'
    notes.push('系统与驱动报告的权限不一致，已暂停 App 内写入。')
  } else if (s.mode === 'read-write') {
    if (!s.nextWrite) notes.push('已设为只读。当前 Finder 挂载仍可写，安全推出并重连后生效。')
    else if (s.writing) notes.push('正在写入，请勿断开设备。')
  } else if (s.nextWrite && s.reason === 'preference') {
    notes.push('已恢复自动写入。安全推出整盘并重连，检查通过后即可写入。')
  } else {
    const reason = s.reason || ''
    notes.push(
      Object.hasOwn(reasons, reason)
        ? reasons[reason]
        : reason.startsWith('journal:')
          ? '恢复日志冲突或异常，保持只读。先复制可读文件并保留日志。'
          : '未通过安全预检，保持只读。请先备份并到 Windows 核实。',
    )
  }
  d.note = notes.filter(Boolean).join(' ')
  return d
}

export function sessionCommand(d: Device, write: boolean) {
  const s = d.session
  if (
    !d.external ||
    d.provider !== '盘桥 NTFS' ||
    d.format !== 'NTFS' ||
    !isSession(d, s) ||
    !/^\/Volumes\/[^/\r\n\0]+$/.test(d.mount) ||
    !deviceName.test(d.device) ||
    (!d.device.startsWith(d.disk + 's') && d.device !== d.disk) ||
    !/^[1-9]\d{0,15}$/.test(d.connectionId || '')
  ) {
    throw new Error('无法核实盘桥 NTFS 当前连接，请刷新')
  }
  if (
    write &&
    (d.access !== 'ro' ||
      s.mode !== 'read-only' ||
      !s.canGrant ||
      s.nextWrite ||
      s.writing ||
      s.reason !== 'preference' ||
      d.health === 'warning' ||
      d.protected)
  ) {
    throw new Error('此卷未通过写入保护检查')
  }
  if (!write && !s.nextWrite) throw new Error('当前卷未启用自动写入')
  return [write ? 'allow' : 'revoke', d.device, d.mount, s.token]
}

// System Profiler exposes the negotiated USB rate per port. A name, connector
// or Thunderbolt host limit cannot identify the downstream USB device.
export function usbSpeed(disk: Record<string, unknown>, rows: unknown): string | undefined {
  if (disk.BusProtocol !== 'USB' || typeof disk.DeviceTreePath !== 'string' || !Array.isArray(rows)) return
  const id = /@([0-9a-f]{1,8})(?:\/[^/@]*)*$/i.exec(disk.DeviceTreePath)
  if (!id) return
  const matches: string[] = []
  const port = Number.parseInt(id[1], 16)
  function walk(group: unknown[], level: number) {
    if (level > 16) return
    for (const item of group) {
      if (!item || typeof item !== 'object') continue
      const node = item as Record<string, unknown>
      if (Array.isArray(node._items)) walk(node._items, level + 1)
      const location = node.USBKeyLocationID,
        rate = node.USBDeviceKeyLinkSpeed
      if (
        typeof location === 'string' &&
        /^0x[0-9a-f]{1,8}$/i.test(location) &&
        Number.parseInt(location.slice(2), 16) === port &&
        typeof rate === 'string'
      )
        matches.push(rate)
    }
  }
  walk(rows, 0)
  if (matches.length !== 1) return
  const value = /^(?:Up to )?(\d{1,5}(?:\.\d{1,3})?)\s*([MGK])b(?:it)?(?:\/s|ps)$/i.exec(matches[0])
  if (value && Number(value[1]) > 0) return value[1] + ' ' + value[2].toUpperCase() + 'b/s'
}

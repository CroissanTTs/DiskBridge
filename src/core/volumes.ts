import { mountProvider, sessionCommand, type BridgeSession, type ModuleStatus } from './driver.ts'
import { inside } from './inventory.ts'
import { win32 } from 'node:path'
export type Access = 'ro' | 'rw' | 'offline' | 'unknown'
export type Health = 'good' | 'warning' | 'unknown'
export type DeviceAction = 'eject' | 'verify' | 'mount' | 'write' | 'readonly'
export type Device = {
  key: string
  connectionId?: string
  session?: BridgeSession
  uuid: string
  disk: string
  device: string
  label: string
  mount: string
  format: string
  provider: string
  bus: string
  linkSpeed?: string
  access: Access
  external: boolean
  health: Health
  note: string
  size: number
  free: number | null
  allowWrite: boolean
  protected: boolean
  temperature?: number | null
}
export type InventoryState = {
  drives: Device[]
  localRoots?: string[]
  platform: 'darwin' | 'win32'
  driverInstalled: boolean
  module?: ModuleStatus
  driverWarning?: string
  alerts: string[]
  checkedAt: string
}
export type MacInfo = Record<string, unknown>
export const MAC_DEVICE = /^disk[0-9]+(?:s[0-9]+){0,2}$/
const DRIVE = /^[A-Z]:$/i
const UUID = /^(?:[a-f0-9]{32}|[a-f0-9]{8}(?:-[a-f0-9]{4}){3}-[a-f0-9]{12})$/i
function text(v: unknown) {
  return typeof v === 'string' ? v : ''
}
function number(v: unknown) {
  return typeof v === 'number' && Number.isFinite(v) && v >= 0 ? v : 0
}
export function formatName(s: string) {
  if (/volisle|ntfs|mountee/i.test(s)) return 'NTFS'
  if (/apfs/i.test(s)) return 'APFS'
  if (/exfat/i.test(s)) return 'exFAT'
  if (/msdos|fat32/i.test(s)) return 'FAT32'
  return s || '未知格式'
}
export function macVolume(v: MacInfo, d: MacInfo, roles: string[] = [], mountTable = ''): Device {
  const descriptors = [text(v.FilesystemType), text(v.FilesystemName), text(v.FileSystemPersonality)].filter(
    Boolean,
  )
  // Some FSKit mounts have no FilesystemType or personality in diskutil.
  // An exact device + path match may identify them, never grant access.
  const active = mountProvider(text(v.DeviceIdentifier), text(v.MountPoint), mountTable)
  // A physical Basic Data partition can also be mislabelled MS-DOS despite
  // an active DiskBridge FSKit mount. Route it through the session checks.
  const bridgeFallback =
    active === '盘桥 NTFS' &&
    v.Content === 'Microsoft Basic Data' &&
    text(v.FilesystemType).toLowerCase() === 'msdos'
  const raw =
    (bridgeFallback ? 'diskbridgentfs' : '') ||
    descriptors.find(x => /diskbridge\s*ntfs|volisle|xntfs|ntfs3g/i.test(x)) ||
    descriptors.find(x => /ntfs|apfs|exfat|fat32|msdos/i.test(x)) ||
    descriptors[0] ||
    (active === '盘桥 NTFS' ? 'diskbridgentfs' : active || '')
  const mount = text(v.MountPoint)
  const format = formatName(raw)
  const device = text(v.DeviceIdentifier),
    disk = text(d.DeviceIdentifier)
  const uuid = text(v.VolumeUUID) || text(v.DiskUUID)
  const smart = text(d.SMARTStatus) || text(v.SMARTStatus)
  const health: Health = /^verified$/i.test(smart)
    ? 'good'
    : /fail|error|warn/i.test(smart)
      ? 'warning'
      : 'unknown'
  const protect =
    format === '未知格式' ||
    !!v.APFSSnapshot ||
    !!v.Locked ||
    !!v.OSInternalMedia ||
    roles.some(r =>
      /^(Backup|System|Preboot|Recovery|VM|Update|Hardware|Enterprise|XART|iSCPreboot|Data)$/i.test(r),
    )
  const access: Access = !mount
    ? 'offline'
    : v.ReadOnlyVolume === true ||
        v.ReadOnlyMedia === true ||
        v.Writable === false ||
        d.ReadOnlyMedia === true ||
        v.WritableMedia === false ||
        v.WritableVolume === false ||
        d.WritableMedia === false
      ? 'ro'
      : v.WritableVolume === true
        ? 'rw'
        : 'unknown'
  const provider = /diskbridge\s*ntfs/i.test(raw)
    ? '盘桥 NTFS'
    : /volisle/i.test(raw)
      ? 'Volisle'
      : /xntfs|ntfs3g/i.test(raw)
        ? 'xntfs'
        : format === 'NTFS' && access === 'rw'
          ? 'NTFS 扩展'
          : 'macOS'
  return {
    key: 'mac-' + device + '-' + uuid,
    uuid,
    disk,
    device,
    label: text(v.VolumeName) || text(v.MediaName) || device,
    mount,
    format,
    provider,
    bus: text(d.BusProtocol) || text(d.DeviceProtocol) || '外置设备',
    access,
    external: d.Internal === false && !d.OSInternalMedia && !v.Internal,
    health,
    protected: protect,
    allowWrite: false,
    note: protect
      ? '卷格式未知或受保护，仅查看'
      : health === 'warning'
        ? '硬盘报告异常，请停止写入'
        : access === 'ro' && format === 'NTFS'
          ? '当前只读，需由 NTFS 驱动接管才能写入'
          : '',
    size: number(v.APFSContainerSize) || number(v.TotalSize) || number(v.Size),
    free: mount
      ? typeof v.APFSContainerFree === 'number'
        ? number(v.APFSContainerFree)
        : typeof v.FreeSpace === 'number'
          ? number(v.FreeSpace)
          : null
      : null,
  }
}

export type WinDisk = {
  number: number
  external: boolean
  boot?: boolean
  health?: string
  size?: number
  bus?: string
  smart?: Health
  name?: string
  temp?: number | null
  volumes: {
    letter: string
    name: string
    format: string
    uuid?: string
    size: number
    free: number
    readOnly?: boolean
    health?: string
  }[]
}
type WinService = {
  allowWrite: boolean
  rows: {
    label: string
    uuid: string
    disk: number
    state: string
    letter: string
    mode: string
    note: string
  }[]
}
export function parseWinService(output: string): WinService {
  const rows: WinService['rows'] = []
  const allowWrite = /^disk writes allowed \(AllowDiskWrites=1\)\r?$/m.test(output)
  for (const line of output.split(/\r?\n/)) {
    const m = line.match(
      /^(.*?)\s+([A-Z]:|-)\s+([a-z-]+)\s+(rw|ro|-)\s+([0-9a-f-]+)\s+\\\\\.\\PhysicalDrive(\d+)(?:\s+#\s*(.*))?\s*$/i,
    )
    if (!m || !UUID.test(m[5])) continue
    rows.push({
      label: m[1].trim(),
      uuid: m[5],
      disk: Number(m[6]),
      state: m[3],
      letter: m[2].toUpperCase(),
      mode: m[4],
      note: m[7] || '',
    })
  }
  return { allowWrite, rows }
}
export function windowsVolumes(
  disks: WinDisk[],
  svc: WinService = { allowWrite: false, rows: [] },
): Device[] {
  const out: Device[] = []
  for (const d of disks) {
    if (d.boot || !d.external || !Number.isInteger(d.number) || d.number < 0) continue
    const disk = 'PhysicalDrive' + d.number
    const health: Health = /warning|unhealthy|fail/i.test(d.health || '') ? 'warning' : d.smart || 'unknown'
    const common = {
      disk,
      external: true,
      temperature: d.temp,
      health,
      bus: d.bus || 'USB',
      protected: false,
    }
    const rows = svc.rows.filter(r => r.disk === d.number)
    for (const a of rows) {
      const gv = d.volumes.find(v => v.letter === a.letter)
      const risky = /error|unhealthy|unclean|fail|dirty|blocked/i.test(a.note)
      const access: Access =
        a.state !== 'mounted' || !DRIVE.test(a.letter)
          ? 'offline'
          : a.mode === 'rw'
            ? 'rw'
            : a.mode === 'ro'
              ? 'ro'
              : 'unknown'
      const unmounted =
        a.state === 'unmounted' && a.note === 'unmounted; mount it again from the menu, or reconnect the disk'
      const permissionConflict = access === 'rw' && !svc.allowWrite
      const protectedVolume =
        permissionConflict || (!unmounted && !!a.note) || !['mounted', 'unmounted'].includes(a.state)
      out.push({
        ...common,
        key: 'apfs-' + a.uuid,
        uuid: a.uuid,
        label: a.label || 'APFS',
        format: 'APFS',
        provider: 'winapfs',
        device: a.letter,
        mount: access === 'offline' ? '' : a.letter + '\\',
        access,
        size: gv?.size ?? number(d.size),
        free: gv?.free ?? null,
        health: risky ? 'warning' : health,
        note: a.note || (permissionConflict ? '卷状态与实体盘授权不一致，请先切回只读并刷新。' : ''),
        allowWrite: svc.allowWrite && !protectedVolume,
        protected: protectedVolume,
      })
    }
    for (const v of d.volumes) {
      if (!DRIVE.test(v.letter) || rows.some(r => r.letter === v.letter)) continue
      const format = formatName(v.format)
      out.push({
        ...common,
        key: 'win-' + disk + '-' + v.letter + '-' + (v.uuid || ''),
        uuid: v.uuid || '',
        device: v.letter,
        label: v.name || v.letter,
        mount: v.letter + '\\',
        format,
        provider: 'Windows',
        access: v.readOnly === true ? 'ro' : v.readOnly === false ? 'rw' : 'unknown',
        size: v.size,
        free: v.free,
        health: /warning|unhealthy|fail/i.test(v.health || '') ? 'warning' : health,
        protected: format === '未知格式',
        allowWrite: false,
        note: '',
      })
    }
    if (!rows.length && !d.volumes.length) {
      out.push({
        ...common,
        key: 'offline-' + disk,
        uuid: '',
        device: '',
        label: d.name || disk,
        mount: '',
        access: 'offline',
        format: '未识别',
        provider: 'Windows',
        allowWrite: false,
        protected: true,
        size: number(d.size),
        free: null,
        note: '没有可访问的盘符。请确认格式和驱动，勿初始化已有资料的盘。',
      })
    }
  }
  return out
}

function macConnection(d: Device) {
  return MAC_DEVICE.test(d.device) && /^disk\d+$/.test(d.disk) && /^[1-9]\d{0,15}$/.test(d.connectionId ?? '')
}
export function rematch(original: Device, current: Device[]): Device {
  const candidates = current.filter(
    d =>
      d.key === original.key &&
      d.disk === original.disk &&
      d.device === original.device &&
      d.uuid === original.uuid &&
      d.connectionId === original.connectionId &&
      d.mount === original.mount &&
      d.size === original.size &&
      d.format === original.format &&
      d.provider === original.provider &&
      d.allowWrite === original.allowWrite &&
      d.session?.token === original.session?.token &&
      d.session?.nextWrite === original.session?.nextWrite &&
      d.session?.mode === original.session?.mode &&
      d.access === original.access &&
      d.external === original.external &&
      d.protected === original.protected,
  )
  if (candidates.length !== 1 || !original.external || (!original.uuid && !macConnection(original)))
    throw new Error('卷标识或访问状态已变化，请刷新后重新选择')
  if (original.uuid && current.filter(d => d.uuid.toLowerCase() === original.uuid.toLowerCase()).length > 1)
    throw new Error('卷标识重复，已停止操作')
  return candidates[0]
}
export function deviceAt(path: string, drives: Device[]) {
  const useWin = DRIVE.test(path.slice(0, 2))
  const matches = drives
    .filter(
      v =>
        v.mount &&
        (useWin ? win32.parse(path).root.toLowerCase() === v.mount.toLowerCase() : inside(v.mount, path)),
    )
    .sort((a, b) => b.mount.length - a.mount.length)
  const first = matches[0]
  if (first && matches[1]?.mount.length === first.mount.length)
    throw new Error('挂载点重复，请核对盘符并刷新')
  return first
}
export function authorizePath(path: string, drives: Device[], write: boolean) {
  const d = deviceAt(path, drives)
  if (!d) return
  if (write) {
    if (d.health === 'warning') throw new Error('硬盘或卷状态异常，已停止写入')
    if (d.protected) throw new Error('受保护的卷不允许写入')
    if (
      d.provider === '盘桥 NTFS' &&
      (!d.session?.nextWrite || d.session.mode !== 'read-write' || d.session.bsd !== d.device)
    )
      throw new Error('盘桥 NTFS 写入授权或会话未确认')
    if (d.access === 'rw' && d.provider === 'winapfs' && !d.allowWrite)
      throw new Error('未确认实体盘写入授权，请切回只读并刷新')
    if (d.access !== 'rw') throw new Error(d.access === 'ro' ? '该卷为只读' : '该卷的写入能力未确认')
  }
}

// A missing driver or a failed probe must not turn an unknown mount into
// an implicitly trusted local drive. Internal Windows letters come from
// the same inventory, not the renderer.
export function authorizeDestination(
  path: string,
  drives: Device[],
  platform: 'darwin' | 'win32',
  localRoots: string[] = [],
) {
  const d = deviceAt(path, drives)
  if (d) {
    authorizePath(path, drives, true)
    return
  }
  if (platform === 'darwin') {
    if (inside('/Volumes', path)) throw new Error('该外置卷的写入状态未确认，请刷新设备并重新选择')
  } else {
    const root = win32.parse(path).root
    if (!/^[a-z]:\\$/i.test(root) || !localRoots.some(x => x.toUpperCase() === root.toUpperCase())) {
      throw new Error('无法确认此路径对应的本机磁盘，请刷新设备并重新选择可用盘符')
    }
  }
}

export type ToolRequest = {
  tool: 'diskutil' | 'chkdsk' | 'winapfs' | 'hotplug' | 'diskbridge'
  args: string[]
}
export function deviceCommand(d: Device, action: DeviceAction, platform: 'win32' | 'darwin'): ToolRequest {
  if (!d.external) throw new Error('仅支持明确识别的外置设备')
  if (!d.uuid && !(platform === 'darwin' && macConnection(d))) throw new Error('设备标识缺失')
  if (d.health === 'warning' && action !== 'eject' && action !== 'readonly' && action !== 'verify')
    throw new Error('设备报告异常')
  if (platform === 'darwin') {
    if (!MAC_DEVICE.test(d.device) || !/^disk\d+$/.test(d.disk)) throw new Error('设备标识无效')
    if (action === 'write' || action === 'readonly')
      return { tool: 'diskbridge', args: sessionCommand(d, action === 'write') }
    if (action === 'eject') return { tool: 'diskutil', args: ['eject', d.disk] }
    if (action === 'mount' && d.access === 'offline' && !d.protected)
      return { tool: 'diskutil', args: ['mount', 'readOnly', d.device] }
    if (action === 'verify') {
      if (d.format === 'NTFS') throw new Error('请到 Windows 使用 CHKDSK 检查 NTFS')
      if (!['APFS', 'exFAT', 'FAT32'].includes(d.format) || d.protected)
        throw new Error('此卷不支持在本机检查')
      return { tool: 'diskutil', args: ['verifyVolume', d.device] }
    }
  } else if (d.provider === 'winapfs') {
    if (!UUID.test(d.uuid)) throw new Error('APFS 设备标识无效')
    if (action === 'write' && (!d.allowWrite || d.access !== 'ro' || d.protected))
      throw new Error('请先核对卷状态及 winapfs 的实体盘授权')
    if (action === 'write' || action === 'readonly')
      return { tool: 'winapfs', args: ['ctl', 'set', d.uuid, 'ReadWrite', action === 'write' ? '1' : '0'] }
    if (
      action === 'eject' ||
      action === 'verify' ||
      (action === 'mount' && d.access === 'offline' && !d.protected)
    )
      return { tool: 'winapfs', args: ['ctl', action, d.uuid] }
  } else {
    if (!DRIVE.test(d.device)) throw new Error('设备标识无效')
    if (action === 'verify' && ['NTFS', 'exFAT', 'FAT32'].includes(d.format))
      return { tool: 'chkdsk', args: [d.device] }
    if (action === 'eject') return { tool: 'hotplug', args: ['shell32.dll,Control_RunDLL', 'hotplug.dll'] }
  }
  throw new Error('当前系统或格式不支持此操作')
}

// winapfs persists an individual preference and may fall back to read-only
// after a successful "ctl set". Verify the observed mode before advertising it.
export async function switchWinMode(
  old: Device,
  action: 'write' | 'readonly',
  send: (args: string[]) => Promise<void>,
  scan: () => Promise<Device[]>,
) {
  const command = deviceCommand(old, action, 'win32')
  const uncertain = '未确认卷状态。请在 winapfs 中核对已保存的读写偏好，并关闭实验性写入。'
  try {
    await send(command.args)
  } catch {
    throw new Error('驱动操作未完成。' + uncertain)
  }
  const fresh = async () => {
    const rows = (await scan()).filter(d => d.uuid.toLowerCase() === old.uuid.toLowerCase())
    const next = rows[0]
    if (
      rows.length !== 1 ||
      next.disk !== old.disk ||
      next.provider !== 'winapfs' ||
      next.size !== old.size ||
      next.device !== old.device ||
      next.mount !== old.mount ||
      !next.external ||
      next.format !== 'APFS'
    )
      throw new Error(uncertain)
    return next
  }
  const current = await fresh()
  if (action === 'readonly' && current.access === 'ro') return 'ro'
  if (
    action === 'write' &&
    current.access === 'rw' &&
    !current.protected &&
    current.health !== 'warning' &&
    current.allowWrite
  )
    return 'rw'
  if (action === 'write' && (current.access === 'ro' || current.access === 'rw')) {
    try {
      await send(deviceCommand(current, 'readonly', 'win32').args)
    } catch {
      throw new Error(uncertain)
    }
    if ((await fresh()).access === 'ro')
      throw new Error('未能安全开启写入，已请求撤销写入偏好，并确认当前卷只读。')
  }
  throw new Error(uncertain)
}

import { usbSpeed, mountProvider, withSession, moduleStatus, type ModuleStatus } from './driver.ts'
import { execFile } from 'node:child_process'
import { promisify } from 'node:util'
import { lstat, statfs, realpath } from 'node:fs/promises'
import { win32, dirname, posix } from 'node:path'
import { profile, verifyWinTools } from './packages.ts'
import plist from 'plist'
import {
  MAC_DEVICE,
  deviceCommand,
  macVolume,
  parseWinService,
  rematch,
  windowsVolumes,
  switchWinMode,
} from './volumes.ts'
import type { Device, DeviceAction, InventoryState, MacInfo, WinDisk } from './volumes.ts'

const exec = promisify(execFile)
const diskutil = '/usr/sbin/diskutil'
const winRoot = process.env.SystemRoot || 'C:\\Windows'
const sys = win32.join(winRoot, 'System32')
const winFolder = win32.join(
  process.env.ProgramW6432 || process.env.ProgramFiles || 'C:\\Program Files',
  'winapfs',
)
const winExe = win32.join(winFolder, 'winapfs.exe')
const isMac = process.platform === 'darwin'

async function invoke(exe: string, args: string[], timeout = 15_000) {
  const env = { ...process.env }
  delete env.WINAPFS_PIPE
  const data = await exec(exe, args, {
    env,
    encoding: 'utf8',
    shell: false,
    windowsHide: true,
    timeout,
    maxBuffer: 16 * 1024 * 1024,
  })
  return data.stdout
}
async function property(args: string[]): Promise<any> {
  return plist.parse(await invoke(diskutil, args))
}
export async function macInfo(id: string): Promise<MacInfo> {
  if (!MAC_DEVICE.test(id)) throw new Error('无效设备标识')
  return property(['info', '-plist', id])
}
type Physical = { DeviceIdentifier: string; Partitions?: { DeviceIdentifier: string; Content?: string }[] }
type Container = {
  PhysicalStores: { DeviceIdentifier: string }[]
  Volumes: { DeviceIdentifier: string; Roles?: string[] }[]
}
type Part = { id: string; roles: string[] }
export function macChildren(device: Physical, containers: Container[]): Part[] {
  const parts: Part[] = []
  if (!MAC_DEVICE.test(device.DeviceIdentifier)) return parts
  if (!device.Partitions?.length) return [{ id: device.DeviceIdentifier, roles: [] }]
  for (const p of device.Partitions) {
    if (!MAC_DEVICE.test(p.DeviceIdentifier) || !p.DeviceIdentifier.startsWith(device.DeviceIdentifier + 's'))
      continue
    if (
      /^(EFI|Apple_Boot|Apple_APFS_Recovery|Apple_APFS_ISC|Microsoft Reserved|Apple_Free|Windows Recovery(?: Environment)?)$/i.test(
        p.Content || '',
      )
    )
      continue
    if (p.Content === 'Apple_APFS') {
      const group = containers.find(
        c => c.PhysicalStores?.length === 1 && c.PhysicalStores[0].DeviceIdentifier === p.DeviceIdentifier,
      )
      if (group) {
        for (const v of group.Volumes || []) {
          if (
            !MAC_DEVICE.test(v.DeviceIdentifier) ||
            v.Roles?.some(r => /^(Preboot|Recovery|VM|Update|Hardware|XART|Enterprise|iSCPreboot)$/i.test(r))
          )
            continue
          parts.push({ id: v.DeviceIdentifier, roles: v.Roles || [] })
        }
        continue
      }
    }
    parts.push({ id: p.DeviceIdentifier, roles: [] })
  }
  return parts
}
// MBR and unpartitioned NTFS volumes may have neither a volume UUID nor
// a partition GUID. IOMedia's numeric entry ID lasts for this attachment.
export function macMediaIds(rows: MacInfo[]) {
  const ids = new Map<string, string>(),
    seen = new Set<string>()
  for (const row of rows) {
    const key = row['BSD Name'],
      value = row.IORegistryEntryID
    if (typeof key !== 'string' || !MAC_DEVICE.test(key)) continue
    if (seen.has(key)) {
      ids.delete(key)
      continue
    }
    seen.add(key)
    if (typeof value === 'number' && Number.isSafeInteger(value) && value > 0) ids.set(key, String(value))
  }
  return ids
}
async function connections() {
  try {
    const rows = plist.parse(
      await invoke('/usr/sbin/ioreg', ['-r', '-c', 'IOMedia', '-d', '1', '-a']),
    ) as MacInfo[]
    return macMediaIds(rows)
  } catch {
    return new Map<string, string>()
  }
}
export async function describeMac(
  id: string,
  disk: MacInfo,
  roles: string[],
  known?: Map<string, string>,
  mountTable?: string,
) {
  const before = known ?? (await connections())
  const info = await macInfo(id)
  const listing = mountTable ?? (info.MountPoint ? await invoke('/sbin/mount', [], 3000).catch(() => '') : '')
  const v = macVolume(info, disk, roles, listing)
  const uid = before.get(id)
  if (uid) {
    v.connectionId = uid
    v.key += '-io' + uid
    if (!known && (await connections()).get(id) !== uid) throw new Error('设备在检查过程中已变化')
  }
  if (v.mount) {
    const fs = await statfs(v.mount).catch(() => null)
    if (fs) {
      v.free = fs.bavail * fs.bsize
      v.size = fs.blocks * fs.bsize || v.size
    } else {
      v.access = 'unknown'
      v.note = '暂时无法读取卷状态'
    }
  }
  return v
}
// diskutil can expose FSKit mounts as plain NTFS. A provider label is not a write authorization.
export function isVolisleMount(device: string, mount: string, listing: string) {
  return mountProvider(device, mount, listing) === 'Volisle'
}
const contents = dirname(dirname(process.execPath))
export function controlFor(executable: string): string | undefined {
  const tail = '/DiskBridgeTools.app/Contents/MacOS/DiskBridgeTools'
  if (
    !executable.startsWith('/') ||
    !executable.endsWith(tail) ||
    posix.normalize(executable) !== executable ||
    /[\p{Cc}\p{Cf}]/u.test(executable)
  )
    return
  const directory = executable.slice(0, -tail.length)
  if (!directory || directory.split('/').some(component => component.endsWith('.app'))) return
  return directory + '/DiskBridge.app/Contents/Helpers/DiskBridgeControl'
}
const control = isMac ? controlFor(process.execPath) : undefined
async function controller(args: string[]) {
  if (!control || !(await lstat(control)).isFile() || (await realpath(control)) !== control)
    throw new Error('没有本机盘桥扩展')
  const sign = '/usr/bin/codesign'
  const host = await exec(sign, ['-dv', dirname(contents)], { encoding: 'utf8', timeout: 3500 })
  const team = /^TeamIdentifier=([A-Z0-9]{10})$/m.exec(host.stderr)?.[1]
  if (!team) throw new Error('无法确认本机签名团队')
  await invoke(
    sign,
    [
      '--verify',
      '--strict',
      '-R=anchor apple generic and identifier "app.diskbridge.desktop.control" and certificate leaf[subject.OU] = "' +
        team +
        '"',
      control,
    ],
    4000,
  )
  return JSON.parse(await invoke(control, args, 7000)) as unknown
}

export async function diskBridgeStatus(): Promise<ModuleStatus | undefined> {
  if (!control) return
  return moduleStatus(await controller(['status']))
}

async function macDrives(alerts: string[], module?: ModuleStatus) {
  const devices: Physical[] =
    (await property(['list', '-plist', 'external', 'physical'])).AllDisksAndPartitions || []
  let containers: Container[] = []
  if (devices.some(d => d.Partitions?.some(p => p.Content === 'Apple_APFS'))) {
    try {
      containers = (await property(['apfs', 'list', '-plist'])).Containers || []
    } catch {
      alerts.push('无法读取 APFS 容器，请重新连接后刷新')
    }
  }
  const drives: Device[] = []
  if (!devices.length) return drives
  const ids = await connections()
  const mountTable = await invoke('/sbin/mount', [], 3000).catch(() => '')
  const usb = invoke('/usr/sbin/system_profiler', ['SPUSBHostDataType', '-json'], 5000)
    .then(data => JSON.parse(data).SPUSBHostDataType)
    .catch(() => [])
  for (const disk of devices) {
    try {
      if (!/^disk\d+$/.test(disk.DeviceIdentifier)) continue
      const whole = await macInfo(disk.DeviceIdentifier)
      if (whole.Internal !== false || whole.VirtualOrPhysical === 'Virtual') continue
      for (const part of macChildren(disk, containers)) {
        const v = await describeMac(part.id, whole, part.roles, ids, mountTable)
        v.linkSpeed = usbSpeed(whole, await usb)
        if (v.external) drives.push(v)
      }
    } catch {
      alerts.push('部分外置卷状态暂时不可用，请刷新')
    }
  }
  const ntfs = drives.filter(v => v.format === 'NTFS' && v.mount)
  if (ntfs.length) {
    const mounts = await invoke('/sbin/mount', [], 3000).catch(() => '')
    for (const v of ntfs) {
      const provider = mountProvider(v.device, v.mount, mounts)
      if (provider) v.provider = provider
      if (v.provider === '盘桥 NTFS') {
        const report =
          provider && module?.enabled && module.locationMatches && module.groupAvailable
            ? await controller(['volume', v.device, v.mount]).catch(() => null)
            : null
        Object.assign(v, withSession(v, report))
      }
    }
  }
  const after = await connections()
  return drives.filter(v => {
    if (after.get(v.device) === v.connectionId) return true
    alerts.push('设备列表在读取时发生变化，请刷新')
    return false
  })
}

// No user-supplied strings are interpolated in this script.
export const WIN_QUERY = String.raw`
$ErrorActionPreference='Stop'
$ProgressPreference='SilentlyContinue'
[Console]::OutputEncoding = New-Object System.Text.UTF8Encoding($false)
$all = @()
$disks = @(Get-Disk -ErrorAction Stop)
$local = @("$($env:SystemDrive)\")
foreach($physical in $disks) {
 if ($physical.BusType.ToString() -in @('NVMe','SATA','ATA','SAS','RAID','SCM') -and !$physical.IsReadOnly) {
   foreach($partition in @(Get-Partition -DiskNumber $physical.Number -ErrorAction SilentlyContinue)){
     if("$($partition.DriveLetter)" -match '^[A-Za-z]$' -and !$partition.IsReadOnly) { $local+=("$($partition.DriveLetter):\") }
   }
 }
}
$usbDisks = @($disks | Where-Object {
 (-not $_.IsSystem) -and (-not $_.IsBoot) -and
 ($_.BusType.ToString() -in @('USB','SD','MMC','1394')) })
$predict = @(Get-CimInstance -Namespace 'root/wmi' -ClassName MSStorageDriver_FailurePredictStatus -ErrorAction SilentlyContinue)
foreach($d in $usbDisks) {
 $rows=@()
 $h='unknown'
 $temp=$null
 $wmi=Get-CimInstance -ClassName Win32_DiskDrive -Filter ("Index = " + [int]$d.Number) -ErrorAction SilentlyContinue
 if ($wmi -and $wmi.PNPDeviceID) {
   $p=@($predict | Where-Object {$_.Active -and $_.InstanceName.StartsWith($wmi.PNPDeviceID + '_',[System.StringComparison]::OrdinalIgnoreCase)})
   if ($p.Count -eq 1) { if($p[0].PredictFailure){$h='warning'}else{$h='good'} }
 }
 $c=Get-StorageReliabilityCounter -Disk $d -ErrorAction SilentlyContinue
 if ($c -and $c.Temperature -gt 0) { $temp=[int]$c.Temperature }
 foreach($part in @(Get-Partition -DiskNumber $d.Number -ErrorAction SilentlyContinue)){
   if(!$part.DriveLetter -or "$($part.DriveLetter)" -notmatch '^[a-zA-Z]$'){continue}
   $v=Get-Volume -DriveLetter $part.DriveLetter -ErrorAction SilentlyContinue
   if(!$v){continue}
   $ro=$null
   if($d.IsReadOnly -or $part.IsReadOnly){$ro=$true}
   elseif($null -ne $d.IsReadOnly -and $null -ne $part.IsReadOnly){$ro=$false}
   $rows+=[ordered]@{name="$($v.FileSystemLabel)";letter=("$($part.DriveLetter):");uuid="$($v.UniqueId)";
      format="$($v.FileSystem)";size=[long]$v.Size;free=[long]$v.SizeRemaining;readOnly=$ro;health="$($v.HealthStatus)"}
 }
 $all+=[ordered]@{number=[int]$d.Number;name="$($d.FriendlyName)";external=$true;boot=$false;volumes=$rows;
    size=[long]$d.Size;health="$($d.HealthStatus)";smart=$h;temp=$temp;bus="$($d.BusType)"}
}
ConvertTo-Json -InputObject ([ordered]@{external=$all;local=$local}) -Depth 6 -Compress
`
async function windowsDrives(installed: boolean, alerts: string[]) {
  const ps = win32.join(sys, 'WindowsPowerShell', 'v1.0', 'powershell.exe')
  const text = await invoke(ps, ['-NoLogo', '-NonInteractive', '-NoProfile', '-Command', WIN_QUERY], 30_000)
  const raw: { external: WinDisk[]; local: string[] } = JSON.parse(text.replace(/^\uFEFF/, ''))
  let svc
  if (installed) {
    try {
      svc = parseWinService(await invoke(winExe, ['ctl', 'list']))
    } catch {
      alerts.push('winapfs 服务未响应，不能确认 APFS 状态')
    }
  }
  const drives = windowsVolumes(raw.external, svc)
  for (const v of drives) {
    if (v.provider === 'winapfs' && v.mount) {
      try {
        const fs = await statfs(v.mount)
        v.free = fs.bavail * fs.bsize
        v.size = fs.blocks * fs.bsize || v.size
      } catch {
        v.access = 'unknown'
        v.note = '服务已报告挂载，但盘符暂时不可用'
      }
    }
  }
  return { drives, localRoots: raw.local.filter(s => /^[A-Z]:\\$/i.test(s)) }
}

export function externalLink(which: 'win') {
  return profile(which).page
}
export async function driverPath() {
  if (process.platform !== 'win32') return null
  const name = win32.join(winFolder, 'winapfs-tray.exe')
  const s = await lstat(name).catch(() => null)
  if (!s?.isFile()) return null
  await verifyWinTools(winFolder)
  return name
}
export async function discover(): Promise<InventoryState> {
  const platform = isMac ? 'darwin' : 'win32'
  if (!isMac && process.platform !== 'win32') throw new Error('当前仅支持 macOS 和 Windows')
  const alerts: string[] = []
  let driverWarning = ''
  const driverInstalled = !!(await driverPath().catch(e => {
    driverWarning = e.message
    return null
  }))
  let module: ModuleStatus | undefined
  if (control && (await lstat(control).catch(() => null))?.isFile()) {
    module = await diskBridgeStatus().catch(() => undefined)
    if (!module) alerts.push('无法查询内置扩展，暂时不能为 NTFS 授权。请核实 macOS 版本和签名。')
  }
  let drives: Device[] = []
  let localRoots = isMac ? [] : [win32.parse(winRoot).root]
  try {
    if (isMac) drives = await macDrives(alerts, module)
    else {
      const result = await windowsDrives(driverInstalled, alerts)
      drives = result.drives
      localRoots = result.localRoots
    }
  } catch {
    alerts.push('无法获取外置设备状态，请检查系统权限后刷新')
  }
  if (module && drives.some(v => v.provider === 'Volisle')) module.otherNTFS = true
  if (module?.enabled && module.otherNTFS)
    alerts.push('检测到多个 NTFS 扩展启用。请先安全推出硬盘，仅保留一种驱动接管。')
  return {
    platform,
    drives,
    localRoots,
    driverInstalled,
    driverWarning,
    module,
    alerts,
    checkedAt: new Date().toISOString(),
  }
}

export async function executeDevice(old: Device, action: DeviceAction) {
  const latest = await discover()
  const d = rematch(old, latest.drives)
  const cmd = deviceCommand(d, action, latest.platform)
  if (cmd.tool === 'diskbridge') {
    const allow = action === 'write'
    if (
      allow &&
      (!latest.module?.enabled ||
        !latest.module.locationMatches ||
        !latest.module.groupAvailable ||
        latest.module.otherNTFS)
    )
      throw new Error('未确认盘桥独立接管，未授权写入')
    const response = await controller(cmd.args).catch(() => null)
    const changed = withSession(d, response)
    if (!changed.session || changed.session.token !== d.session?.token || changed.session.nextWrite !== allow)
      throw new Error('无法核实偏好是否已保存。请刷新查看此卷的下次接入权限。')
    return {
      note: allow
        ? '已保存此卷的写入授权。请安全推出并重新连接，预检通过后再在 Finder 使用。'
        : '已撤销此卷的写入授权。当前挂载方式不变，安全推出并重新连接后生效。',
    }
  }
  if (cmd.tool === 'winapfs') await verifyWinTools(winFolder)
  const bins = {
    diskutil,
    chkdsk: win32.join(sys, 'chkdsk.exe'),
    winapfs: winExe,
    hotplug: win32.join(sys, 'rundll32.exe'),
  }
  if (action === 'write' || action === 'readonly') {
    const access = await switchWinMode(
      d,
      action,
      async args => {
        await invoke(winExe, args, 60000)
      },
      async () => (await discover()).drives,
    )
    return {
      note:
        '已确认该卷为' + (access === 'rw' ? '可读写。实验完成后，请切回只读并关闭全局实验授权。' : '只读'),
    }
  }
  let raw = ''
  try {
    raw = await invoke(bins[cmd.tool], cmd.args, action === 'verify' ? 6 * 3600_000 : 60_000)
  } catch (e) {
    const code = (e as { code?: unknown }).code
    if (cmd.tool === 'chkdsk')
      throw new Error('Windows 未能完成只读检查，可能需要管理员权限或卷有错误。退出码 ' + String(code))
    throw new Error('系统没有确认操作成功。请检查驱动、卷状态和文件占用。未强制卸载或修复。')
  }
  if (action === 'verify') {
    if (/(?:\berror:|\bwarning:|corrupt|not valid|could not be verified|错误|警告)/i.test(raw)) {
      throw new Error('检查返回警告，请保留原件并使用原生系统复核')
    }
    return { note: '文件系统结构检查已完成。请另核对文件内容。', detail: raw.trim().slice(-2500) }
  }
  if (cmd.tool === 'hotplug') return { note: '请在 Windows 安全删除硬件窗口中确认设备，等待系统提示。' }
  return { note: action === 'eject' ? '系统已确认安全推出' : '挂载请求已完成，请核对卷状态' }
}

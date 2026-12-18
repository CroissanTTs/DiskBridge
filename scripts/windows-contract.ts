// PowerShell executes the same fixed read-only inventory script used by the
// app, with synthetic in-memory output for Windows-only storage cmdlets.
import { execFileSync } from 'node:child_process'
import assert from 'node:assert/strict'
import { mkdtemp, rm } from 'node:fs/promises'
import { join } from 'node:path'
import { tmpdir } from 'node:os'
import { WIN_QUERY } from '../src/core/native.ts'
import { parseWinService, windowsVolumes, authorizeDestination } from '../src/core/volumes.ts'
const exe = process.argv[2] || 'pwsh'
const fake = String.raw`
$env:SystemDrive = 'C:'
function Get-Disk {
 [pscustomobject]@{Number=1;IsSystem=$true;IsBoot=$true;BusType='NVMe';IsReadOnly=$false}
 [pscustomobject]@{Number=2;IsSystem=$false;IsBoot=$false;BusType='SATA';IsReadOnly=$false}
 [pscustomobject]@{Number=3;IsSystem=$false;IsBoot=$false;BusType='USB';IsReadOnly=$false;FriendlyName='照片';HealthStatus='Healthy';Size=34567890123}
 [pscustomobject]@{Number=4;IsSystem=$false;IsBoot=$false;BusType='USB';IsReadOnly=$true;FriendlyName='外接资料';HealthStatus='Warning';Size=654321987}
 [pscustomobject]@{Number=5;IsSystem=$false;IsBoot=$false;BusType='USB';IsReadOnly=$false;FriendlyName='APFS disk';HealthStatus='Healthy';Size=2345623488}
 [pscustomobject]@{Number=6;IsSystem=$true;IsBoot=$false;BusType='USB';IsReadOnly=$false}
}
function Get-Partition([int]$DiskNumber) {
 if ($DiskNumber -le 4) {
  $letter = @('-','C','D','F','G')[$DiskNumber]
  [pscustomobject]@{DriveLetter=$letter;IsReadOnly=$false}
 }
}
function Get-CimInstance([string]$ClassName, [string]$Namespace, [string]$Filter) {
 if ($ClassName -eq 'MSStorageDriver_FailurePredictStatus'){
  [pscustomobject]@{InstanceName='USB_3_0';PredictFailure=$false;Active=$true}
 }
 if ($ClassName -eq 'Win32_DiskDrive' -and $Filter -eq 'Index = 3'){
  [pscustomobject]@{PNPDeviceID='USB_3'}
 }
}
function Get-StorageReliabilityCounter($Disk){
 if ($Disk.Number -eq 3){[pscustomobject]@{Temperature=31}}
}
function Get-Volume([string]$DriveLetter){
 [pscustomobject]@{FileSystemLabel=('影像 '+$DriveLetter);UniqueId=('uuid-'+$DriveLetter);FileSystem='NTFS';Size=654321987;SizeRemaining=234567;HealthStatus='Healthy'}
}
`
const tmp = await mkdtemp(join(tmpdir(), 'diskbridge-pwsh-'))
const query = (text: string) => {
  const output = execFileSync(
    exe,
    ['-NoLogo', '-NonInteractive', '-NoProfile', '-Command', text + '\n' + WIN_QUERY],
    {
      timeout: 60000,
      cwd: tmp,
      encoding: 'utf8',
      env: {
        ...process.env,
        HOME: tmp,
        POWERSHELL_TELEMETRY_OPTOUT: '1',
        POWERSHELL_UPDATECHECK: 'Off',
        XDG_CACHE_HOME: tmp,
        XDG_CONFIG_HOME: tmp,
      },
    },
  )
  return JSON.parse(output.replace(/^\uFEFF/, ''))
}
try {
  const { external, local } = query(fake)
  const ctl = parseWinService(
    '测试 APFS   K:  mounted   ro  6e6234ff-d096-48e3-9651-255ba602cf74  \\\\.\\PhysicalDrive5\r\ndisk writes allowed (AllowDiskWrites=1)\r\n',
  )
  const drives = windowsVolumes(external, ctl)
  assert.deepEqual(
    drives.map(v => [v.device, v.format, v.health, v.access, v.temperature]),
    [
      ['F:', 'NTFS', 'good', 'rw', 31],
      ['G:', 'NTFS', 'warning', 'ro', null],
      ['K:', 'APFS', 'unknown', 'ro', null],
    ],
  )
  assert.equal(drives[0].label, '影像 F')
  assert.ok(drives[2].allowWrite)
  assert.ok(local.includes('D:\\') && local.includes('C:\\'))
  for (const root of ['C', 'D', 'F'])
    assert.doesNotThrow(() => authorizeDestination(root + ':\\data', drives, 'win32', local))
  for (const root of ['G', 'K', 'U'])
    assert.throws(() => authorizeDestination(root + ':\\data', drives, 'win32', local))
  const empty = query("$env:SystemDrive='C:'\nfunction Get-Disk {}\nfunction Get-CimInstance {}")
  assert.deepEqual(empty.external, [])
  const one = query(
    fake +
      '\nfunction Get-Disk {[pscustomobject]@{Number=3;IsSystem=$false;IsBoot=$false;BusType="USB";IsReadOnly=$false}}',
  )
  assert.equal(one.external.length, 1)
  assert.equal(one.external[0].volumes[0].name, '影像 F')
  console.log(
    'PASS  PowerShell 固定查询 · 空列表、单个及多个设备、Unicode、NTFS 读写、只读、APFS 服务关联与温度状态',
  )
} finally {
  await rm(tmp, { recursive: true, force: true })
}

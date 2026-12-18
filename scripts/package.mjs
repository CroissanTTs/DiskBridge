// Build on an Apple Silicon Mac with Xcode command line tools installed.
import './build.mjs'
import { Resvg } from '@resvg/resvg-js'
import { execFileSync } from 'node:child_process'
import { mkdir, mkdtemp, copyFile, unlink, rm, readFile, writeFile, rename, stat } from 'node:fs/promises'
import { existsSync } from 'node:fs'
import { resolve, join } from 'node:path'
import { createHash } from 'node:crypto'
import assert from 'node:assert/strict'
import { NtExecutable, NtExecutableResource, Resource, Data } from 'resedit'
import { flipFuses, FuseVersion, FuseV1Options as F } from '@electron/fuses'
import { createPackage, getRawHeader } from '@electron/asar'
import plist from 'plist'
import { targets, cache, zipName, ensure, sha } from './runtime.mjs'

assert.equal(process.platform, 'darwin', '请在 macOS 构建')
const run = (cmd, args, where = process.cwd()) => execFileSync(cmd, args, { cwd: where, stdio: 'inherit' })
const version = JSON.parse(await readFile('package.json', 'utf8')).version
const out = resolve('dist')
const stage = await mkdtemp(join(cache, 'bundle-'))
const publish = join(stage, 'dist')
await mkdir(publish)
const svg = await readFile('assets/icon.svg', 'utf8')
const png = size => new Resvg(svg, { fitTo: { mode: 'width', value: size } }).render().asPng()
async function icons() {
  const dir = join(stage, 'DiskBridge.iconset')
  await mkdir(dir)
  for (const n of [16, 32, 128, 256, 512])
    for (const scale of [1, 2]) {
      await writeFile(join(dir, 'icon_' + n + 'x' + n + (scale === 1 ? '' : '@2x') + '.png'), png(n * scale))
    }
  run('iconutil', ['-c', 'icns', dir, '-o', join(stage, 'DiskBridge.icns')])
}
async function notices() {
  const parts = [
    'DiskBridge ' +
      version +
      '\n\nBundled components. See the adjacent Electron, Chromium and restic license files.',
  ]
  const modules = JSON.parse(await readFile('build/modules.json', 'utf8'))
  for (const pkg of modules) {
    const root = join('node_modules', pkg)
    const { version, license } = JSON.parse(await readFile(join(root, 'package.json'), 'utf8'))
    parts.push(
      pkg + ' ' + version + ' (' + license + ')\n\n' + (await readFile(join(root, 'LICENSE'), 'utf8')),
    )
  }
  await writeFile(join(stage, 'THIRD_PARTY.txt'), parts.join('\n\n' + '-'.repeat(60) + '\n\n'))
}
const config = {
  version: FuseVersion.V1,
  [F.RunAsNode]: false,
  [F.EnableNodeOptionsEnvironmentVariable]: false,
  [F.EnableNodeCliInspectArguments]: false,
  [F.EnableEmbeddedAsarIntegrityValidation]: true,
  [F.OnlyLoadAppFromAsar]: true,
}
async function windows(folder, hash) {
  const initial = join(folder, 'electron.exe')
  const exe = NtExecutable.from(await readFile(initial), { ignoreCert: true })
  const r = NtExecutableResource.from(exe)
  const group = Resource.IconGroupEntry.fromEntries(r.entries)[0]
  const imgs = [16, 20, 24, 32, 40, 48, 64, 128, 256].map(n => Data.RawIconItem.from(png(n), n, n, 32))
  Resource.IconGroupEntry.replaceIconsForResource(r.entries, group.id, group.lang, imgs)
  const versionInfo = Resource.VersionInfo.fromEntries(r.entries)[0]
  versionInfo.setFileVersion(version)
  versionInfo.setProductVersion(version)
  for (const lang of versionInfo.getAllLanguagesForStringValues()) {
    versionInfo.setStringValues(lang, {
      FileDescription: '盘桥 · DiskBridge',
      FileVersion: version,
      InternalName: 'DiskBridge.exe',
      OriginalFilename: 'DiskBridge.exe',
      CompanyName: 'DiskBridge',
      ProductName: 'DiskBridge',
      ProductVersion: version,
      LegalCopyright: 'DiskBridge · see third-party notices',
    })
    versionInfo.removeStringValue(lang, 'SquirrelAwareVersion')
  }
  versionInfo.outputToResourceEntries(r.entries)
  const integ = new TextEncoder().encode(
    JSON.stringify([{ file: 'resources\\app.asar', alg: 'sha256', value: hash }]),
  )
  r.entries.push({ type: 'INTEGRITY', id: 'ELECTRONASAR', lang: 1033, codepage: 0, bin: integ.buffer })
  r.outputResource(exe)
  const dest = join(folder, 'DiskBridge.exe')
  await writeFile(dest, Buffer.from(exe.generate()))
  await unlink(initial)
  await flipFuses(dest, config)
}
async function apple(app, desktop, res, hash) {
  const contents = join(desktop, 'Contents')
  const plistPath = join(contents, 'Info.plist')
  const info = plist.parse(await readFile(plistPath, 'utf8'))
  for (const key of Object.keys(info))
    if (key.endsWith('UsageDescription') || key === 'NSAppTransportSecurity') delete info[key]
  Object.assign(info, {
    CFBundleIdentifier: 'app.diskbridge.desktop.tools',
    CFBundleName: 'DiskBridgeTools',
    CFBundleDisplayName: '盘桥文件保护',
    CFBundleExecutable: 'DiskBridgeTools',
    CFBundleShortVersionString: version,
    CFBundleVersion: '36',
    CFBundleIconFile: 'DiskBridge.icns',
    LSApplicationCategoryType: 'public.app-category.utilities',
    NSRemovableVolumesUsageDescription: '查看您选择的移动硬盘文件，并执行复制、核对、版本备份或恢复。',
    NSDocumentsFolderUsageDescription: '访问您选择的目录或文件清单。',
    NSDesktopFolderUsageDescription: '访问您选择的桌面文件或保存新副本。',
    NSDownloadsFolderUsageDescription: '访问您选择的下载文件或文件清单。',
    ElectronAsarIntegrity: { 'Resources/app.asar': { algorithm: 'SHA256', hash } },
  })
  await writeFile(plistPath, plist.build(info))
  await rename(join(contents, 'MacOS/Electron'), join(contents, 'MacOS/DiskBridgeTools'))
  await copyFile(join(stage, 'DiskBridge.icns'), join(res, 'DiskBridge.icns'))
  await unlink(join(res, 'electron.icns'))
  for (const f of ['LICENSE', 'LICENSES.chromium.html'])
    await copyFile(join(stage, 'darwin', f), join(res, f))
  await flipFuses(desktop, config)
  // The login session only needs a native status item. The existing tools are
  // separately sealed and started explicitly by the user.
  const host = join(app, 'Contents')
  await mkdir(join(host, 'Resources'), { recursive: true })
  await copyFile('LICENSE', join(host, 'Resources/LICENSE.txt'))
  for (const f of ['DiskBridge.icns', '开始使用.txt'])
    await copyFile(join(res, f), join(host, 'Resources', f))
  await writeFile(
    join(host, 'Info.plist'),
    plist.build({
      CFBundleIdentifier: 'app.diskbridge.desktop',
      CFBundlePackageType: 'APPL',
      CFBundleName: 'DiskBridge',
      CFBundleDisplayName: '盘桥',
      CFBundleExecutable: 'DiskBridge',
      CFBundleIconFile: 'DiskBridge.icns',
      CFBundleVersion: info.CFBundleVersion,
      CFBundleShortVersionString: version,
      CFBundleDevelopmentRegion: 'zh_CN',
      NSPrincipalClass: 'NSApplication',
      LSMinimumSystemVersion: '26.4',
      LSUIElement: true,
      LSMultipleInstancesProhibited: true,
      NSHighResolutionCapable: true,
      LSApplicationCategoryType: info.LSApplicationCategoryType,
      NSRemovableVolumesUsageDescription: '核对外接卷的身份、写入授权和当前挂载状态。',
    }),
  )
  run('python3', ['-B', 'tools/macos.py', 'embed', app])
  run('/usr/bin/codesign', ['--verify', '--deep', '--strict', app])
}
async function bundle(t) {
  await ensure(t)
  const mac = t.platform.startsWith('darwin'),
    label = 'DiskBridge-' + version + '-' + t.name
  const file = join(cache, zipName(t))
  const folder = mac ? join(publish, 'DiskBridge.app') : join(stage, label)
  const desktop = mac ? join(publish, 'DiskBridgeTools.app') : folder
  if (mac) {
    await mkdir(join(folder, 'Contents/Helpers'), { recursive: true })
    run('ditto', ['-x', '-k', file, join(stage, 'darwin')])
    await rename(join(stage, 'darwin/Electron.app'), desktop)
  } else {
    await mkdir(folder)
    run('unzip', ['-q', file, '-d', folder])
  }
  const res = join(desktop, mac ? 'Contents/Resources' : 'resources')
  const asar = join(res, 'app.asar')
  await createPackage(resolve('build/app'), asar)
  const hash = createHash('sha256').update(getRawHeader(asar).headerString).digest('hex')
  await copyFile(join(cache, t.file), join(res, t.file))
  await copyFile('LICENSE', join(res, 'DiskBridge-LICENSE.txt'))
  await copyFile('assets/restic-LICENSE.txt', join(res, 'restic-LICENSE.txt'))
  await copyFile(join(stage, 'THIRD_PARTY.txt'), join(res, 'THIRD_PARTY.txt'))
  await stat('docs/开始使用.txt')
  await copyFile('docs/开始使用.txt', join(mac ? res : folder, '开始使用.txt'))
  await unlink(join(res, 'default_app.asar'))
  if (mac) await apple(folder, desktop, res, hash)
  else await windows(folder, hash)
  assert.equal(await sha(join(res, t.file)), t.restic)
  const zip = join(publish, label + '.zip')
  if (mac) run('ditto', ['-c', '-k', '--keepParent', folder, zip])
  else run('python3', ['-B', '-m', 'zipfile', '-c', zip, label], stage)
  const checksum = [(await sha(zip)) + '  ' + label + '.zip']
  console.log(label, Math.round((await stat(zip)).size / 1024) + ' KiB')
  if (mac) {
    const name = label + '-tools.zip',
      toolZip = join(publish, name)
    run('ditto', ['-c', '-k', '--keepParent', desktop, toolZip])
    checksum.push((await sha(toolZip)) + '  ' + name)
    console.log(name, Math.round((await stat(toolZip)).size / 1048576) + ' MiB')
  }
  return checksum.join('\n')
}
try {
  await icons()
  await notices()
  const hashes = []
  for (const t of targets) hashes.push(await bundle(t))
  await writeFile(join(publish, 'SHA256SUMS.txt'), hashes.join('\n') + '\n')
  // Replace only an earlier distribution produced by this script.
  if (existsSync(out)) {
    const previous = join(out, 'SHA256SUMS.txt')
    if (!existsSync(previous) || !(await readFile(previous, 'utf8')).includes('  DiskBridge-'))
      throw new Error('输出位置已存在，请检查 dist 目录')
    const files = (await import('node:fs/promises')).readdir
    const known = await files(out)
    if (
      known.some(
        name =>
          !['DiskBridge.app', 'DiskBridgeTools.app', 'SHA256SUMS.txt', '.DS_Store'].includes(name) &&
          !/^DiskBridge-[0-9.]+-(mac-arm64(?:-tools)?|win-x64)\.zip$/.test(name),
      )
    )
      throw new Error('dist 有其他文件，保留原目录')
    await rename(out, join(stage, 'previous'))
  }
  try {
    await rename(publish, out)
    run(process.execPath, ['scripts/inspect.mjs'])
  } catch (e) {
    if (existsSync(out)) await rename(out, join(stage, 'failed'))
    if (existsSync(join(stage, 'previous'))) await rename(join(stage, 'previous'), out)
    throw e
  }
} finally {
  if (!existsSync(join(stage, 'previous')) || existsSync(out))
    await rm(stage, { force: true, recursive: true })
}

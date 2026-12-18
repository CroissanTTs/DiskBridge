import assert from 'node:assert/strict'
import { distribution, safeEntries, requireUnsignedPE } from './distribution.ts'
import { join, resolve } from 'node:path'
import { lstat, mkdtemp, readdir, readlink, rm, readFile, stat } from 'node:fs/promises'
import { readFileSync, existsSync } from 'node:fs'
import { execFileSync } from 'node:child_process'
import { createHash } from 'node:crypto'
import { targets, sha, zipName } from './runtime.mjs'
import { listPackage, getRawHeader, extractFile } from '@electron/asar'
import { getCurrentFuseWire, FuseState, FuseV1Options as F } from '@electron/fuses'
import { NtExecutable, NtExecutableResource, Resource } from 'resedit'
import plist from 'plist'
const mode = distribution(process.argv.slice(2))
const output = mode.output
const version = JSON.parse(readFileSync('package.json', 'utf8')).version
function verifyApp(arch) {
  const paths = listPackage(arch).sort()
  assert.deepEqual(paths, ['/index.html', '/main.cjs', '/package.json', '/preload.cjs', '/ui.css', '/ui.js'])
  for (const file of paths)
    assert.deepEqual(extractFile(arch, file.slice(1)), readFileSync(join('build/app', file)))
}
// A framework contains several paths to the same object. Compare the link
// text itself once, without following aliases or escaping the two bundles.
async function compareRuntime(left, right) {
  const [a, b] = await Promise.all([lstat(left), lstat(right)])
  assert.equal(a.mode & 0o170111, b.mode & 0o170111, '运行时类型或执行权限不同')
  if (a.isSymbolicLink()) {
    assert.equal(await readlink(left), await readlink(right))
  } else if (a.isDirectory()) {
    const children = (await readdir(left)).sort()
    assert.deepEqual(children, (await readdir(right)).sort())
    for (const name of children) await compareRuntime(join(left, name), join(right, name))
  } else {
    assert.ok(a.isFile())
    assert.equal(await sha(left), await sha(right), 'Electron 运行时已修改')
  }
}
const work = await mkdtemp(resolve('.runtime', 'inspect-'))
const sums = await readFile(join(output, 'SHA256SUMS.txt'), 'utf8').catch(() => '')
try {
  if (!mode.development) {
    const expected = [mode.mac, 'win-x64'].map(x => 'DiskBridge-' + version + '-' + x + '.zip')
    assert.deepEqual(
      sums
        .trim()
        .split('\n')
        .map(s => s.split('  ')[1]),
      expected,
    )
  }
  for (const t of targets) {
    const mac = t.platform.startsWith('darwin'),
      label = 'DiskBridge-' + version + '-' + (mac ? mode.mac : t.name)
    const zip = join(output, label + '.zip')
    assert.ok(existsSync(zip), '缺失压缩包 ' + zip)
    assert.ok(sums.includes((await sha(zip)) + '  ' + label + '.zip'))
    execFileSync('unzip', ['-tqq', zip], { maxBuffer: 1024 * 1024 })
    if (!mode.development) {
      const names = execFileSync('python3', [
        '-B',
        '-c',
        'import json,sys,zipfile;print(json.dumps(zipfile.ZipFile(sys.argv[1]).namelist()))',
        zip,
      ])
      safeEntries(JSON.parse(names), label)
    }
    if (mac && !mode.development) {
      execFileSync('ditto', ['-x', '-k', zip, work])
      const dir = join(work, label)
      const launcher = join(dir, '启动盘桥.command')
      assert.deepEqual(await readFile(launcher), await readFile('scripts/files.command'))
      assert.ok((await stat(launcher)).mode & 0o111)
      assert.deepEqual(await readFile(join(dir, '开始使用.txt')), await readFile('docs/文件工具.txt'))
      const rt = join(dir, '.runtime')
      assert.ok((await stat(join(rt, 'restic'))).mode & 0o111)
      execFileSync('/usr/bin/shasum', ['-a', '256', '-c', 'SHA256SUMS.txt'], { cwd: dir })
      const upstream = join(work, 'upstream')
      const original = resolve('.runtime', zipName(t))
      assert.equal(await sha(original), t.electron)
      execFileSync('ditto', ['-x', '-k', original, upstream])
      await compareRuntime(join(upstream, 'Electron.app'), join(rt, 'Electron.app'))
      for (const name of ['LICENSE', 'LICENSES.chromium.html', 'version']) {
        assert.equal(await sha(join(upstream, name)), await sha(join(rt, name)))
      }
      for (const name of ['THIRD_PARTY.txt', 'restic-LICENSE.txt', 'LICENSE.txt']) {
        assert.ok((await stat(join(dir, name))).size > 700)
      }
      assert.equal(await sha(join(rt, 'restic')), t.restic)
      const arch = join(rt, 'app.asar')
      verifyApp(arch)
      console.log('PASS', label, '上游运行时、内容清单、文件工具与启动入口')
      continue
    }
    if (mac) {
      assert.ok((await stat(zip)).size < 2097152, '菜单栏版压缩包必须小于 2 MiB')
      const contents = execFileSync('/usr/bin/unzip', ['-Z1', zip], { encoding: 'utf8' })
      assert.doesNotMatch(contents, /DiskBridgeTools|app\.asar|Electron|Chromium|\/restic|\.dylib/i)
      execFileSync('ditto', ['-x', '-k', zip, work])
      assert.ok(!existsSync(join(work, 'DiskBridgeTools.app')))
      const toolsName = label + '-tools.zip'
      const toolZip = join(output, toolsName)
      assert.ok(sums.includes((await sha(toolZip)) + '  ' + toolsName))
      execFileSync('unzip', ['-tqq', toolZip])
      const toolsEntries = execFileSync('/usr/bin/unzip', ['-Z1', toolZip], { encoding: 'utf8' })
      assert.doesNotMatch(toolsEntries, /^DiskBridge\.app\//m)
      execFileSync('ditto', ['-x', '-k', toolZip, work])
    } else {
      // Also exercise a ZIP reader that relies on the UTF-8 language flag.
      execFileSync('python3', [
        '-B',
        '-c',
        String.raw`
from pathlib import Path
from sys import argv
from zipfile import ZipFile
with ZipFile(argv[1]) as z:
    filename=argv[2]+'/开始使用.txt'
    if filename not in z.namelist() or z.read(filename) != Path(argv[3]).read_bytes():
        raise ValueError('Windows ZIP 文件名或中文说明不匹配')
`,
        zip,
        label,
        mode.development ? 'docs/开始使用.txt' : 'docs/文件工具.txt',
      ])
      execFileSync('unzip', ['-qo', zip, '-d', work])
    }
    const folder = join(work, mac ? 'DiskBridge.app' : label)
    const desktop = mac ? join(work, 'DiskBridgeTools.app') : folder
    const resources = join(desktop, mac ? 'Contents/Resources' : 'resources')
    const exe = join(folder, mac ? 'Contents/MacOS/DiskBridge' : 'DiskBridge.exe')
    assert.equal(await sha(join(resources, t.file)), t.restic)
    assert.ok(!existsSync(join(resources, 'default_app.asar')))
    for (const license of ['THIRD_PARTY.txt', 'restic-LICENSE.txt'])
      assert.ok((await readFile(join(resources, license), 'utf8')).length > 700)
    const arch = join(resources, 'app.asar')
    verifyApp(arch)
    const header = createHash('sha256').update(getRawHeader(arch).headerString).digest('hex')
    const wire = await getCurrentFuseWire(mac ? desktop : exe)
    for (const flag of [F.RunAsNode, F.EnableNodeOptionsEnvironmentVariable, F.EnableNodeCliInspectArguments])
      assert.equal(wire[flag], FuseState.DISABLE)
    for (const flag of [F.EnableEmbeddedAsarIntegrityValidation, F.OnlyLoadAppFromAsar])
      assert.equal(wire[flag], FuseState.ENABLE)
    if (mac) {
      const data = plist.parse(await readFile(join(folder, 'Contents/Info.plist'), 'utf8'))
      assert.equal(data.CFBundleShortVersionString, version)
      assert.equal(data.CFBundleExecutable, 'DiskBridge')
      assert.equal(data.LSUIElement, true)
      assert.equal(data.ElectronAsarIntegrity, undefined)
      assert.ok(!existsSync(join(folder, 'Contents/Frameworks/Electron Framework.framework')))
      const links = execFileSync('/usr/bin/otool', ['-L', exe], { encoding: 'utf8' })
      assert.match(links, /AppKit\.framework/)
      assert.doesNotMatch(links, /Electron|Chromium|Node\.framework/)
      const tools = plist.parse(await readFile(join(desktop, 'Contents/Info.plist'), 'utf8'))
      assert.equal(tools.CFBundleIdentifier, 'app.diskbridge.desktop.tools')
      assert.equal(tools.CFBundleExecutable, 'DiskBridgeTools')
      assert.equal(tools.CFBundleVersion, data.CFBundleVersion)
      assert.equal(tools.CFBundleShortVersionString, data.CFBundleShortVersionString)
      assert.ok(!existsSync(join(folder, 'Contents/Helpers/DiskBridgeTools.app')))
      execFileSync('/usr/bin/codesign', ['--verify', '--strict', '--deep', desktop])
      execFileSync('/usr/bin/codesign', [
        '--verify',
        '--strict',
        '--deep',
        join(output, 'DiskBridgeTools.app'),
      ])
      assert.equal(tools.ElectronAsarIntegrity['Resources/app.asar'].hash, header)
      assert.ok(existsSync(join(desktop, 'Contents/MacOS/DiskBridgeTools')))
      assert.ok(existsSync(join(folder, 'Contents/Resources', data.CFBundleIconFile)))
      assert.equal(data.CFBundleIdentifier, 'app.diskbridge.desktop')
      assert.ok(existsSync(join(resources, data.CFBundleIconFile)))
      execFileSync('/usr/bin/codesign', ['--verify', '--strict', '--deep', folder])
      execFileSync('/usr/bin/codesign', ['--verify', '--strict', '--deep', join(output, 'DiskBridge.app')])
      const driverFiles = [
        'Extensions/DiskBridgeNTFS.appex/Contents/Info.plist',
        'Extensions/DiskBridgeNTFS.appex/Contents/MacOS/DiskBridgeNTFS',
        'Extensions/DiskBridgeNTFS.appex/Contents/embedded.provisionprofile',
        'Helpers/DiskBridgeControl',
      ]
      const activeContents = join(output, 'DiskBridge.app/Contents')
      const embedded = true
      for (const name of driverFiles) {
        const copy = join(folder, 'Contents', name)
        assert.equal(existsSync(copy), embedded, '驱动交付清单不完整 ' + name)
        if (embedded) assert.equal(await sha(copy), await sha(join(activeContents, name)))
      }
      if (embedded) {
        const info = plist.parse(await readFile(join(folder, 'Contents', driverFiles[0]), 'utf8'))
        assert.equal(info.CFBundleShortVersionString, version)
        assert.equal(info.CFBundleIdentifier, 'app.diskbridge.desktop.filesystem')
        assert.equal(info.EXAppExtensionAttributes.FSShortName, 'diskbridgentfs')
        const libraries = execFileSync('/usr/bin/otool', ['-L', join(folder, 'Contents', driverFiles[1])], {
          encoding: 'utf8',
        })
        assert.match(libraries, /FSKit\.framework/)
        assert.doesNotMatch(libraries, /ntfs-3g|volisle|libfuse/i)
      }
      assert.equal(
        await sha(join(output, 'DiskBridgeTools.app/Contents/Resources/app.asar')),
        await sha(arch),
      )
    } else {
      const bytes = await readFile(exe)
      if (!mode.development) requireUnsignedPE(bytes)
      const bin = NtExecutable.from(bytes)
      assert.ok(!bin.is32bit())
      const resources = NtExecutableResource.from(bin)
      const integ = resources.entries.find(
        e => String(e.id).toUpperCase() === 'ELECTRONASAR' && String(e.type).toUpperCase() === 'INTEGRITY',
      )
      assert.ok(integ)
      assert.deepEqual(JSON.parse(Buffer.from(integ.bin).toString()), [
        { file: 'resources\\app.asar', alg: 'sha256', value: header },
      ])
      const v = Resource.VersionInfo.fromEntries(resources.entries)[0]
      const info = v.getStringValues(v.getAllLanguagesForStringValues()[0])
      assert.equal(info.ProductName, 'DiskBridge')
      assert.equal(info.OriginalFilename, 'DiskBridge.exe')
      assert.ok(
        Resource.IconGroupEntry.fromEntries(resources.entries)[0].getIconItemsFromEntries(resources.entries)
          .length >= 6,
      )
      assert.ok(existsSync(join(folder, 'locales/zh-CN.pak')))
      assert.ok(existsSync(join(folder, 'icudtl.dat')))
    }
    console.log(
      'PASS',
      label,
      execFileSync('file', ['-b', exe], { encoding: 'utf8' }).trim(),
      '完整性、清单、二进制与运行配置',
    )
  }
} finally {
  await rm(work, { force: true, recursive: true })
}

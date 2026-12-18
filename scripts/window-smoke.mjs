// Capture macOS's actual context menu from an isolated main-process test harness.
// The shipped app has no testing IPC for invoking menu actions.
import assert from 'node:assert/strict'
import { mkdtemp, realpath, rm, writeFile } from 'node:fs/promises'
import { tmpdir } from 'node:os'
import { join, resolve } from 'node:path'
import { setTimeout as delay } from 'node:timers/promises'
import { _electron } from 'playwright'

assert.equal(process.platform, 'darwin')
const dir = await mkdtemp(join(await realpath(tmpdir()), 'DiskBridge-Menu-'))
const env = { ...process.env, DB_TEST_HOME: dir }
delete env.ELECTRON_RUN_AS_NODE
delete env.NODE_OPTIONS
const executablePath = resolve('.runtime/electron/Electron.app/Contents/MacOS/Electron')
let instance
try {
  const file = join(dir, 'test.cjs')
  await writeFile(
    file,
    [
      "const { Tray } = require('electron')",
      'const original = Tray.prototype.setContextMenu',
      'Tray.prototype.setContextMenu = function(menu) {',
      '  globalThis.trayHandle = this',
      '  globalThis.menuHandle = menu',
      '  return original.call(this, menu)',
      '}',
      'require(' + JSON.stringify(resolve('build/app/main.cjs')) + ')',
    ].join('\n'),
  )
  instance = await _electron.launch({ executablePath, args: [file, '--db-qa'], env, timeout: 25000 })
  const page = await instance.firstWindow()
  await page.getByRole('button', { name: '开始本机演练' }).waitFor()
  const labels = await instance.evaluate(() => (globalThis.menuHandle?.items || []).map(i => i.label))
  assert.equal(labels[0], '打开菜单')
  assert.equal(labels.filter(s => s === '打开菜单').length, 1)
  assert.ok(labels.includes('退出盘桥'))
  const windowState = () =>
    instance.evaluate(({ BrowserWindow, app }) => {
      const list = BrowserWindow.getAllWindows()
      const win = list[0]
      return {
        count: list.length,
        id: win?.id,
        visible: win?.isVisible(),
        focused: win?.isFocused(),
        minimized: win?.isMinimized(),
        hidden: app.isHidden(),
        tray: !globalThis.trayHandle.isDestroyed(),
      }
    })
  async function until(test, message) {
    const deadline = Date.now() + 6000
    let state
    do {
      state = await windowState()
      if (test(state)) return state
      await delay(60)
    } while (Date.now() < deadline)
    throw new Error(message + ' ' + JSON.stringify(state))
  }
  const shown = s => s.count === 1 && s.visible && s.focused && !s.minimized && !s.hidden && s.tray
  const clickOpen = () => instance.evaluate(() => globalThis.menuHandle.items[0].click())
  const initial = await windowState()
  await clickOpen()
  await until(shown, 'hidden window did not open')
  await instance.evaluate(({ BrowserWindow }) => BrowserWindow.getAllWindows()[0].minimize())
  await until(s => s.minimized, 'could not minimize')
  await clickOpen()
  assert.equal((await until(shown, 'could not restore the minimized window')).id, initial.id)
  await instance.evaluate(({ app }) => app.hide())
  await until(s => s.hidden, 'could not hide the app')
  await clickOpen()
  assert.equal((await until(shown, 'app stayed hidden')).id, initial.id)
  for (const event of ['activate', 'second-instance']) {
    await instance.evaluate(({ BrowserWindow, app }, name) => {
      BrowserWindow.getAllWindows()[0].hide()
      app.emit(name)
    }, event)
    assert.equal((await until(shown, 'activation failed')).id, initial.id)
  }
  await instance.evaluate(({ BrowserWindow }) => BrowserWindow.getAllWindows()[0].close())
  await until(s => s.count === 0 && s.tray, 'close did not release the window')
  const nextPage = instance.waitForEvent('window')
  await clickOpen()
  await (await nextPage).getByRole('button', { name: '开始本机演练' }).waitFor()
  const reopened = await until(shown, 'closed window not recreated')
  assert.notEqual(reopened.id, initial.id)
  await clickOpen()
  await clickOpen()
  assert.equal((await until(shown, 'extra windows')).id, reopened.id)
  console.log('PASS  打开菜单 · 最小化、应用隐藏、重复启动、关闭重建、连续点击保持单窗口')
} finally {
  if (instance) await instance.close()
  await rm(dir, { recursive: true, force: true, maxRetries: 3 })
}

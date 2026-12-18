import {
  app,
  BrowserWindow,
  dialog,
  ipcMain,
  Menu,
  nativeImage,
  powerSaveBlocker,
  session,
  shell,
  Tray,
} from 'electron'
import { join } from 'node:path'
import { tmpdir } from 'node:os'
import { mkdtempSync, rmSync } from 'node:fs'
import { stat } from 'node:fs/promises'
import { pathToFileURL } from 'node:url'
import { profile, checkPayload, checkBinary } from '../core/packages.ts'
import { Session, Journal, friendlyError } from '../core/session.ts'
import { discover, driverPath, externalLink, executeDevice } from '../core/native.ts'
import { deviceCommand, rematch } from '../core/volumes.ts'
import type { Device, DeviceAction, InventoryState } from '../core/volumes.ts'
import type { Job, Pick } from '../core/jobs.ts'
import type { Bridge, State } from './api.ts'
const mac = process.platform === 'darwin'
const qa = !app.isPackaged && process.argv.includes('--db-qa')
const selfTest = process.argv.includes('--diskbridge-check')
const isolated = qa || selfTest
const testHome = selfTest
  ? mkdtempSync(join(tmpdir(), 'DiskBridge-SelfCheck-'))
  : qa
    ? process.env.DB_TEST_HOME
    : undefined
app.name = 'DiskBridge'
if (isolated && !testHome) throw new Error('没有独立测试位置')
if (testHome) app.setPath('userData', testHome)
if (mac && isolated) app.dock?.hide()
if (process.platform === 'win32') app.setAppUserModelId('app.diskbridge.desktop')
if (!app.requestSingleInstanceLock()) app.quit()
const entry = join(__dirname, 'index.html')
const binary = join(
  app.isPackaged ? process.resourcesPath : join(process.cwd(), '.runtime'),
  mac ? 'restic' : 'restic.exe',
)
let win: BrowserWindow
let systemBusy = false
let cached: InventoryState | undefined
let pending: Promise<InventoryState> | undefined
const probe = async (): Promise<InventoryState> =>
  isolated
    ? {
        platform: mac ? 'darwin' : 'win32',
        drives: [],
        driverInstalled: false,
        alerts: [],
        checkedAt: new Date().toISOString(),
      }
    : discover()
const work = new Session(
  { binary, tempRoot: testHome || tmpdir() },
  new Journal(app.getPath('userData')),
  probe,
  async (job, d, destination) => {
    const trial = job.kind === 'trialStart' || job.kind === 'trialReply'
    const cross = (mac && d?.format === 'NTFS') || (!mac && d?.format === 'APFS')
    if (!trial && !cross) return true
    const label = d ? d.label + ' · ' + d.format + ' · ' + (d.size / 1e9).toFixed(2) + ' GB' : '选择的位置'
    const detail =
      label.replace(/[\p{C}]/gu, ' ').slice(0, 120) +
      '\n' +
      destination +
      '\n\n' +
      (trial
        ? '仅在新目录生成测试样本。回写时会对本次新建的样本执行改名和删除。不会格式化硬盘。'
        : '文件系统写入由独立驱动处理。驱动故障或突然断开可能造成数据丢失。请先做好独立备份。')
    const strict = trial || (!mac && d?.format === 'APFS')
    const result = await dialog.showMessageBox(win, {
      type: 'warning',
      message: trial ? '在此位置写入验收样本？' : '确认跨系统写入？',
      detail,
      buttons: ['取消', '确认写入'],
      cancelId: 0,
      defaultId: 0,
      checkboxLabel: strict
        ? '我确认这是可清空的测试位置，没有重要资料'
        : '已保存独立副本，可承担驱动写入风险',
      checkboxChecked: false,
    })
    return result.response === 1 && result.checkboxChecked
  },
)
function idle() {
  if (work.busy || systemBusy) throw new Error('已有任务正在进行')
}
async function exclusive<T>(job: () => Promise<T>) {
  idle()
  systemBusy = true
  const token = powerSaveBlocker.start('prevent-app-suspension')
  try {
    return await job()
  } finally {
    systemBusy = false
    if (powerSaveBlocker.isStarted(token)) powerSaveBlocker.stop(token)
  }
}
async function inventory(): Promise<State> {
  if (!cached || (!work.busy && !systemBusy)) {
    if (!pending)
      pending = probe().finally(() => {
        pending = undefined
      })
    cached = await pending
  }
  return { ...cached, version: __VERSION__, selfTest }
}
async function pick(kind: Pick) {
  if (!['folder', 'inventory', 'save'].includes(kind)) throw new Error('选择类型无效')
  const filters = [{ name: 'JSON 清单', extensions: ['json'] }]
  let path: string | undefined
  if (kind === 'save') {
    const choice = await dialog.showSaveDialog(win, {
      title: '保存到原件以外的新位置',
      defaultPath: '盘桥清单-' + new Date().toISOString().slice(0, 10) + '.json',
      filters,
      properties: ['createDirectory', 'showOverwriteConfirmation'],
    })
    if (!choice.canceled) path = choice.filePath
  } else {
    const choice = await dialog.showOpenDialog(
      win,
      kind === 'folder'
        ? { title: '选择文件夹', properties: ['openDirectory', 'createDirectory', 'dontAddToRecent'] }
        : { title: '打开已保存的文件清单', properties: ['openFile', 'dontAddToRecent'], filters },
    )
    if (!choice.canceled) path = choice.filePaths[0]
  }
  return path ? work.choose(path, kind) : null
}
async function launch(path: string) {
  const err = await shell.openPath(path)
  if (err) throw new Error('系统未能打开该位置，请检查路径和权限')
}
async function current(key: string) {
  if (isolated) throw new Error('隔离测试模式禁用真实设备')
  const previous = cached?.drives.find(v => v.key === key)
  if (!previous) throw new Error('设备列表已变化，请刷新')
  return rematch(previous, (await probe()).drives)
}
const actionDetails: Record<DeviceAction, (d: Device) => [string, string]> = {
  write: d =>
    d.provider === '盘桥 NTFS'
      ? [
          '下次接入允许写入',
          '仅对此 NTFS 卷保存偏好。安全推出并重连后，盘桥将检查卷状态，必要时尝试回滚本机中断的写入。异常断开可能导致数据损失。完全克隆的卷也可能匹配此授权，请勿同时连接。',
        ]
      : [
          '开启实验性写入',
          '仅供可清空的普通 APFS 测试卷。异常断开或驱动故障可能导致整个卷损坏。切换时会重新挂载同一分区上的卷，请先关闭所有文件。此设置由 winapfs 保存，重新接入后仍可能生效。测试完请主动切回只读。',
        ],
  readonly: d =>
    d.provider === '盘桥 NTFS'
      ? [
          '撤销写入授权',
          '下次接入时盘桥将以只读方式挂载。目前 Finder 的权限不变，请在所有写入完成后安全推出整盘。',
        ]
      : ['切回只读', '请关闭同一分区所有卷上的文件，切换时会重新挂载。winapfs 将保存新的访问偏好。'],
  verify: () => [
    '检查文件系统',
    '检查文件系统结构，可能短暂卸载卷或需要系统权限。不会请求修复。请保持供电与连接。',
  ],
  mount: d => [
    '挂载卷',
    d.provider === 'winapfs'
      ? 'winapfs 会按已保存的设置挂载，之前开启过写入的卷可能仍可写。请勿用于唯一副本。'
      : '将尝试以只读方式挂载。',
  ],
  eject: d => [
    '安全推出',
    mac
      ? '将推出这块物理盘上的全部卷，请先关闭打开的文件。'
      : d.provider === 'winapfs'
        ? 'winapfs 将卸载这块物理盘上的全部卷并请求 Windows 弹出整盘。请先关闭所有打开的文件。'
        : '请在系统安全删除窗口中再次确认设备。',
  ],
}
async function operate(key: string, action: DeviceAction) {
  if (!Object.hasOwn(actionDetails, action)) throw new Error('不支持的操作')
  const drive = await current(key)
  deviceCommand(drive, action, mac ? 'darwin' : 'win32')
  const [verb, note] = actionDetails[action](drive)
  const label = drive.label.replace(/[\p{C}]/gu, ' ').slice(0, 90)
  const result = await dialog.showMessageBox(win, {
    type: action === 'write' ? 'warning' : 'question',
    message: verb + ' · ' + label,
    detail:
      drive.format +
      '   ' +
      drive.disk +
      '   ' +
      drive.device +
      '   ' +
      (drive.size / 1e9).toFixed(2) +
      ' GB\n\n' +
      note,
    buttons: ['取消', verb],
    cancelId: 0,
    defaultId: 0,
    ...(action === 'write'
      ? { checkboxLabel: '我确认这是可清空的测试盘，且没有重要数据', checkboxChecked: false }
      : {}),
  })
  if (result.response !== 1) return null
  if (action === 'write' && !result.checkboxChecked) throw new Error('请先确认测试盘。未请求写入。')
  const answer = await executeDevice(drive, action)
  return answer
}
type HandlerMap = Omit<Bridge, 'onProgress'>
const handlers: HandlerMap = {
  state: inventory,
  choose: kind => exclusive(() => pick(kind)),
  run: job =>
    exclusive(async () => {
      let tick = 0,
        stage = ''
      try {
        if (
          ['demo', 'newBackup', 'backup', 'versions', 'restore', 'recover', 'audit', 'check'].includes(
            job.kind,
          )
        ) {
          await checkBinary(binary, mac ? __RESTIC_MAC__ : __RESTIC_WIN__)
        }
        const result = await work.run(job, p => {
          const now = performance.now()
          if (stage !== p.stage || now - tick > 110) {
            if (!win.isDestroyed()) win.webContents.send('db:progress', p)
            stage = p.stage
            tick = now
          }
        })
        if (selfTest) {
          const passed = job.kind === 'demo' && result.proof?.remaining === 0 && result.proof?.detected === 2
          console.log('DiskBridge self-check', JSON.stringify(result.proof))
          setImmediate(() => app.exit(passed ? 0 : 2))
        }
        return result
      } catch (e) {
        if (selfTest) {
          console.error(friendlyError(e))
          setImmediate(() => app.exit(3))
        }
        throw e
      }
    }),
  cancel: async () => work.cancel(),
  recent: () => work.journal.items(),
  clearRecent: () =>
    exclusive(async () => {
      const dlg = await dialog.showMessageBox(win, {
        type: 'question',
        message: '清空本机任务记录？',
        detail: '已保存的文件、清单和备份都将保留。',
        buttons: ['取消', '清空记录'],
        defaultId: 0,
        cancelId: 0,
      })
      if (dlg.response !== 1) return false
      await work.journal.clear()
      return true
    }),
  openResult: id =>
    exclusive(async () => {
      if (isolated) throw new Error('隔离模式禁用打开外部路径')
      const path = await work.resultPath(id)
      if ((await stat(path)).isDirectory()) await launch(path)
      else shell.showItemInFolder(path)
    }),
  exportReport: id =>
    exclusive(async () => {
      const out = await dialog.showSaveDialog(win, {
        title: '导出明文报告，可能含相对文件名',
        defaultPath: '盘桥报告-' + Date.now() + '.json',
        filters: [{ name: 'JSON 报告', extensions: ['json'] }],
        properties: ['createDirectory', 'showOverwriteConfirmation'],
      })
      if (out.canceled || !out.filePath) return false
      await work.export(id, out.filePath)
      return true
    }),
  openVolume: key =>
    exclusive(async () => {
      const d = await current(key)
      if (!d.mount || !(await stat(d.mount)).isDirectory()) throw new Error('请先挂载该卷')
      await launch(d.mount)
    }),
  operate: (key, action) => exclusive(() => operate(key, action)),
  checkInstaller: kind =>
    exclusive(async () => {
      const expected = profile(kind)
      const data = await dialog.showOpenDialog(win, {
        title: '校验 ' + expected.name + ' 的 SHA-256',
        properties: ['openFile', 'dontAddToRecent'],
        filters: [{ name: expected.title, extensions: [expected.extension] }],
      })
      if (data.canceled || !data.filePaths[0]) return null
      return checkPayload(data.filePaths[0], kind)
    }),
  driver: kind =>
    exclusive(async () => {
      if (isolated) throw new Error('隔离模式禁用外部程序')
      if (kind === 'extensions') {
        if (!mac) throw new Error('仅限 macOS')
        await shell
          .openExternal(
            'x-apple.systempreferences:com.apple.ExtensionsPreferences?extensionPointIdentifier=com.apple.fskit.fsmodule',
          )
          .catch(() =>
            shell.openExternal('x-apple.systempreferences:com.apple.LoginItems-Settings.extension'),
          )
        return
      }
      if (kind === 'installed') {
        if (mac) throw new Error('Mac 上请使用系统文件系统扩展设置')
        const path = await driverPath()
        if (!path) throw new Error('未找到已安装的驱动程序')
        const ask = await dialog.showMessageBox(win, {
          type: 'warning',
          message: '打开已安装的驱动管理器？',
          detail: '驱动可能自动挂载已连接的盘。请先断开含有重要资料的硬盘。\n\n' + path,
          buttons: ['取消', '打开管理器'],
          defaultId: 0,
          cancelId: 0,
        })
        if (ask.response === 1) {
          if (path !== (await driverPath())) throw new Error('驱动管理器已变化，请重新选择')
          await launch(path)
        }
      } else if (kind === 'win') await shell.openExternal(externalLink(kind))
      else throw new Error('无效驱动选项')
    }),
}
for (const [name, handle] of Object.entries(handlers)) {
  ipcMain.handle('db:' + name, async (event, ...args: unknown[]) => {
    try {
      if (
        !win ||
        win.isDestroyed() ||
        event.sender !== win.webContents ||
        event.senderFrame !== win.webContents.mainFrame ||
        event.senderFrame.url !== pathToFileURL(entry).href
      )
        throw new Error('来源不受信任')
      if (
        selfTest &&
        name !== 'state' &&
        name !== 'recent' &&
        !(name === 'run' && (args[0] as Job)?.kind === 'demo')
      )
        throw new Error('自检仅支持临时样本')
      return { ok: true, value: await (handle as (...args: unknown[]) => Promise<unknown>)(...args) }
    } catch (e) {
      return { ok: false, error: friendlyError(e) }
    }
  })
}
// A signed pair has its own native status item. The portable file tools
// are loaded by upstream Electron, so they own a single status item.
let fileTray: Tray | undefined
function installFileTray() {
  if (!mac || app.isPackaged || selfTest || fileTray) return
  const icon = nativeImage.createEmpty()
  icon.addRepresentation({ scaleFactor: 2, buffer: Buffer.from(__TRAY_ICON__, 'base64') })
  icon.setTemplateImage(true)
  fileTray = new Tray(icon)
  fileTray.setToolTip('盘桥 · 文件工具')
  fileTray.setContextMenu(
    Menu.buildFromTemplate([
      { label: '打开菜单', click: openMainWindow },
      { type: 'separator' },
      { label: '退出盘桥', click: () => app.quit() },
    ]),
  )
}

function openMainWindow() {
  if (selfTest || !app.isReady() || !win) return
  if (mac && app.isHidden()) app.show()
  if (win.isDestroyed()) {
    create(true)
    return
  }
  if (win.isMinimized()) win.restore()
  win.show()
  win.focus()
}

function create(reopened = false) {
  win = new BrowserWindow({
    width: 1140,
    height: 768,
    minWidth: 960,
    minHeight: 675,
    backgroundColor: '#f7f9fc',
    show: false,
    title: '盘桥 · DiskBridge',
    autoHideMenuBar: true,
    ...(mac ? { titleBarStyle: 'hiddenInset' as const, trafficLightPosition: { x: 18, y: 18 } } : {}),
    webPreferences: {
      preload: join(__dirname, 'preload.cjs'),
      sandbox: true,
      contextIsolation: true,
      nodeIntegration: false,
      webSecurity: true,
      spellcheck: false,
      devTools: qa,
      backgroundThrottling: !isolated,
    },
  })
  win.webContents.setWindowOpenHandler(() => ({ action: 'deny' }))
  win.webContents.on('will-navigate', event => event.preventDefault())
  win.webContents.on('will-attach-webview', event => event.preventDefault())
  win.webContents.on('before-input-event', (event, input) => {
    if (((input.meta || input.control) && input.key.toLowerCase() === 'r') || input.key === 'F5')
      event.preventDefault()
  })
  const created = win
  created.once('ready-to-show', () => {
    if (created === win && !created.isDestroyed() && (!isolated || reopened)) {
      created.show()
      if (reopened) created.focus()
    }
  })
  win.on('close', e => {
    if (!isolated && (work.busy || systemBusy)) {
      e.preventDefault()
      dialog.showMessageBoxSync(win, {
        type: 'info',
        message: '请先结束当前操作',
        detail: '任务进行中，请等待结束或在窗口内取消。此时不要拔出设备。',
        buttons: ['知道了'],
      })
    }
  })
  win.loadFile(entry).catch(() => {
    if (selfTest) app.exit(4)
  })
}
app.on('second-instance', openMainWindow)
app.whenReady().then(() => {
  session.defaultSession.setPermissionRequestHandler((_wc, _perm, allow) => allow(false))
  session.defaultSession.setPermissionCheckHandler(() => false)
  session.defaultSession.on('will-download', event => event.preventDefault())
  if (mac)
    Menu.setApplicationMenu(
      Menu.buildFromTemplate([{ role: 'appMenu' }, { role: 'editMenu' }, { role: 'windowMenu' }]),
    )
  else Menu.setApplicationMenu(null)
  installFileTray()
  create()
  if (mac) app.on('activate', openMainWindow)
  if (selfTest) setTimeout(() => app.exit(5), 90000).unref()
})
app.on('window-all-closed', () => {
  // Destroy the idle renderer on close. The menu can recreate it on demand.
  if (!fileTray || fileTray.isDestroyed()) app.quit()
})
app.on('will-quit', () => {
  fileTray?.destroy()
  fileTray = undefined
})
app.on('quit', () => {
  if (selfTest && testHome)
    try {
      rmSync(testHome, { recursive: true, force: true, maxRetries: 2 })
    } catch {
      /* an OS helper may still hold the test profile */
    }
})

// QA runs on macOS using the local unpacked development build, a unique
// profile and temporary sample files. Dialog picks stay inside that sandbox.
import assert from 'node:assert/strict'
import { mkdtemp, readFile, writeFile, mkdir, readdir, realpath, rm, stat } from 'node:fs/promises'
import { existsSync } from 'node:fs'
import { tmpdir } from 'node:os'
import { join, resolve } from 'node:path'
import { _electron } from 'playwright'
const base = resolve('build/app')
const executablePath = resolve('.runtime/electron/Electron.app/Contents/MacOS/Electron')
assert.ok(existsSync(join(base, 'index.html')), '请先构建桌面应用')
assert.ok(existsSync(executablePath), '请先获取经过校验的 Electron')
const root = await mkdtemp(join(await realpath(tmpdir()), 'DiskBridge-UI-'))
const shots = resolve('.scratch/ui')
await mkdir(shots, { recursive: true })
const env = { ...process.env, DB_TEST_HOME: root }
delete env.ELECTRON_RUN_AS_NODE
delete env.NODE_OPTIONS
let app
try {
  app = await _electron.launch({ executablePath, args: [base, '--db-qa'], env, timeout: 25000 })
  const errors = []
  const page = await app.firstWindow()
  page.setDefaultTimeout(65000)
  page.on('pageerror', e => errors.push(e.message))
  page.on('console', m => {
    if (m.type() === 'error') errors.push(m.text().slice(0, 350))
  })
  const button = name => page.getByRole('button', { name, exact: true })
  const click = name => button(name).click()
  const show = async text => page.getByText(text, { exact: true }).first().waitFor()
  const image = async name => {
    await page.screenshot({ path: join(shots, name + '.png'), animations: 'disabled', scale: 'css' })
  }
  const done = async title => {
    await page
      .getByText(title, { exact: true })
      .first()
      .or(page.getByText('操作未完成', { exact: true }).first())
      .first()
      .waitFor()
    assert.equal(
      await page.getByText(title, { exact: true }).first().isVisible(),
      true,
      '任务结果与预期不同 · ' + title,
    )
    await click('完成')
  }
  const select = async (name, path) => {
    assert.ok(path.startsWith(root + '/'))
    await app.evaluate(({ dialog }, p) => {
      dialog.showOpenDialog = async () => ({ canceled: false, filePaths: [p] })
      dialog.showSaveDialog = async () => ({ canceled: false, filePath: p })
    }, path)
    await click(name)
    await page.getByText(path, { exact: true }).first().waitFor()
  }
  await show('等待连接移动硬盘')
  await page.evaluate(() => document.fonts.ready)
  await image('home')
  assert.equal(await page.evaluate(() => typeof window.require), 'undefined')
  assert.equal(await page.evaluate(() => typeof window.bridge.invoke), 'undefined')
  assert.equal(await page.evaluate(() => typeof window.process), 'undefined')
  assert.equal(
    await page.evaluate(async () => {
      try {
        await window.bridge.run({ kind: 'format' })
        return true
      } catch {
        return false
      }
    }),
    false,
  )
  await click('开始本机演练')
  await show('本机演练通过')
  await image('demo')
  const reportPath = join(root, 'report.json')
  await app.evaluate(({ dialog }, p) => {
    dialog.showSaveDialog = async () => ({ canceled: false, filePath: p })
  }, reportPath)
  await click('导出报告')
  await show('报告已导出')
  assert.ok(JSON.parse(await readFile(reportPath, 'utf8')).proof.remaining === 0)
  await click('完成')
  console.log('PASS  隔离窗口、任务白名单、本机演练')
  const src = join(root, '测试相片'),
    dst = join(root, '测试存储'),
    file = join(src, '晚霞 📷.jpg')
  await mkdir(join(src, '空目录'), { recursive: true })
  await mkdir(dst)
  await writeFile(file, 'seed')
  await click('安全复制')
  await select('选择原件', src)
  await select('选择目标', dst)
  await image('copy')
  await click('开始安全复制')
  await done('新副本已核对')
  assert.equal(await readFile(join(dst, (await readdir(dst))[0], 'data', '晚霞 📷.jpg'), 'utf8'), 'seed')
  console.log('PASS  安全复制与回读')
  const json = join(root, '清单.json')
  await click('文件核对')
  await select('选择待查目录', src)
  await select('保存清单到', json)
  await click('建立清单')
  await done('文件清单已保存')
  await writeFile(file, 'edit')
  await click('核对清单')
  await select('选择已有清单', json)
  await click('开始核对')
  await show('发现 1 项差异或名称风险')
  await show('晚霞 📷.jpg')
  await image('diff')
  await click('完成')
  await click('比较目录')
  await select('选择对照目录', join(dst, (await readdir(dst))[0], 'data'))
  await click('开始比较')
  await done('发现 1 项差异或名称风险')
  console.log('PASS  建立清单、检测同大小内容变化、目录比较')
  const password = 'temporary-test-only'
  await click('版本备份')
  await select('选择备份原件', src)
  await select('选择仓库位置', dst)
  await page.getByLabel('仓库密码', { exact: true }).fill(password)
  await page.getByLabel('再次输入密码', { exact: true }).fill(password)
  await image('backup')
  await page.getByLabel('再次输入密码', { exact: true }).fill('other')
  assert.equal(await button('新建并备份').isDisabled(), true)
  await page.getByLabel('再次输入密码', { exact: true }).fill(password)
  await click('新建并备份')
  await done('备份版本已保存')
  const repo = join(
    dst,
    (await readdir(dst)).find(name => name.startsWith('盘桥备份库')),
  )
  assert.equal((await stat(join(repo, 'config'))).isFile(), true)
  await writeFile(file, 'oops')
  await click('恢复与检查')
  if (!(await page.getByText(repo, { exact: true }).count())) await select('选择已有仓库', repo)
  await page.getByLabel('仓库密码', { exact: true }).fill(password)
  await click('加载版本')
  await show('选择历史版本')
  await image('versions')
  await click('全量检查仓库')
  await done('仓库全量检查通过')
  await click('核对现有文件')
  await select('选择当前目录', src)
  await click('核对这个版本')
  await done('发现 1 项差异或名称风险')
  await click('恢复文件')
  await select('选择恢复位置', dst)
  await click('恢复到新目录')
  await done('已恢复到新目录')
  const recovered = join(
    dst,
    (await readdir(dst)).find(name => name.startsWith('盘桥恢复')),
  )
  assert.equal(await readFile(join(recovered, 'data', '晚霞 📷.jpg'), 'utf8'), 'edit')
  assert.equal(await readFile(file, 'utf8'), 'oops')
  await click('只找回差异')
  await image('recover')
  await click('找回差异文件')
  await done('差异文件已找回')
  const selectively = join(
    dst,
    (await readdir(dst)).find(name => name.startsWith('盘桥找回')),
  )
  assert.equal(await readFile(join(selectively, 'data', '晚霞 📷.jpg'), 'utf8'), 'edit')
  assert.equal(await readFile(file, 'utf8'), 'oops')
  console.log('PASS  真实加密备份、全库检查、历史核对、新目录恢复')
  await click('任务记录')
  await show('从版本恢复')
  await image('recent')
  await app.evaluate(({ dialog }) => {
    dialog.showMessageBox = async () => ({ response: 1, checkboxChecked: false })
  })
  await click('清空记录')
  await show('暂无任务记录')
  await click('驱动与设置')
  await show('盘桥 NTFS')
  await show('Windows 电脑上的 APFS')
  assert.equal(await page.getByText(/盘屿|Volisle/i).count(), 0)
  assert.equal(await page.getByText(/GitHub 文件工具包不含 NTFS 驱动/).count(), 1)
  assert.equal(await button('打开文件系统扩展').count(), 0)
  assert.equal(await button('打开驱动管理器').count(), 0)
  assert.equal(
    await page.evaluate(async () => {
      try {
        await window.bridge.checkInstaller('mac')
        return false
      } catch {
        return true
      }
    }),
    true,
  )
  await image('settings')
  await app.evaluate(({ dialog }, p) => {
    dialog.showOpenDialog = async () => ({ canceled: false, filePaths: [p] })
  }, file)
  await click('校验 winapfs 安装包')
  await show('操作未完成')
  await click('知道了')
  await app.evaluate(({ BrowserWindow }) => BrowserWindow.getAllWindows()[0].setSize(960, 675))
  for (const [tab, tag] of [
    ['设备总览', 'min-home'],
    ['文件核对', 'min-verify'],
    ['版本备份', 'min-backup'],
    ['驱动与设置', 'min-settings'],
  ]) {
    await click(tab)
    await image(tag)
    assert.equal(
      await page.evaluate(
        () =>
          document.documentElement.scrollWidth > window.innerWidth ||
          [...document.querySelectorAll('main')].some(el => el.scrollWidth > el.clientWidth + 1),
      ),
      false,
      '横向溢出 ' + tab,
    )
  }
  await click('新盘验收')
  await image('trial')
  await click('返回复核')
  await select('选择验收目录', src)
  await click('只读复核')
  await show('操作未完成')
  await click('知道了')
  // The real OS confirmation is stubbed only here, in the development process.
  await click('写入去程')
  const portal = join(root, '跨机验收')
  await mkdir(portal)
  await select('选择测试位置', portal)
  await click('生成去程样本')
  await show('任务已取消')
  await click('知道了')
  assert.deepEqual(await readdir(portal), [])
  await app.evaluate(({ dialog }) => {
    dialog.showMessageBox = async () => ({ response: 1, checkboxChecked: true })
  })
  await click('生成去程样本')
  await done('去程样本已写入并核对')
  const sample = join(
    portal,
    (await readdir(portal)).find(s => s.startsWith('盘桥验收')),
  )
  await click('核对并回写')
  await select('选择验收目录', sample)
  await click('开始核对并回写')
  await done('回程样本已写入并核对')
  await click('返回复核')
  await click('只读复核')
  await show('两组样本核对通过')
  await image('trial-done')
  await click('完成')
  console.log('PASS  本地验收、拦截未确认写入、实测去程和回程、避免误报双系统测试')
  await app.evaluate(({ ipcMain }) => {
    ipcMain.removeHandler('db:state')
    ipcMain.handle('db:state', () => ({
      ok: true,
      value: {
        checkedAt: new Date().toISOString(),
        platform: 'win32',
        version: '0.3.0',
        selfTest: false,
        driverInstalled: true,
        alerts: [],
        drives: [
          {
            key: 'qa-device',
            label: '测试卷 · 临时样本',
            uuid: 'demo',
            disk: 'PhysicalDrive7',
            device: 'W:',
            provider: 'winapfs',
            bus: 'USB',
            mount: 'W:' + String.fromCharCode(92),
            access: 'ro',
            format: 'APFS',
            external: true,
            protected: false,
            health: 'unknown',
            size: 512000000000,
            free: 411983823232,
            allowWrite: true,
            note: '',
          },
        ],
      },
    }))
  })
  await click('设备总览')
  await show('测试卷 · 临时样本')
  await image('win-fixture')
  await click('实验性写入')
  await show('隔离测试模式禁用真实设备')
  await click('知道了')
  await click('驱动与设置')
  await image('win-settings')
  await app.evaluate(({ ipcMain }) => {
    const drives = [false, true].map((write, i) => ({
      key: 'qa-disk-' + i,
      label: write ? '测试卷 · 已授权' : '测试卷 · 初次接入',
      uuid: 'test-' + i,
      connectionId: String(5678 + i),
      disk: 'disk12',
      device: 'disk12s' + (i + 1),
      mount: '/Volumes/QA' + i,
      provider: '盘桥 NTFS',
      linkSpeed: '10 Gb/s',
      format: 'NTFS',
      bus: 'USB',
      access: write ? 'rw' : 'ro',
      external: true,
      protected: false,
      health: 'unknown',
      size: 255693160448,
      free: 200000000000,
      allowWrite: false,
      session: { canGrant: !write, nextWrite: write, writing: false },
      note: '',
    }))
    ipcMain.removeHandler('db:state')
    ipcMain.handle('db:state', () => ({
      ok: true,
      value: {
        checkedAt: new Date().toISOString(),
        platform: 'darwin',
        version: '0.3.0',
        selfTest: false,
        driverInstalled: true,
        module: {
          installed: true,
          enabled: true,
          groupAvailable: true,
          locationMatches: true,
          otherNTFS: false,
        },
        alerts: [],
        drives,
      },
    }))
  })
  await click('设备总览')
  await click('刷新')
  await show('测试卷 · 初次接入')
  await show('撤销写入授权')
  assert.ok((await page.locator('body').innerText()).includes('USB 10 Gb/s'))
  await image('mac-fskit')
  await click('下次接入允许写入')
  await show('隔离测试模式禁用真实设备')
  await click('知道了')
  await click('驱动与设置')
  await show('已启用')
  assert.equal(await button('打开文件系统扩展').count(), 1)
  assert.equal(await page.getByText(/GitHub 文件工具包不含 NTFS 驱动/).count(), 0)
  await image('mac-settings')
  assert.equal(await button('打开驱动管理器').count(), 0)
  console.log('PASS  盘桥内置扩展状态、单卷授权与撤销、隔离模式阻止真实设备操作')
  assert.deepEqual(errors, [])
  console.log('PASS  历史记录、设置与小窗口检查')
} catch (e) {
  if (app?.windows().length) {
    const page = app.windows()[0]
    await page.screenshot({ path: join(shots, 'failure.png') }).catch(() => {})
    console.error(
      (
        await page
          .locator('body')
          .innerText({ timeout: 1200 })
          .catch(() => '')
      ).slice(-900),
    )
  }
  throw e
} finally {
  if (app) await app.close().catch(() => {})
  await rm(root, { force: true, recursive: true, maxRetries: 3 })
}

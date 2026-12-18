import { useCallback, useEffect, useRef, useState } from 'react'
import { createRoot } from 'react-dom/client'
import {
  CheckCircle2,
  CircleAlert,
  DatabaseBackup,
  Download,
  Files,
  FolderOpen,
  History,
  Info,
  LayoutGrid,
  LoaderCircle,
  Lock,
  RefreshCw,
  ScanLine,
  Settings2,
  Usb,
} from 'lucide-react'
import type { LucideIcon } from 'lucide-react'
import type { Job, Choice, Pick } from '../core/jobs.ts'
import type { Device, DeviceAction } from '../core/volumes.ts'
import type { Progress, Difference } from '../core/inventory.ts'
import type { Recent, Answer } from '../core/session.ts'
import type { State } from '../desktop/api.ts'
import { Overview, HistoryPage, Settings } from './Overview.tsx'
import { Backup, Copy, Verify, Trial } from './Tasks.tsx'
import { Mark } from './Artwork.tsx'
import { Modal, Notice, headings, jobNames, bytes, duration } from './common.tsx'
import type { UI, Page } from './common.tsx'
import './style.css'

type Busy = { title: string; start: number; device?: boolean }
type Message = { title: string; text: string; detail?: string; error?: boolean }
const icons: Record<Page, LucideIcon> = {
  trial: Usb,
  home: LayoutGrid,
  copy: Files,
  verify: ScanLine,
  backup: DatabaseBackup,
  recent: History,
  settings: Settings2,
}
const explains: Record<Page, string> = {
  trial: '使用两台电脑核对同一块空白测试盘',
  home: '查看外置设备与文件保护状态',
  copy: '把资料复制到一个新位置',
  verify: '通过 SHA-256 检查文件内容',
  backup: '保存历史版本，核对并恢复文件',
  recent: '查看本机最近的文件操作',
  settings: '管理本机文件系统支持',
}
const actions: Record<DeviceAction, string> = {
  verify: '检查文件系统',
  mount: '挂载设备',
  write: '请求实验性写入',
  readonly: '切回只读',
  eject: '安全推出',
}
const diffName: Record<Difference['code'], string> = {
  added: '新增',
  missing: '缺失',
  changed: '内容改变',
  type: '类型改变',
  time: '修改时间',
  risk: '名称风险',
}
const brief = (e: unknown) => (e instanceof Error ? e.message : String(e))
function Nav({ page, go, site }: { page: Page; go: (p: Page) => void; site: State }) {
  const button = (key: Page) => {
    const Icon = icons[key]
    return (
      <button
        key={key}
        className={page === key ? 'active' : ''}
        aria-current={page === key ? 'page' : undefined}
        onClick={() => go(key)}
      >
        <Icon size={19} />
        {headings[key]}
      </button>
    )
  }
  return (
    <aside>
      <div className="brand">
        <Mark />
        <div>
          盘桥<small>DiskBridge</small>
        </div>
      </div>
      <nav>
        {button('home')}
        <div className="nav-section">文件保护</div>
        {button('copy')}
        {button('verify')}
        {button('backup')}
        <div className="separator" />
        {button('trial')}
        {button('recent')}
      </nav>
      <nav className="lower">{button('settings')}</nav>
      <div className="local-note">
        <div>
          <Lock size={14} />
          仅在本机处理
        </div>
        <p>
          {site.platform === 'darwin' ? 'macOS' : 'Windows'} · v{site.version}
        </p>
      </div>
    </aside>
  )
}
function BusyPanel({ busy, progress }: { busy: Busy; progress?: Progress }) {
  const [cancelled, setCancelled] = useState(false)
  const [now, tick] = useState(Date.now())
  useEffect(() => {
    const timer = setInterval(() => tick(Date.now()), 1000)
    return () => clearInterval(timer)
  }, [])
  const total = progress?.total ?? 0,
    done = progress?.bytes ?? 0
  const stage = progress?.stage
  return (
    <Modal heading={busy.title}>
      <div className="dialogheading">
        <span className="tile blue">
          <LoaderCircle className="spin" />
        </span>
        <div>
          <h2>{busy.title}</h2>
          <p>{duration(now - busy.start)}</p>
        </div>
      </div>
      <div className="runstage" role="status">
        <div className="row spread">
          <b>{cancelled ? '正在安全停止' : stage || '等待系统响应'}</b>
          <strong>{total > 0 ? Math.min(100, Math.floor((done / total) * 100)) + '%' : ''}</strong>
        </div>
        {total > 0 ? (
          <progress value={Math.min(total, done)} max={total} />
        ) : (
          <div className="indeterminate" />
        )}
        {progress && (
          <div className="row spread">
            <p>
              {progress.files.toLocaleString('zh-CN')}
              {progress.totalFiles !== undefined
                ? ' / ' + progress.totalFiles.toLocaleString('zh-CN')
                : ''}{' '}
              个文件
            </p>
            <p>
              {bytes(done)}
              {total > 0 ? ' / ' + bytes(total) : ''}
            </p>
          </div>
        )}
        {progress?.path && (
          <p className="current" title={progress.path}>
            {progress.path}
          </p>
        )}
      </div>
      <div className="footlinks">
        <p>
          {cancelled
            ? '正在等待当前步骤结束，请保持连接。'
            : busy.title === '本机演练'
              ? '只操作临时生成的样本。'
              : '请勿拔出硬盘或修改源文件。'}
        </p>
        {!busy.device && (
          <button
            className="btn small"
            disabled={cancelled}
            onClick={() => {
              setCancelled(true)
              void window.bridge.cancel()
            }}
          >
            取消任务
          </button>
        )}
      </div>
    </Modal>
  )
}
function MessagePanel({ message, close }: { message: Message; close: () => void }) {
  return (
    <Modal heading={message.title} close={close}>
      <div className="dialogheading">
        <span className={'tile ' + (message.error ? 'red' : 'blue')}>
          {message.error ? <CircleAlert /> : <Info />}
        </span>
        <h2>{message.title}</h2>
      </div>
      <p className="description">{message.text}</p>
      {message.detail && <pre>{message.detail}</pre>}
      <div className="modalactions">
        <button className="btn primary" onClick={close}>
          知道了
        </button>
      </div>
    </Modal>
  )
}
function Result({ answer, close }: { answer: Answer; close: () => void }) {
  const [note, setNote] = useState(''),
    [error, setError] = useState(false)
  const [filter, setFilter] = useState('all')
  const caution = answer.state === 'attention'
  const stats = answer.counts
  const proof = answer.proof
  const changes = answer.differences ?? []
  const codes = [...new Set(changes.map(d => d.code))]
  async function act(operation: () => Promise<boolean | void>) {
    setNote('')
    try {
      const ok = await operation()
      if (ok) {
        setNote('报告已导出')
        setError(false)
      }
    } catch (e) {
      setNote(brief(e))
      setError(true)
    }
  }
  const total = answer.differenceCount ?? 0
  const platformName = (os: string) => (os === 'darwin' ? 'macOS' : os === 'win32' ? 'Windows' : os)
  return (
    <Modal heading={answer.title} close={close}>
      <div className="dialogheading">
        <span className={'tile ' + (caution ? 'orange' : 'teal')}>
          {caution ? <CircleAlert /> : <CheckCircle2 />}
        </span>
        <h2>{answer.title}</h2>
      </div>
      <p className="description">{answer.message}</p>
      {stats && (
        <div className="stats">
          <div>
            <b>{stats.files.toLocaleString('zh-CN')}</b>
            <p>{proof ? '恢复文件' : '文件'}</p>
          </div>
          <div>
            <b>{proof ? proof.detected : stats.dirs.toLocaleString('zh-CN')}</b>
            <p>{proof ? '发现差异' : '文件夹'}</p>
          </div>
          <div>
            <b>{proof ? proof.remaining : bytes(stats.bytes)}</b>
            <p>{proof ? '恢复后差异' : '数据量'}</p>
          </div>
        </div>
      )}
      {answer.trial && (
        <p className="pathline">
          去程 · {platformName(answer.trial.from)}
          {answer.trial.to && '　回程 · ' + platformName(answer.trial.to)}　
          {answer.trial.large ? '大文件测试' : '标准样本'}
        </p>
      )}
      {answer.output && (
        <div className="pathline">
          <b>保存位置</b>
          <span>{answer.output}</span>
        </div>
      )}
      {(answer.sameVolume || answer.samePhysicalDisk) && (
        <Notice warning>
          原件和副本位于同一卷或同一块物理盘，无法抵御整盘故障。请另存一份到其他物理盘。
        </Notice>
      )}
      {!!answer.systemFiles && (
        <Notice>
          另识别出 {answer.systemFiles.toLocaleString('zh-CN')} 个 macOS
          自动添加的来源属性文件。已单独计数，未删除。
        </Notice>
      )}
      {answer.logIssue && <Notice warning>本次操作未能写入任务记录。</Notice>}
      {changes.length > 0 && (
        <div className="difference">
          <div className="row spread">
            <b>差异明细</b>
            {codes.length > 1 && (
              <select aria-label="按差异类型筛选" value={filter} onChange={e => setFilter(e.target.value)}>
                <option value="all">全部类型</option>
                {codes.map(code => (
                  <option key={code} value={code}>
                    {diffName[code]}
                  </option>
                ))}
              </select>
            )}
          </div>
          <div className="diffrows">
            {changes
              .filter(d => filter === 'all' || filter === d.code)
              .map((d, i) => (
                <div key={d.path + i}>
                  <em className={'diff ' + d.code}>{diffName[d.code]}</em>
                  <div>
                    {d.path}
                    {d.reason && <p>{d.reason}</p>}
                  </div>
                </div>
              ))}
          </div>
          {total > changes.length && (
            <p>
              这里只显示前 {changes.length} 项，请导出完整报告查看全部 {total} 项。
            </p>
          )}
        </div>
      )}
      {answer.digest && (
        <details>
          <summary>查看 SHA-256 清单摘要</summary>
          <pre>{answer.digest}</pre>
        </details>
      )}
      {note && (
        <p className={error ? 'issue' : 'success'} role="status">
          {note}
        </p>
      )}
      <div className="modalactions">
        <button
          className="link"
          title="明文 JSON 可能含相对文件名"
          onClick={() => act(() => window.bridge.exportReport(answer.reportId))}
        >
          <Download size={15} />
          导出报告
        </button>
        {answer.output && (
          <button className="btn" onClick={() => act(() => window.bridge.openResult(answer.reportId))}>
            <FolderOpen size={16} />
            查看位置
          </button>
        )}
        <button className="btn primary" onClick={close}>
          完成
        </button>
      </div>
    </Modal>
  )
}
function App() {
  const [page, setPage] = useState<Page>('home')
  const [site, setSite] = useState<State>()
  const [recent, setRecent] = useState<Recent[]>([])
  const [fetching, loading] = useState(false)
  const [busy, setBusy] = useState<Busy>()
  const [progress, step] = useState<Progress>()
  const [answer, setAnswer] = useState<Answer>()
  const [message, setMessage] = useState<Message>()
  const main = useRef<HTMLElement>(null)
  const active = useRef(false),
    getting = useRef(false)
  const fail = (e: unknown) =>
    setMessage({
      title: brief(e).startsWith('已取消') ? '任务已取消' : '操作未完成',
      text: brief(e),
      error: true,
    })
  const info = (title: string, text: string, detail?: string) => setMessage({ title, text, detail })
  const sync = useCallback(async (manual = false) => {
    if (getting.current || active.current) return
    getting.current = true
    if (manual) loading(true)
    try {
      const [snapshot, journal] = await Promise.all([window.bridge.state(), window.bridge.recent()])
      setSite(snapshot)
      setRecent(journal)
    } catch (e) {
      fail(e)
    } finally {
      getting.current = false
      loading(false)
    }
  }, [])
  useEffect(() => {
    const dispose = window.bridge.onProgress(p => step(p))
    void sync()
    const timer = setInterval(() => {
      if (document.visibilityState === 'visible') void sync()
    }, 12000)
    const refresh = () => void sync()
    window.addEventListener('focus', refresh)
    return () => {
      clearInterval(timer)
      dispose()
      window.removeEventListener('focus', refresh)
    }
  }, [sync])
  function go(p: Page) {
    if (active.current) return
    setPage(p)
    main.current?.scrollTo(0, 0)
    if (p === 'home' || p === 'recent' || p === 'settings') void sync()
  }
  async function attempt<T>(op: () => Promise<T>) {
    if (active.current) return
    active.current = true
    try {
      return await op()
    } catch (e) {
      fail(e)
    } finally {
      active.current = false
    }
  }
  async function choose(kind: Pick, accept: (c: Choice) => void) {
    const data = await attempt(() => window.bridge.choose(kind))
    if (data) accept(data)
  }
  async function run(job: Job) {
    if (active.current) return
    setBusy({ title: jobNames[job.kind], start: Date.now() })
    step(undefined)
    const out = await attempt(() => window.bridge.run(job))
    setBusy(undefined)
    step(undefined)
    if (out && !out.versions) setAnswer(out)
    void sync()
    return out
  }
  useEffect(() => {
    if (site?.selfTest && !active.current) void run({ kind: 'demo' })
  }, [site?.selfTest])
  async function operate(d: Device, action: DeviceAction) {
    if (active.current) return
    setBusy({ title: actions[action], start: Date.now(), device: true })
    step(undefined)
    const result = await attempt(() => window.bridge.operate(d.key, action))
    setBusy(undefined)
    if (result) info(actions[action], result.note, result.detail)
    void sync()
  }
  async function clear() {
    if (await attempt(window.bridge.clearRecent)) void sync()
  }
  const ui: UI | undefined = site ? { site, go, run, attempt, choose, info, recent } : undefined
  return (
    <>
      {site && ui ? (
        <div className={'shell ' + site.platform}>
          <Nav site={site} go={go} page={page} />
          <div className="stage">
            <div className="drag-region" />
            <main ref={main}>
              <div className="wrap">
                <header>
                  <div>
                    <h1>{headings[page]}</h1>
                    {page !== 'home' && <p>{explains[page]}</p>}
                  </div>
                  {(page === 'home' || page === 'settings') && (
                    <div className="updated">
                      <p>{new Date(site.checkedAt).toLocaleTimeString('zh-CN', { hour12: false })} 更新</p>
                      <button className="btn small" onClick={() => sync(true)} disabled={fetching}>
                        <RefreshCw className={fetching ? 'spin' : ''} size={15} />
                        刷新
                      </button>
                    </div>
                  )}
                </header>
                {page === 'home' ? (
                  <Overview ui={ui} action={operate} />
                ) : page === 'trial' ? (
                  <Trial ui={ui} />
                ) : page === 'copy' ? (
                  <Copy ui={ui} />
                ) : page === 'verify' ? (
                  <Verify ui={ui} />
                ) : page === 'backup' ? (
                  <Backup ui={ui} />
                ) : page === 'settings' ? (
                  <Settings ui={ui} />
                ) : (
                  <HistoryPage ui={ui} clear={clear} />
                )}
              </div>
            </main>
          </div>
        </div>
      ) : (
        <div className="starting">
          <Mark />
          {message ? (
            <button className="btn" onClick={() => sync()}>
              重试
            </button>
          ) : (
            <p>正在读取设备状态…</p>
          )}
        </div>
      )}
      {busy ? (
        <BusyPanel busy={busy} progress={progress} />
      ) : message ? (
        <MessagePanel message={message} close={() => setMessage(undefined)} />
      ) : answer ? (
        <Result answer={answer} close={() => setAnswer(undefined)} />
      ) : null}
    </>
  )
}
createRoot(document.getElementById('root')!).render(<App />)

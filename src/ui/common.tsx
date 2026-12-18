import { useRef, useEffect } from 'react'
import type { ReactNode, Dispatch, SetStateAction } from 'react'
import { ArrowRight, ChevronRight, FileJson, Folder, FolderOpen, Info, ShieldCheck, X } from 'lucide-react'
import type { Choice, Job, Kind, Pick } from '../core/jobs.ts'
import type { Recent, Answer } from '../core/session.ts'
import type { State } from '../desktop/api.ts'
export type Page = 'trial' | 'home' | 'copy' | 'verify' | 'backup' | 'recent' | 'settings'
export const headings: Record<Page, string> = {
  trial: '新盘验收',
  home: '设备总览',
  copy: '安全复制',
  verify: '文件核对',
  backup: '版本备份',
  recent: '任务记录',
  settings: '驱动与设置',
}
export const jobNames: Record<Kind, string> = {
  recover: '找回差异文件',
  trialStart: '写入去程样本',
  trialReply: '核对并回写样本',
  trialVerify: '复核往返样本',
  demo: '本机演练',
  copy: '安全复制',
  record: '建立文件清单',
  verify: '核对文件清单',
  compare: '比较目录',
  newBackup: '新建版本备份',
  backup: '追加版本备份',
  versions: '加载历史版本',
  check: '全量检查仓库',
  audit: '核对历史版本',
  restore: '从版本恢复',
}
export type UI = {
  site: State
  recent: Recent[]
  go: (page: Page) => void
  run: (job: Job) => Promise<Answer | undefined>
  attempt: <T>(job: () => Promise<T>) => Promise<T | undefined>
  choose: (kind: Pick, accept: (c: Choice) => void) => Promise<void>
  info: (title: string, text: string, detail?: string) => void
}
export const bytes = (n: number) => {
  if (n === 0) return '0 B'
  const units = ['B', 'KB', 'MB', 'GB', 'TB', 'PB']
  const i = Math.min(units.length - 1, Math.max(0, Math.floor(Math.log(n) / Math.log(1000))))
  return (n / 1000 ** i).toLocaleString('zh-CN', { maximumFractionDigits: i ? 2 : 0 }) + ' ' + units[i]
}
export function date(at: string, includeYear = false) {
  return new Date(at).toLocaleString('zh-CN', {
    year: includeYear ? 'numeric' : undefined,
    month: '2-digit',
    day: '2-digit',
    hour: '2-digit',
    minute: '2-digit',
    hour12: false,
  })
}
export function duration(ms: number) {
  if (ms < 1000) return '不足 1 秒'
  const seconds = Math.round(ms / 1000)
  if (seconds < 60) return seconds + ' 秒'
  if (seconds < 3600) return Math.floor(seconds / 60) + ' 分 ' + (seconds % 60) + ' 秒'
  return Math.floor(seconds / 3600) + ' 小时 ' + (Math.floor(seconds / 60) % 60) + ' 分'
}
export type Selected = Choice | undefined
export type Select = Dispatch<SetStateAction<Selected>>
export function Position({
  ui,
  title,
  label,
  hint,
  value,
  set,
  kind = 'folder',
  write = false,
}: {
  ui: UI
  title: string
  label: string
  hint: string
  value: Selected
  set: (v: Choice) => void
  kind?: Pick
  write?: boolean
}) {
  const Icon = kind === 'folder' ? (value ? FolderOpen : Folder) : FileJson
  return (
    <div className="field">
      <div className="field-title">
        {title}
        {value?.access === 'ro' && <small className={write ? 'amber' : 'tint'}>只读</small>}
      </div>
      <button
        type="button"
        className={'picker' + (value ? ' filled' : '')}
        aria-label={label}
        onClick={() => ui.choose(kind, set)}
      >
        <Icon size={21} />
        <div className="picker-body">
          {value ? (
            <>
              <b title={value.label}>{value.label}</b>
              <span dir="auto" title={value.path}>
                {value.path}
              </span>
            </>
          ) : (
            <span>{hint}</span>
          )}
        </div>
        <span className="picker-action">
          {value ? '重新选择' : label}
          <ChevronRight size={16} />
        </span>
      </button>
      {write && value?.access === 'ro' && <div className="issue">此位置当前只读，请改用可写目录。</div>}
    </div>
  )
}
export function Notice({ children, warning = false }: { children: ReactNode; warning?: boolean }) {
  return (
    <div className={'notice' + (warning ? ' warning' : '')}>
      {warning ? <Info size={17} /> : <ShieldCheck size={17} />}
      <div>{children}</div>
    </div>
  )
}
export function Foot({
  disabled,
  onClick,
  children,
  prompt,
}: {
  disabled: boolean
  onClick: () => void
  children: string
  prompt?: string
}) {
  return (
    <div className="formfoot">
      <p>{prompt}</p>
      <button className="btn primary" disabled={disabled} onClick={onClick}>
        {children}
        <ArrowRight size={16} />
      </button>
    </div>
  )
}
export function Tabs<T extends string>({
  items,
  active,
  change,
  small = false,
}: {
  items: [T, string][]
  active: T
  change: (t: T) => void
  small?: boolean
}) {
  return (
    <div className={small ? 'switch' : 'tabs'}>
      {items.map(([id, label]) => (
        <button key={id} aria-pressed={active === id} onClick={() => change(id)}>
          {label}
        </button>
      ))}
    </div>
  )
}
export function Modal({
  children,
  close,
  heading,
}: {
  children: ReactNode
  close?: () => void
  heading: string
}) {
  const ref = useRef<HTMLDialogElement>(null)
  useEffect(() => {
    const d = ref.current!
    d.showModal()
    return () => d.close()
  }, [])
  return (
    <dialog
      className="modal"
      aria-label={heading}
      ref={ref}
      onCancel={e => {
        e.preventDefault()
        close?.()
      }}
    >
      {close && (
        <button aria-label="关闭" className="x" onClick={close}>
          <X size={19} />
        </button>
      )}
      {children}
    </dialog>
  )
}
export const writable = (c?: Choice) => !!c && (!c.access || c.access === 'rw')

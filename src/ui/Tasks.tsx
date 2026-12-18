import { useState } from 'react'
import { Eye, EyeOff, FileCheck2, FolderSync, LockKeyhole, RefreshCw, ScanSearch } from 'lucide-react'
import { Position, Foot, Notice, Tabs, bytes, date, writable } from './common.tsx'
import type { Selected, UI } from './common.tsx'
import type { Choice, Kind } from '../core/jobs.ts'
import type { Version } from '../core/vault.ts'
export function Copy({ ui }: { ui: UI }) {
  const [source, from] = useState<Selected>(),
    [dest, to] = useState<Selected>()
  return (
    <section className="work">
      <div className="intro">
        <span className="tile blue">
          <FolderSync />
        </span>
        <div>
          <h2>复制并逐个核对文件</h2>
          <p>先为原件建立 SHA-256 清单，再写入新目录。完成后分别回读原件和副本。</p>
        </div>
      </div>
      <Position
        ui={ui}
        title="原件文件夹"
        label="选择原件"
        hint="选择要保留的照片、视频或文档目录"
        value={source}
        set={from}
      />
      <Position
        ui={ui}
        title="副本位置"
        label="选择目标"
        hint="建议选择另一块物理硬盘上的文件夹"
        value={dest}
        set={to}
        write
      />
      <Notice>
        保留原件和已有同名文件。复制普通文件内容和目录，尽量保留修改时间。系统权限、标签、备用数据流不在核对范围内。
      </Notice>
      <Foot
        prompt="请保持连接，完成前暂停编辑原件。"
        disabled={!source || !writable(dest)}
        onClick={() => ui.run({ kind: 'copy', src: source?.token, dst: dest?.token })}
      >
        开始安全复制
      </Foot>
    </section>
  )
}
type Mode = 'record' | 'verify' | 'compare'
export function Verify({ ui }: { ui: UI }) {
  const [mode, setMode] = useState<Mode>('record'),
    [source, setSource] = useState<Selected>(),
    [out, setOut] = useState<Selected>()
  const [manifest, setManifest] = useState<Selected>(),
    [other, setOther] = useState<Selected>(),
    [times, setTimes] = useState(false)
  const desc = {
    record: '为每个普通文件计算 SHA-256，记下相对路径、大小、修改时间和空目录。可读取只读盘。',
    verify: '用之前保存的清单核对当前文件，列出内容改变、丢失、新增和类型变化的路径。',
    compare: '直接核对两个目录。第一份作为基准，第二份的变化会列入报告。',
  }
  const action = { record: '建立清单', verify: '开始核对', compare: '开始比较' }
  const submit = async () => {
    const answer = await ui.run({
      kind: mode,
      src: source?.token,
      dst: mode === 'record' ? out?.token : other?.token,
      aux: manifest?.token,
      times: mode !== 'record' && times,
    })
    if (answer && mode === 'record') setOut(undefined)
  }
  return (
    <section className="work">
      <Tabs<Mode>
        items={[
          ['record', '生成清单'],
          ['verify', '核对清单'],
          ['compare', '比较目录'],
        ]}
        active={mode}
        change={setMode}
      />
      <p className="caption">{desc[mode]}</p>
      <Position
        ui={ui}
        title={mode === 'compare' ? '基准目录' : '待查目录'}
        label="选择待查目录"
        hint="选择需要核对的文件夹"
        value={source}
        set={setSource}
      />
      {mode === 'record' ? (
        <Position
          ui={ui}
          kind="save"
          title="清单保存位置"
          label="保存清单到"
          hint="将 JSON 清单放在待查目录以外"
          value={out}
          set={setOut}
          write
        />
      ) : mode === 'verify' ? (
        <Position
          ui={ui}
          kind="inventory"
          title="原始清单"
          label="选择已有清单"
          hint="选择盘桥生成的 JSON 清单"
          value={manifest}
          set={setManifest}
        />
      ) : (
        <Position
          ui={ui}
          title="待对照目录"
          label="选择对照目录"
          hint="例如安全复制生成的 data 文件夹"
          value={other}
          set={setOther}
        />
      )}
      {mode !== 'record' && (
        <label className="check">
          <input type="checkbox" checked={times} onChange={e => setTimes(e.target.checked)} />
          同时核对文件修改时间<span>跨系统时间精度可能不同</span>
        </label>
      )}
      <Notice>
        {mode === 'record'
          ? '清单包含明文相对路径，建议单独保管。它能发现变化，恢复文件还需要一份完好的副本。'
          : '正常编辑也会产生差异。请先检查明细，确认需要恢复后再使用版本备份。'}
      </Notice>
      <Foot
        prompt="只读取待查文件，不修改内容。"
        onClick={submit}
        disabled={!source || !(mode === 'record' ? writable(out) : mode === 'verify' ? manifest : other)}
      >
        {action[mode]}
      </Foot>
    </section>
  )
}
type ModeB = 'save' | 'open'
type Method = 'create' | 'append'
type Use = 'restore' | 'audit' | 'recover'
function Password({
  value,
  change,
  title,
  placeholder,
}: {
  value: string
  change: (s: string) => void
  title: string
  placeholder: string
}) {
  const [show, setShow] = useState(false)
  return (
    <div className="pw">
      <label>
        {title}
        <input
          aria-label={title}
          type={show ? 'text' : 'password'}
          value={value}
          maxLength={4096}
          autoComplete="off"
          autoCapitalize="off"
          spellCheck="false"
          placeholder={placeholder}
          onChange={e => change(e.target.value)}
        />
      </label>
      <button
        title={show ? '隐藏' : '显示'}
        aria-label={(show ? '隐藏' : '显示') + title}
        onClick={() => setShow(!show)}
      >
        {show ? <EyeOff size={17} /> : <Eye size={17} />}
      </button>
    </div>
  )
}
export function Backup({ ui }: { ui: UI }) {
  const [mode, setMode] = useState<ModeB>('save'),
    [method, setMethod] = useState<Method>('create')
  const [use, setUse] = useState<Use>('restore')
  const [source, setSource] = useState<Selected>(),
    [base, setBase] = useState<Selected>(),
    [repo, setRepo] = useState<Selected>()
  const [dest, setDest] = useState<Selected>(),
    [current, setCurrent] = useState<Selected>()
  const [password, setPassword] = useState(''),
    [confirm, setConfirm] = useState('')
  const [list, setList] = useState<Version[] | undefined>(),
    [chosen, setChosen] = useState('')
  const readableRepo = writable(repo) || repo?.access === 'ro'
  const fresh = mode === 'save' && method === 'create'
  const valid = fresh ? password.length >= 8 && password === confirm : !!password
  const forget = () => {
    setPassword('')
    setConfirm('')
    setList(undefined)
    setChosen('')
  }
  const existing = (c: Choice) => {
    forget()
    setRepo(c)
  }
  const act = async (kind: Kind) => {
    const result = await ui.run({
      kind,
      src: kind === 'audit' || kind === 'recover' ? current?.token : source?.token,
      dst: kind === 'restore' || kind === 'recover' ? dest?.token : base?.token,
      aux: repo?.token,
      version: chosen,
      password,
    })
    if (!result) return
    if (result.versions) {
      setList(result.versions)
      setChosen(result.versions[0]?.id ?? '')
    }
    if (result.repoChoice) {
      existing(result.repoChoice)
      setMethod('append')
    }
  }
  return (
    <section className="work backup">
      <Tabs<ModeB>
        items={[
          ['save', '创建备份'],
          ['open', '恢复与检查'],
        ]}
        active={mode}
        change={m => {
          if (m !== mode) {
            forget()
            setMode(m)
          }
        }}
      />
      {mode === 'save' ? (
        <>
          <Tabs<Method>
            small
            items={[
              ['create', '新建仓库'],
              ['append', '追加版本'],
            ]}
            active={method}
            change={m => {
              if (m !== method) {
                forget()
                setMethod(m)
              }
            }}
          />
          <Position
            ui={ui}
            title="原件文件夹"
            label="选择备份原件"
            hint="每个版本保存此目录下的文件内容"
            value={source}
            set={setSource}
          />
        </>
      ) : (
        <p className="caption">解锁本地仓库后，选择历史版本核对或恢复。全量检查会读取仓库中所有数据块。</p>
      )}
      {fresh ? (
        <Position
          ui={ui}
          title="仓库位置"
          label="选择仓库位置"
          hint="建议选择另一块物理硬盘的可写目录"
          value={base}
          set={setBase}
          write
        />
      ) : (
        <Position
          ui={ui}
          title="备份仓库"
          label="选择已有仓库"
          hint="选择含 diskbridge.json 的盘桥备份库"
          value={repo}
          set={existing}
          write={mode === 'save'}
        />
      )}
      <div className="row pwrow">
        <Password
          key={mode + method + 'a'}
          title="仓库密码"
          value={password}
          change={s => {
            setPassword(s)
            setList(undefined)
            setChosen('')
          }}
          placeholder={fresh ? '至少 8 个字符' : '输入仓库密码'}
        />
        {fresh ? (
          <Password
            key="conf"
            title="再次输入密码"
            value={confirm}
            change={setConfirm}
            placeholder="再次输入以确认"
          />
        ) : mode === 'open' ? (
          <button className="btn primary" disabled={!valid || !readableRepo} onClick={() => act('versions')}>
            <LockKeyhole size={16} />
            加载版本
          </button>
        ) : null}
      </div>
      {fresh && confirm && password !== confirm && <div className="issue">两次输入的密码不同。</div>}
      {mode === 'save' ? (
        <>
          <Notice>
            {fresh
              ? '请单独保管密码，遗忘后无法找回。每次备份都将从加密仓库读回文件并核对。'
              : '原版本仍会保留。请确认选择了正确的仓库和同一组原件，新增的版本会单独核对。'}
          </Notice>
          <Foot
            prompt="本机加密 · 密码不写入历史"
            disabled={!valid || !source || !writable(fresh ? base : repo)}
            onClick={() => act(fresh ? 'newBackup' : 'backup')}
          >
            {fresh ? '新建并备份' : '追加备份版本'}
          </Foot>
        </>
      ) : (
        <>
          {list?.length ? (
            <div className="version">
              <label htmlFor="version">选择历史版本</label>
              <select id="version" value={chosen} onChange={e => setChosen(e.target.value)}>
                {list.map(v => (
                  <option value={v.id} key={v.id}>
                    {date(v.date, true)} · {v.label} · {v.files} 个文件 · {bytes(v.bytes)} ·{' '}
                    {v.id.slice(0, 8)}
                  </option>
                ))}
              </select>
              <Tabs<Use>
                small
                items={[
                  ['restore', '恢复文件'],
                  ['audit', '核对现有文件'],
                  ['recover', '只找回差异'],
                ]}
                active={use}
                change={setUse}
              />
              {use !== 'restore' && (
                <Position
                  ui={ui}
                  title="核对当前文件"
                  label="选择当前目录"
                  hint="将此目录与历史文件清单比较"
                  value={current}
                  set={setCurrent}
                />
              )}
              {use !== 'audit' && (
                <Position
                  ui={ui}
                  title="恢复到"
                  label="选择恢复位置"
                  hint="将在此处新建目录，不覆盖已有文件"
                  value={dest}
                  set={setDest}
                  write
                />
              )}
              {use === 'recover' && (
                <Notice>
                  只找回缺失或发生变化的历史文件。会通读并核对整个版本，当前目录保持原样。正常编辑的文件也会列入找回范围。
                </Notice>
              )}
            </div>
          ) : list ? (
            <Notice warning>还没有通过完整核对的版本。请检查仓库或重新备份。</Notice>
          ) : (
            <Notice>
              可从系统已确认的只读卷恢复到其他位置。请勿同时在别处修改仓库，恢复始终写入新目录。
            </Notice>
          )}
          <div className="formfoot">
            <button className="btn ghost" disabled={!valid || !readableRepo} onClick={() => act('check')}>
              <ScanSearch size={16} />
              全量检查仓库
            </button>
            {!!list?.length && (
              <button
                className="btn primary"
                disabled={!chosen || (use !== 'audit' && !writable(dest)) || (use !== 'restore' && !current)}
                onClick={() => act(use)}
              >
                {use === 'restore' ? (
                  <>
                    <RefreshCw size={16} />
                    恢复到新目录
                  </>
                ) : use === 'recover' ? (
                  <>
                    <RefreshCw size={16} />
                    找回差异文件
                  </>
                ) : (
                  <>
                    <FileCheck2 size={16} />
                    核对这个版本
                  </>
                )}
              </button>
            )}
          </div>
        </>
      )}
    </section>
  )
}

type TrialTask = 'trialStart' | 'trialReply' | 'trialVerify'
export function Trial({ ui }: { ui: UI }) {
  const [step, change] = useState<TrialTask>('trialStart')
  const [parent, setParent] = useState<Selected>(),
    [container, setContainer] = useState<Selected>()
  const [large, setLarge] = useState(false)
  const start = step === 'trialStart',
    write = step !== 'trialVerify'
  const text = {
    trialStart:
      '在第一台电脑上，选择空白盘中的文件夹。程序将在新的验收目录中写入 2,054 个样本文件，逐个回读，再生成固定基准的核对结果。',
    trialReply:
      '在第二台电脑上，选择第一步生成的整个“盘桥验收”目录。程序先核对去程，再写入一组新样本，只对新样本测试改名和删除，最后再次核对去程。',
    trialVerify:
      '回到第一台电脑，选择原来的外层“盘桥验收”目录。程序只读取两组文件，与内置的固定摘要逐项核对。请再用该格式的原生系统检查文件系统。',
  }
  return (
    <section className="work trial">
      <Tabs<TrialTask>
        items={[
          ['trialStart', '写入去程'],
          ['trialReply', '核对并回写'],
          ['trialVerify', '返回复核'],
        ]}
        active={step}
        change={change}
      />
      <p className="caption">{text[step]}</p>
      {start ? (
        <Position
          ui={ui}
          title="空白测试盘"
          label="选择测试位置"
          hint="请选择空白盘上的新文件夹"
          value={parent}
          set={setParent}
          write
        />
      ) : (
        <Position
          ui={ui}
          title="外层验收文件夹"
          label="选择验收目录"
          hint="选择包含“盘桥验收.json”的文件夹"
          value={container}
          set={setContainer}
          write={write}
        />
      )}
      {start && (
        <label className="check">
          <input type="checkbox" checked={large} onChange={e => setLarge(e.target.checked)} />
          加入超过 4 GiB 的模拟视频<span>双程共约 8.6 GB，建议预留 10 GB</span>
        </label>
      )}
      <Notice warning>
        请只用可清空的测试盘。用 Windows 格式化的 NTFS 盘从 Windows 开始，用 Mac 格式化的普通 APFS 数据盘从
        Mac 开始。每次换机前请安全推出。
      </Notice>
      <Foot
        disabled={start ? !writable(parent) : write ? !writable(container) : !container}
        prompt={
          start
            ? large
              ? '大文件测试可能需要数分钟。'
              : '每程约 7.42 MB 数据，含中文名与空目录。'
            : write
              ? '回程使用与去程相同的样本规模。'
              : '无需写入权限。'
        }
        onClick={() => ui.run({ kind: step, src: container?.token, dst: parent?.token, large })}
      >
        {start ? '生成去程样本' : write ? '开始核对并回写' : '只读复核'}
      </Foot>
    </section>
  )
}

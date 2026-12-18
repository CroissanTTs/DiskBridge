import type { Progress } from '../core/inventory.ts'
import type { Job, Pick, Choice } from '../core/jobs.ts'
import type { Answer, Recent } from '../core/session.ts'
import type { DeviceAction, InventoryState } from '../core/volumes.ts'
export type State = InventoryState & { version: string; selfTest: boolean }
export type DeviceResult = { note: string; detail?: string }
export type Bridge = {
  state: () => Promise<State>
  choose: (kind: Pick) => Promise<Choice | null>
  run: (job: Job) => Promise<Answer>
  cancel: () => Promise<void>
  recent: () => Promise<Recent[]>
  clearRecent: () => Promise<boolean>
  onProgress: (fn: (p: Progress) => void) => () => void
  openResult: (id: string) => Promise<void>
  exportReport: (id: string) => Promise<boolean>
  openVolume: (key: string) => Promise<void>
  operate: (key: string, action: DeviceAction) => Promise<DeviceResult | null>
  checkInstaller: (kind: 'win') => Promise<{ sha256: string; title: string; name: string } | null>
  driver: (kind: 'win' | 'installed' | 'extensions') => Promise<void>
}
export type Reply<T> = { ok: true; value: T } | { ok: false; error: string }
declare global {
  interface Window {
    bridge: Bridge
  }
  const __VERSION__: string
  const __TRAY_ICON__: string
  const __RESTIC_MAC__: string
  const __RESTIC_WIN__: string
}

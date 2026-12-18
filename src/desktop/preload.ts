import { contextBridge, ipcRenderer } from 'electron'
import type { Bridge, Reply } from './api.ts'
import type { Progress } from '../core/inventory.ts'
async function request<T>(name: string, ...args: unknown[]): Promise<T> {
  const reply: Reply<T> = await ipcRenderer.invoke('db:' + name, ...args)
  if (!reply.ok) throw new Error(reply.error)
  return reply.value
}
const api: Bridge = {
  state: () => request('state'),
  choose: kind => request('choose', kind),
  run: job => request('run', job),
  cancel: () => request('cancel'),
  recent: () => request('recent'),
  clearRecent: () => request('clearRecent'),
  onProgress: fn => {
    const emit = (_: unknown, p: Progress) => fn(p)
    ipcRenderer.on('db:progress', emit)
    return () => {
      ipcRenderer.removeListener('db:progress', emit)
    }
  },
  openResult: id => request('openResult', id),
  exportReport: id => request('exportReport', id),
  openVolume: key => request('openVolume', key),
  operate: (key, action) => request('operate', key, action),
  checkInstaller: kind => request('checkInstaller', kind),
  driver: kind => request('driver', kind),
}
contextBridge.exposeInMainWorld('bridge', api)

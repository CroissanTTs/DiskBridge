import { createReadStream, existsSync, readFileSync, openSync, closeSync } from 'node:fs'
import { createHash } from 'node:crypto'
import { mkdtemp, mkdir, rename, rm, chmod } from 'node:fs/promises'
import { join, resolve } from 'node:path'
import { execFileSync } from 'node:child_process'
import assert from 'node:assert/strict'

export const cache = resolve('.runtime')
export const targets = [
  {
    platform: 'darwin-arm64',
    name: 'mac-arm64',
    file: 'restic',
    pkg: 'restic_0.20.0_darwin_arm64.bz2',
    electron: '6ccded869a1211225ae94258a0988429fe02aedbdafd979e09fb91c9445a01b3',
    archive: '0962c515acd9fb6937a658e9d8505200f72a6a0c6a2d334c0290b8002377dfb7',
    restic: '9263cc41641f056b32a09ac133974bed8359d3310d2f42f9e9e46b19760d80bf',
  },
  {
    platform: 'win32-x64',
    name: 'win-x64',
    file: 'restic.exe',
    pkg: 'restic_0.20.0_windows_amd64.zip',
    electron: '911cf1d9f6f0af55971f53a3e316b5c22706eaba6c54095f976446932c3cfd82',
    archive: 'bba9061c3dce081701ab353ec8cb73a78be73b71a538aad560f2d1067602b7fe',
    restic: '2683eb2b061f11568b9132ac0242f183ba4b3a0ed7630f1186a57e889c82a0e2',
  },
]
const official = JSON.parse(readFileSync('node_modules/electron/checksums.json', 'utf8'))
export const zipName = t => 'electron-v45.7.0-' + t.platform + '.zip'
export async function sha(file) {
  const hash = createHash('sha256')
  for await (const chunk of createReadStream(file)) hash.update(chunk)
  return hash.digest('hex')
}
async function verify(path, sum) {
  assert.equal(await sha(path), sum, 'SHA-256 不匹配 ' + path)
}
async function download(url, temp, digest) {
  execFileSync(
    'curl',
    [
      '-fsSL',
      '--max-time',
      '300',
      '--connect-timeout',
      '12',
      '--retry',
      '6',
      '--retry-all-errors',
      '--retry-delay',
      '2',
      '--proto',
      '=https',
      '--proto-redir',
      '=https',
      '-o',
      temp,
      url,
    ],
    { stdio: 'inherit' },
  )
  await verify(temp, digest)
}
export async function ensure(t, fetch = false) {
  await mkdir(cache, { recursive: true })
  const name = zipName(t)
  assert.equal(official[name], t.electron)
  const z = join(cache, name),
    binary = join(cache, t.file)
  const work = await mkdtemp(join(cache, 'obtain-'))
  try {
    if (fetch && !existsSync(z)) {
      await download(
        'https://github.com/electron/electron/releases/download/v45.7.0/' + name,
        join(work, name),
        t.electron,
      )
      await rename(join(work, name), z)
    }
    await verify(z, t.electron)
    if (fetch && !existsSync(binary)) {
      const file = join(work, t.pkg),
        out = join(work, t.file)
      await download('https://github.com/restic/restic/releases/download/v0.20.0/' + t.pkg, file, t.archive)
      const fd = openSync(out, 'wx')
      try {
        const [exe, ...args] = file.endsWith('.zip')
          ? ['unzip', '-p', file, 'restic*.exe']
          : ['bzip2', '-dc', file]
        execFileSync(exe, args, { stdio: ['ignore', fd, 'inherit'] })
      } finally {
        closeSync(fd)
      }
      await verify(out, t.restic)
      await chmod(out, 0o755)
      await rename(out, binary)
    }
    await verify(binary, t.restic)
    console.log('SHA-256 OK', t.platform, 'Electron 45.7.0 + restic 0.20.0')
  } finally {
    await rm(work, { force: true, recursive: true })
  }
}

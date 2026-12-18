import { execFileSync } from 'node:child_process'
import { copyFile, mkdir, rename } from 'node:fs/promises'
import { join } from 'node:path'
import { makeTrial } from '../src/core/trial.ts'
import { createVault, backup } from '../src/core/vault.ts'

// Package only the two self-generated examples, never the enclosing fixture
// or any path selected by the user. Archive empty directories explicitly.
export async function buildHandoff(root: string, binary: string) {
  const kit = join(root, 'DiskBridge-Trial')
  await mkdir(kit, { mode: 0o700 })
  const trial = await makeTrial(kit, false)
  const sample = join(kit, '去程样本')
  await rename(trial.output, sample)
  const password = 'DiskBridge-demo-2026'
  const repo = await createVault(kit, password, binary)
  await backup({ repo, password, binary }, join(sample, 'data'))
  await rename(repo, join(kit, '示例备份库'))
  await copyFile('docs/跨电脑演练.txt', join(kit, '操作说明.txt'))
  const file = join(root, 'DiskBridge-Trial.zip')
  execFileSync('python3', [
    '-B',
    '-c',
    String.raw`
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
from sys import argv
root=Path(argv[1])
with ZipFile(argv[2],'x',compression=ZIP_DEFLATED) as archive:
    for path in sorted(root.rglob('*')):
        if path.is_symlink() or not (path.is_dir() or path.is_file()):
            raise ValueError('unexpected entry in sample')
        archive.write(path,path.relative_to(root.parent).as_posix())
with ZipFile(argv[2]) as archive:
    if archive.testzip() is not None: raise ValueError('bad ZIP CRC')
`,
    kit,
    file,
  ])
  return file
}
